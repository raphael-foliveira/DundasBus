#pragma once
#include "Params.h"
#include "LevelMeter.h"
#include "Tube/DSP.h"
namespace dundasbus {
constexpr double pi=3.141592653589793;
constexpr int latency=20+tube::delay+20;
using Pair=std::array<double,2>;
inline double gain(double db){return std::exp(db*.11512925464970228);}
inline double dbOf(double x){return 20*std::log10(std::max(1.e-10,x));}
inline double blend(double a,double b,double w){return w==1?b:w==0?a:a+w*(b-a);}
template<int N> struct Delay {
    std::array<double,N> ring{};
    int pos=0;
    double push(double x){
        double y=ring[pos]; ring[pos]=x;
        if(++pos==N)pos=0;
        return y;
    }
};
template<int ratio, size_t taps>
void designFir(std::array<double, taps>& fir)
{
    constexpr double cutoff = 0.45 / ratio;
    const int last = static_cast<int>(taps) - 1;
    double sum = 0.0;
    for (int i = 0; i <= last; ++i) {
        const int x = i - last / 2;
        const double sinc = x == 0 ? 2.0 * cutoff : std::sin(2.0 * pi * cutoff * x) / (pi * x);
        const double angle = 2.0 * pi * i / last;
        const double window = 0.42 - 0.5 * std::cos(angle) + 0.08 * std::cos(2.0 * angle);
        fir[i] = sinc * window;
        sum += fir[i];
    }
    for (auto& value : fir)
        value /= sum;
}

// PeakShifter / DundaStrip transfer curves. Apply oversampling to the
// nonlinear difference only. A linear path is a pure 20-sample delay.
inline double cubic(double x,double drive){
    double z=std::clamp(x*drive,-1.5,1.5);
    return z*(1-(4./27.)*z*z)/drive;
}
inline double clip(double x,double limit,double width){
    const double r=limit*width, v=std::abs(x), start=limit-r;
    if(v<=start)return x;
    if(v>=limit+r)return std::copysign(limit,x);
    return std::copysign(v-(v-start)*(v-start)/(4*r),x);
}
struct Filters {
    std::array<double,41> two{};
    std::array<double,81> four{};
    Filters(){designFir<2>(two);designFir<4>(four);}
};
struct Shaper {
    // A high-rate sample at phase p contributes at taps kF-p of
    // the decimator. Schedule those contributions directly at host rate.
    double history[42]{}, delta[21]{};
    int pos=0;
    template<class Fn> double run(double x,int mode,const Filters& f,bool enabled,Fn fn){
        const int n=pos;
        if(++pos==21)pos=0;
        history[n]=history[n+21]=x;
        auto* past=history+n+21;
        // Retain dry history and drain pending FIR contributions when off.
        if(enabled && !mode)delta[(n+10)%21]+=fn(past[-10])-past[-10];
        else if(enabled) {
            const double* h=mode==1?f.two.data():f.four.data();
            const int F=1<<mode;
            for(int p=0;p<F;++p){
                double u=0;
                for(int j=p,k=0;j<=20*F;j+=F,++k)u+=h[j]*past[-k];
                u*=F;
                double d=fn(u)-u;
                if(d!=0)for(int k=p?1:0;k<=20;k++)
                    delta[(n+k)%21]+=h[k*F-p]*d;
            }
        }
        double y=past[-20]+delta[n]; delta[n]=0;
        return y;
    }
};
struct VCA {
    double gr=0,memory=0,rate=48000,att=0,rel=0,charge=0,discharge=0;
    double slope=.5,holdPeak=0,offset=0,boost=0,ratioMix=0;
    double fastScale=1,slowScale=1;
    int hold=0,period=0;
    bool automatic=true;
    Pair lp{};
    void setup(double sr){
        rate=sr;period=int(sr*.001);
        discharge=alpha(4200);
    }
    double alpha(double ms)const{return -std::expm1(-1000./(rate*ms));}
    double interpolate(double two,double four,double ten)const{
        return ratioMix<1?blend(two,four,ratioMix):blend(four,ten,ratioMix-1);
    }
    void set(double r,double a,double t){
        slope=1-1/r;
        ratioMix=r<=4?(r-2)/2:1+(r-4)/6;
        offset=interpolate(6.8,-.2,-3.85);
        boost=interpolate(0,.15,.54);
        automatic=t>=autoReleaseMs;
        // Measured recovery constants at the four manual release marks.
        const double recovery=automatic?43:
            t<300?80+.185*(t-100):t<600?117+.36*(t-300):225+.3125*(t-600);
        rel=alpha(recovery);
        // Longer attacks against short releases reduce sustained compression.
        // Scale the attack time as well to keep the initial rate of change.
        const double depth=interpolate(.405,.33,.196);
        auto scale=[&](double ms){
            return (1+depth)/(1+depth*std::pow(8*a/ms,.86));
        };
        fastScale=scale(recovery);
        slowScale=automatic?scale(350):fastScale;
        charge=alpha(610+interpolate(22,17,14)*a);
        att=alpha((1.82*a+std::min(.52,1.4*a))*fastScale);
    }
    double curve(double over,double width)const{
        if(width<=0)return 0;
        // At 6 dB, approximate the three measured onset levels and gradual
        // changes of slope. Wider knees also round the start of the curve.
        const double x=over+offset;
        const double w=std::max(.5,width-6.);
        if(x<=-.5*w)return 0;
        const double u=x>=.5*w?x:(x+.5*w)*(x+.5*w)/(2*w);
        const double two=.205+.008*std::min(u,17.)+.002*std::clamp(u-17,0.,11.);
        // Bound the high-level slopes at the fastest attack settings.
        const double four=.4+.015*std::min(u,22.)/(1+.03*std::min(u,22.));
        const double ten=.64+.22*std::min(u,12.)/(6+std::min(u,12.));
        return u*interpolate(two,four,ten);
    }
    double tick(const Pair& x,int channels,double hp,double thresh,double width){
        double peak=0;
        for(int i=0;i<channels;i++){
            const double d=(x[i]-lp[i])*hp;
            const double key=hp==0?x[i]:x[i]-lp[i]-d;
            lp[i]=hp==0?0:lp[i]+2*d;
            peak=std::max(peak,std::abs(key));
        }
        // A short peak hold bridges zero crossings. Both channels share the VCA.
        if(peak>=holdPeak || hold<=0){holdPeak=peak;hold=period;}
        else --hold;
        const double over=dbOf(holdPeak)-thresh;
        const double shape=std::min(1.,width/6);
        const double hard=slope*std::max(0.,over);
        const double base=curve(over,width);
        double demand=blend(hard,base*fastScale,shape);
        if(automatic){
            // A slow reservoir holds part of sustained reduction. The fast
            // envelope can recover independently between short transients.
            const double sustained=blend(hard,base*slowScale,shape);
            const double floor=.86*sustained;
            memory+=(floor-memory)*(floor>memory?charge:discharge);
            if(floor>0)demand=blend(demand,sustained,std::min(1.,memory/floor));
            demand=std::max(memory,demand);
        }else memory=0;
        const double delta=demand-gr;
        const double speed=1+boost*std::min(8.,.35*base+.75*delta/fastScale);
        gr+=delta*(delta>0?std::min(1.,att*speed):rel);
        if(gr<1.e-10)gr=0;
        return gr;
    }
};
struct Peaks {double reduction=0,compression=0,summing=0,amplifier=0;};
// These are two drive settings in series, not parallel wet percentages.
// Keep the low-level gain fixed while moving the operating point.
inline tube::Controls balancedTubes(double n){
    const float t=float(plain(balance,n));
    auto stages=tube::parameters(100.f-t,t);
    stages.g=tbdata::gains[50][50]/(stages.a*stages.b);
    return stages;
}
struct Engine {
    struct Channel {
        Delay<latency> raw;
        Delay<tube::delay> dry;
        Shaper sum,last;
        tube::Channel tubeAmp;
    } c[2];
    Delay<tube::delay> inverseGain;
    const Filters filters{};
    tube::Controls tubes=balancedTubes(.5);
    // The tube curves precede the 40-sample decimation delay.
    Delay<tube::delay/2> tubeTrim;
    bool watchPeaks=false;
    LevelMeter inputMeter,outputMeter;
    VCA detector;
    Peaks peaks{};
    Values target{},now{},step{},previous{};
    double rate=48000;
    int ramp=0,mode=2;
    bool fresh=true;
    void reset(double sr){
        sr=std::clamp(sr,1200.,768000.);rate=sr; fresh=true; ramp=0; peaks={};
        inputMeter.prepare(sr);outputMeter.prepare(sr);
        detector={};detector.setup(sr);
        inverseGain={};
        for(auto& ch:c)ch=Channel{};
    }
    void set(const Values& v){
        if(!fresh && previous==v)return;
        auto p=[&](int i){return plain(i,v[i]);};
        mode=int(p(oversampling));
        if(fresh || v[ratio]!=previous[ratio] || v[attack]!=previous[attack] || v[release]!=previous[release])
            detector.set(p(ratio),p(attack),p(release));
        previous=v;
        target=v;
        for(int i:{inputTrim,sumDrive,ampDrive,makeup,ceiling,outputTrim})target[i]=gain(p(i));
        target[sumDrive]/=gain(-1);
        target[threshold]=p(threshold);target[knee]=p(knee);
        double g=std::tan(pi*p(scHP)/rate);
        target[scHP]=g/(1+g);
        if(fresh){
            tubes=balancedTubes(target[balance]);
            tubeTrim.ring.fill(tubes.g);
            inverseGain.ring.fill(1./target[ampDrive]);
            for(auto& ch:c)ch.tubeAmp.prepare(rate,mode);
            now=target;fresh=false;ramp=0;
        }else{
            ramp=std::max(1,int(.015*rate));
            for(int i=0;i<parameterCount;++i)step[i]=(target[i]-now[i])/ramp;
        }
    }
    Pair process(Pair x,int channels){
        if(ramp>0){
            const double oldBalance=now[balance];
            if(--ramp==0)now=target;
            else for(int i=0;i<parameterCount;i++)now[i]+=step[i];
            if(now[balance]!=oldBalance)tubes=balancedTubes(now[balance]);
        }
        const auto& v=now;
        Pair dry{},in{};
        for(int i=0;i<channels;i++){
            dry[i]=c[i].raw.push(x[i]);
            in[i]=std::clamp(x[i]*v[inputTrim],-256.,256.);
            x[i]=c[i].sum.run(in[i],mode,filters,v[sumOn]>0,[&](double z){
                const double w=blend(z,cubic(z,v[sumDrive]),v[sumOn]);
                if(watchPeaks && std::abs(z)>1.e-7)
                    peaks.summing=std::max(peaks.summing,(1-w/z)*(1-v[bypass]));
                return w;
            });
        }
        inputMeter.push(in[0],in[channels-1]);
        double gr=detector.tick(x,channels,v[scHP],v[threshold],v[knee]);
        peaks.compression=std::max(peaks.compression,gr*v[compOn]*(1-v[bypass]));
        const double cg=blend(1.,gain(-gr)*v[makeup],v[compOn]*v[mix]);
        const double trim=inverseGain.push(1./v[ampDrive]);
        auto stages=tubes;
        stages.g=float(tubeTrim.push(stages.g));
        for(int i=0;i<channels;i++){
            auto& ch=c[i];
            double u=x[i]*cg;
            auto& amp=ch.tubeAmp;
            amp.setMode(mode);
            auto& active=amp.engine[amp.current];
            active.watchPeaks=watchPeaks && v[ampOn]>0;
            float wet=amp.process<false>(float(u*v[ampDrive]),stages);
            if(active.watchPeaks)
                peaks.amplifier=std::max(peaks.amplifier,active.peakDrop*v[ampOn]*(1-v[bypass]));
            wet=amp.eq.process(wet,float(1-v[lift]));
            double colored=blend(ch.dry.push(u),wet*trim,v[ampOn]);
            double out=ch.last.run(colored,mode,filters,v[clipOn]>0,[&](double z){
                double w=blend(z,clip(z,v[ceiling],v[widthPct]),v[clipOn]);
                if(std::abs(z)>1.e-8)peaks.reduction=std::max(peaks.reduction,(1-w/z)*(1-v[bypass]));
                return w;
            });
            x[i]=blend(out*v[outputTrim],dry[i],v[bypass]);
        }
        outputMeter.push(x[0],x[channels-1]);
        return x;
    }
};
}


