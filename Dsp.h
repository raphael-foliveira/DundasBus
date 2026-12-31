#pragma once
#include "Params.h"
#include "LevelMeter.h"
namespace dundasbus {
constexpr double pi=3.141592653589793;
constexpr int latency=3*20;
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
// The interpolation table is time-major. For decimation, keep the next
// twenty host-rate contributions for one phase contiguous as well.
template<int F> struct PhaseTaps {
    std::array<double,20*F+1> up{};
    double down[F][20]{};
    PhaseTaps(){
        designFir<F>(up);
        for(int p=0;p<F;++p)for(int k=1;k<=20;++k)
            down[p][k-1]=up[k*F-p];
    }
};
struct Filters {
    PhaseTaps<2> two;
    PhaseTaps<4> four;
};
struct Shaper {
    template<int F,class Fn>
    static void oversample(const double* past,double* out,const PhaseTaps<F>& taps,Fn& fn){
        // Independent lanes preserve the original summation order per phase.
        double u[F]{};
        for(int k=0;k<20;++k)
            for(int p=0;p<F;++p)u[p]+=taps.up[k*F+p]*past[-k];
        u[0]+=taps.up[20*F]*past[-20];
        for(int p=0;p<F;++p){
            const double sample=u[p]*F;
            const double d=fn(sample)-sample;
            if(d==0)continue;
            if(!p)out[0]+=taps.up[0]*d;
            for(int k=0;k<20;++k)out[1+k]+=taps.down[p][k]*d;
        }
    }
    // Retain a second span for pending additions. Fold it once per 21
    // samples so the decimation loop needs no wrapping or division.
    double history[42]{}, delta[41]{};
    int pos=0;
    // Set only when clearing the channel histories at a transport/mode reset.
    bool direct=false;
    template<class Fn> double run(double x,int mode,const Filters& f,bool enabled,Fn fn){
        if(direct)return enabled?fn(x):x;
        const int n=pos;
        if(++pos==21)pos=0;
        history[n]=history[n+21]=x;
        const auto* past=history+n+21;
        if(enabled){
            if(!mode)delta[n+10]+=fn(past[-10])-past[-10];
            else if(mode==1)oversample(past,delta+n,f.two,fn);
            else oversample(past,delta+n,f.four,fn);
        }
        const double y=past[-20]+delta[n];
        if(!pos){
            std::copy_n(delta+21,20,delta);
            std::fill_n(delta+20,21,0.);
        }
        return y;
    }
};
// Shared gain computer. Only the recovery envelope is program-dependent.
struct Dynamics {
    double rate=48000,gr=0,body=0,sustain=0,peak=0;
    double attackRate=0,fast=0,medium=0,slow=0,charge=0,bodyCharge=0;
    int hold=0,period=0;
    Pair lp{};
    double alpha(double ms)const{return -std::expm1(-1000./(rate*ms));}
    void setup(double sr){
        rate=sr;period=int(sr*.001);
        charge=alpha(150);bodyCharge=alpha(3);
    }
    void set(double attackMs,double releaseMs){
        attackRate=alpha(.325*attackMs);
        const double t=releaseMs;
        fast=alpha(.37*t+3);
        medium=alpha(.37*t+56);
        slow=alpha(350+.27*t);
    }
    static double reduction(double over,double slope,double width){
        if(over<=-.5*width)return 0;
        if(over>=.5*width)return slope*over;
        const double x=over+.5*width;
        return slope*x*x/(2*width);
    }
    double tick(const Pair& x,int channels,double hp,double thresh,double slope,double width){
        double key=0;
        for(int i=0;i<channels;++i){
            const double d=(x[i]-lp[i])*hp;
            const double filtered=hp==0?x[i]:x[i]-lp[i]-d;
            lp[i]=hp==0?0:lp[i]+2*d;
            key=std::max(key,std::abs(filtered));
        }
        if(key>=peak || hold<=0){peak=key;hold=period;}
        else --hold;
        const double target=reduction(dbOf(peak)-thresh,slope,width);
        // Brief hits mostly fill the fast part. Sustained material builds a
        // slower component without changing the steady-state transfer curve.
        if(target>=gr){
            gr+=attackRate*(target-gr);
        }else{
            const double lower=std::max(target,sustain);
            const double upper=std::max(lower,body);
            gr-=fast*(gr-upper)+medium*(upper-lower)+slow*(lower-target);
        }
        const double level=std::min(gr,target);
        const double floor=.90*level;
        const double center=.35*level+.65*sustain;
        if(center>=body)body+=bodyCharge*(center-body);
        else body-=medium*(body-std::max(center,sustain))+slow*std::max(0.,sustain-floor);
        sustain+=(floor-sustain)*(floor>=sustain?charge:slow);
        sustain=std::clamp(sustain,0.,gr);
        body=std::clamp(body,sustain,gr);
        if(gr<1.e-10)gr=body=sustain=0;
        return gr;
    }
};
// Matched first-order high shelves. Apply the inverse to the nonlinear
// difference only, so the linear signal takes a pure delay at every setting.
struct Emphasis {
    double pre=0,post=0,dc=0;
    static double shelf(double x,double& state,double g,double high){
        const double d=(x-state)*g/(1+g);
        const double low=state+d;
        state+=2*d;
        return x+(high-1)*(x-low);
    }
    template<bool amplifier>
    double process(double x,double drive,double mix,double root,double freq,
                   double biasAmount,double dcRate,double* meter,double clipMix=0){
        const double high=root*root;
        const double u=shelf(x,pre,freq*root,high);
        double y=0;
        if constexpr(amplifier){
            // PeakShifter Tanh. Bias changes positive headroom only.
            const double limit=1/drive;
            const double headroom=u>0?limit*(1-(2./3)*biasAmount):limit;
            y=headroom*std::tanh(u/headroom);
            if(biasAmount>0 || dc!=0){
                const double extra=u>0 && biasAmount>0?y-limit*std::tanh(u*drive):0;
                dc+=dcRate*(extra-dc);
                if(std::abs(dc)<1.e-20)dc=0;
            }
        }else if(clipMix==0)y=cubic(u,drive);
        else {
            // Crossfade inside the existing emphasis pair during mode changes.
            // Both curves share the same drive-compensated maximum level.
            const double clipped=clip(u,1/drive,.10);
            y=clipMix==1?clipped:blend(cubic(u,drive),clipped,clipMix);
        }
        if(meter && std::abs(u)>1.e-7)
            *meter=std::max(*meter,mix*(1-y/u));
        return x+mix*shelf(y-u-dc,post,freq/root,1/high);
    }
};
struct Peaks {double reduction=0,compression=0,summing=0,amplifier=0;};
struct Engine {
    struct Channel {
        Delay<latency> raw;
        Shaper sum,amp,last;
        Emphasis before,after;
    } c[2];
    // Each residual stage can depend on 20 past inputs and 20 pending
    // contributions. Keep the output dry until skipped histories are fresh.
    int refill=0;
    const Filters filters{};
    bool watchPeaks=false;
    LevelMeter inputMeter,outputMeter;
    Dynamics detector;
    Peaks peaks{};
    Values target{},now{},step{},previous{};
    double rate=48000,dcRate=0;
    int ramp=0,mode=2;
    bool fresh=true,zeroLatency=false;
    void reset(double sr){
        rate=std::clamp(sr,1200.,768000.);fresh=true;ramp=0;peaks={};
        inputMeter.prepare(rate);outputMeter.prepare(rate);
        detector={};detector.setup(rate);
        for(auto& ch:c){
            ch=Channel{};
            ch.sum.direct=ch.amp.direct=ch.last.direct=zeroLatency;
        }
    }
    void setLatencyMode(bool zero){
        if(zeroLatency==zero)return;
        // Never combine delay histories from paths reporting different latency.
        // This private mode is intended to be changed while transport is stopped.
        zeroLatency=zero;
        reset(rate);
    }
    void set(const Values& v){
        if(!fresh && previous==v)return;
        auto p=[&](int i){return plain(i,v[i]);};
        mode=zeroLatency?0:int(p(oversampling));
        const double internal=rate*(1<<mode);
        dcRate=-std::expm1(-2*pi*5/internal);
        if(fresh || v[attack]!=previous[attack] || v[release]!=previous[release])
            detector.set(p(attack),p(release));
        previous=v;
        target=v;
        for(int i:{inputTrim,sumDrive,ampDrive,makeup,ceiling,outputTrim})target[i]=gain(p(i));
        target[sumDrive]/=gain(-1);
        target[threshold]=p(threshold);target[knee]=p(knee);
        target[ratio]=1-1/p(ratio);
        for(int i:{sumHz,ampHz})target[i]=std::tan(pi*std::min(p(i),rate*.45)/internal);
        target[sumGain]=gain(.5*p(sumGain)*v[sumEmph]);
        target[ampGain]=gain(.5*p(ampGain)*v[ampEmph]);
        const double g=std::tan(pi*p(scHP)/rate);
        target[scHP]=g/(1+g);
        if(fresh){
            now=target;fresh=false;ramp=refill=0;
        }else{
            ramp=std::max(refill+1,int(.015*rate));
            for(int i=0;i<parameterCount;++i)step[i]=(target[i]-now[i])/ramp;
            if(refill)step[bypass]=(target[bypass]-now[bypass])/(ramp-refill);
        }
    }
    Pair process(Pair x,int channels){
        if(ramp>0){
            if(--ramp==0)now=target;
            else {
                for(int i=0;i<parameterCount;i++)now[i]+=step[i];
                if(refill){--refill;now[bypass]=1;}
            }
        }
        const auto& v=now;
        Pair dry{},in{};
        const bool meter=watchPeaks && v[bypass]<.5;
        for(int i=0;i<channels;i++){
            auto& ch=c[i];
            dry[i]=zeroLatency?x[i]:ch.raw.push(x[i]);
            in[i]=std::clamp(x[i]*v[inputTrim],-256.,256.);
            if(v[sumOn]==0)ch.before={};
            x[i]=ch.sum.run(in[i],mode,filters,v[sumOn]>0,[&](double z){
                return ch.before.process<false>(z,v[sumDrive],v[sumOn],v[sumGain],v[sumHz],
                    0,0,meter?&peaks.summing:nullptr,v[sumMode]);
            });
        }
        inputMeter.push(in[0],in[channels-1]);
        const double gr=detector.tick(x,channels,v[scHP],v[threshold],v[ratio],v[knee]);
        peaks.compression=std::max(peaks.compression,gr*v[compOn]*(1-v[bypass]));
        // Keep summing and detection live for accurate gain recovery. Skip
        // the memoryless clipper; keep the amp running for shelves, bias
        // and the DC servo tail. The meters still follow input and dry output.
        const bool dryOnly=!ramp && v[bypass]==1;
        const bool skipAmp=dryOnly && v[ampGain]==1 && v[bias]==0 &&
            c[0].after.dc==0 && (channels==1 || c[1].after.dc==0);
        // Continue updating amp input history even while its curve sleeps.
        // Refill 20 pending amp samples (if skipped) and 40 for the clipper.
        if(dryOnly)refill=skipAmp && v[ampOn]>0?60:40;
        const double cg=blend(1.,gain(-gr)*v[makeup],v[compOn]*v[mix]);
        for(int i=0;i<channels;i++){
            auto& ch=c[i];
            if(v[ampOn]==0 || skipAmp)ch.after={};
            const double colored=ch.amp.run(x[i]*cg,mode,filters,v[ampOn]>0 && !skipAmp,[&](double z){
                return ch.after.process<true>(z,v[ampDrive],v[ampOn],v[ampGain],v[ampHz],
                    v[bias],dcRate,meter?&peaks.amplifier:nullptr);
            });
            if(dryOnly)continue;
            double out=ch.last.run(colored,mode,filters,v[clipOn]>0,[&](double z){
                double w=blend(z,clip(z,v[ceiling],v[widthPct]),v[clipOn]);
                if(std::abs(z)>1.e-8)peaks.reduction=std::max(peaks.reduction,(1-w/z)*(1-v[bypass]));
                return w;
            });
            // The residual FIR preserves the linear path but can attenuate
            // clipping near Nyquist or ring beyond the internal threshold.
            // Enforce a sample ceiling after it, before trim/global bypass.
            // Use the module's existing enable ramp rather than switching
            // the final guard abruptly. This is not a true-peak limiter.
            if(v[clipOn]>0 && std::abs(out)>v[ceiling]){
                const double limited=blend(out,std::copysign(v[ceiling],out),v[clipOn]);
                peaks.reduction=std::max(peaks.reduction,(1-limited/out)*(1-v[bypass]));
                out=limited;
            }
            x[i]=blend(out*v[outputTrim],dry[i],v[bypass]);
        }
        if(dryOnly)x=dry;
        outputMeter.push(x[0],x[channels-1]);
        return x;
    }
};
}


