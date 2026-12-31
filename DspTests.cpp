#include "Dsp.h"
#include <cstdio>
#include <cstdlib>
using namespace dundasbus;
void check(bool pass,const char* msg){
    if(!pass){std::fprintf(stderr,"Failed: %s\n",msg);std::exit(1);}
}
void configure(Engine& e,Values v,double rate=48000){ e.reset(rate);e.set(v); }
#include "DspPerfTests.h"
static void checkSummingMode(){
    check(defaults[sumMode]==0,"Cubic is the default");
    auto v=defaults;
    v[compOn]=v[ampOn]=v[clipOn]=0;
    v[sumMode]=1;
    v[sumDrive]=specs[sumDrive].norm(-1); // unity threshold
    Engine e;
    e.setLatencyMode(true);
    e.watchPeaks=true;
    // The output clipper controls must not change the Summing knee.
    for(double width:{0.,1.}){
        v[widthPct]=width;
        configure(e,v);
        for(double x:{.1,.8,.9,.95,1.,1.05,1.1,1.5}){
            e.peaks={};
            const auto y=e.process({x,-x},2);
            const double expected=x<=.9?x:x>=1.1?1.:x-(x-.9)*(x-.9)/.4;
            check(std::abs(y[0]-expected)<1.e-12 && std::abs(y[1]+expected)<1.e-12,
                  "symmetric fixed 10 percent knee");
            check(std::abs(e.peaks.summing-(1-expected/x))<1.e-12,"Summing Clip meter");
        }
    }
    for(int mode:{0,1,0}){
        v[sumMode]=mode;
        const double from=e.process({.8,0},1)[0];
        e.set(v);
        const double to=mode?.8:cubic(.8,1);
        for(int i=1;i<=720;++i)
            check(std::abs(e.process({.8,0},1)[0]-blend(from,to,i/720.))<1.e-12,
                  "Summing curve change follows 15 ms ramp");
    }
    v[sumMode]=1;
    for(double os:{0.,.5,1.}){
        v[oversampling]=os;
        e.setLatencyMode(false);
        configure(e,v);
        for(int i=0;i<160;++i)
            check(e.process({i==0?.5:0.,0},1)[0]==(i==latency?.5:0.),
                  "Clip preserves low-level samples and compensated delay");
        for(int i=0;i<256;++i)e.process({1.5,0},1);
        check(std::abs(e.process({1.5,0},1)[0]-1)<1.e-5,"Clip shaves oversampled peaks");
    }
}
int main(){
    checkSummingMode();
    checkResidualSchedule();
    checkBypassRecovery();
    Engine e;
    for(int id:{sumGain,ampGain}){
        const double db[]={-24,-12,-6,-3,0,3,6,12,24};
        for(int i=0;i<=8;i++)check(plain(id,i/8.)==db[i],"emphasis gain marks");
        for(int i=-240;i<=240;i++){
            const double n=specs[id].norm(i*.1);
            check(std::abs(plain(id,hostValue(id,n))-i*.1)<1.e-10,"continuous shelf gain");
        }
    }
    // Emphasis affects the nonlinear difference only.
    for(int stage:{sumOn,ampOn}){
        auto measure=[&](double level,double frequency,double emphasis,double biasValue){
            auto v=defaults;
            v[sumOn]=v[ampOn]=v[compOn]=v[oversampling]=0;v[stage]=1;
            v[sumDrive]=v[ampDrive]=specs[ampDrive].norm(0);
            v[sumGain]=v[ampGain]=specs[ampGain].norm(emphasis);v[bias]=biasValue;
            configure(e,v);
            double energy=0,dc=0,second=0,quadrature=0;
            for(int i=0;i<48000;i++){
                const double phase=2*pi*frequency*i/48000;
                const double y=e.process({level*std::sin(phase),0},1)[0];
                if(i>=24000){
                    energy+=y*y;dc+=y;
                    second+=y*std::sin(2*phase);quadrature+=y*std::cos(2*phase);
                }
            }
            check(std::abs(dc/24000)<1.e-6,"no residual DC");
            return Pair{std::sqrt(energy/12000)/level,std::hypot(second,quadrature)/12000};
        };
        for(double emphasis:{-24.,-12.,0.,12.,24.}){
            for(double hz:{80.,1000.,8000.})
                check(std::abs(measure(1.e-5,hz,emphasis,0)[0]-1)<1.e-7,"linear response stays flat");
        }
        check(measure(.35,8000,9,0)[0]<measure(.35,8000,0,0)[0]-.04,"positive emphasis raises saturation");
        check(measure(.35,8000,-9,0)[0]>measure(.35,8000,0,0)[0],"negative emphasis reduces saturation");
        if(stage==ampOn){
            check(measure(.7,1000,0,0)[1]<1.e-8,"symmetric Tanh");
            check(measure(.7,1000,0,.6)[1]>.01,"bias adds even harmonics");
        }
    }
    {
        Engine reference;
        auto settings=defaults;
        settings[compOn]=0;
        for(int mode=0;mode<3;mode++){
            settings[oversampling]=.5*mode;
            configure(e,settings);configure(reference,settings);
            e.watchPeaks=true;
            for(int j=0;j<5600;j++){
                if(j==900) check(e.peaks.summing==0 && e.peaks.amplifier==0,"silent meters");
                if(j==2000 || j==3600){
                    settings[bias]=j==2000?0:1;
                    e.set(settings);reference.set(settings);
                }
                Pair x{0,j<900?0:.6*std::sin(j*.17)};
                check(e.process(x,2)==reference.process(x,2),"watching both LEDs leaves audio unchanged");
            }
            check(e.peaks.summing>.001 && e.peaks.amplifier>.001,"both LEDs respond to right channel");
            for(int off:{sumOn,ampOn,bypass}){
                auto disabled=settings;
                disabled[off]=off==bypass?1:0;
                configure(e,disabled);
                for(int j=0;j<1024;j++)e.process({.8*std::sin(j*.21),0},1);
                check((e.peaks.summing>0)==(off==ampOn) &&
                      (e.peaks.amplifier>0)==(off==sumOn),"independent LED bypass");
            }
            settings[bias]=.5;
        }
        e.watchPeaks=false;
    }
    for(int mode=0;mode<3;mode++)for(int sr:{32000,44100,48000,88200,96000,192000}){
        auto v=defaults;
        v[oversampling]=mode*.5;
        v[clipOn]=1;
        for(int channels:{1,2}){
            configure(e,v,sr);
            double peak=0;int pos=0;
            for(int i=0;i<1000;i++){
                auto y=e.process({i==0?.08:0.,0},channels);
                check(std::isfinite(y[0])&&std::abs(y[1])<1.e-7,"channel isolation");
                if(std::abs(y[0])>peak){peak=std::abs(y[0]);pos=i;}
            }
            check(pos==latency && peak>.03,"wet latency");
        }
        for(int allOff:{0,1}){
            auto b=v;
            if(allOff)b[sumOn]=b[ampOn]=b[clipOn]=b[compOn]=0;
            else b[bypass]=1;
            configure(e,b,sr);
            for(int i=0;i<2000;i++){
                double x=1.3*std::sin(.71*i);
                auto y=e.process({x,-x},2);
                double ref=i<latency?0:1.3*std::sin(.71*(i-latency));
                check(y[0]==ref && y[1]==-ref,"bit-exact delayed dry path");
            }
        }
    }
    auto v=defaults;
    v[sumOn]=v[ampOn]=v[scHP]=v[knee]=0;
    v[threshold]=specs[threshold].norm(-16);
    v[attack]=specs[attack].norm(10);v[release]=specs[release].norm(100);
    for(int id:{ratio,attack,release}){
        check(!specs[id].steps() && hostValue(id,.667)==.667,"continuous VST3 automation");
        for(int i=0;i<=1000;i++){
            const double n=i*.001;
            check(std::abs(specs[id].norm(plain(id,n))-n)<1.e-12,"continuous range round trip");
        }
    }
    check(plain(ratio,0)==1 && plain(attack,1)==100 && plain(release,1)==1000,"compressor ranges");
    check(hostValue(oversampling,.667)==1,"VST3 choice bins");
    configure(e,v);
    for(int i=0;i<48000;i++){
        double x=std::sin(i*pi/24)*gain(-6);
        auto y=e.process({x,-.125*x},2);
        check(y[1]==-.125*y[0],"linked gain, including inverted stereo");
        if(i==500)check(e.detector.gr>4.6 && e.detector.gr<4.9,"attack timing");
    }
    check(std::abs(e.detector.gr-5)<.001,"2:1 plateau");
    for(int i=0;i<4800;i++)e.process({},2);
    check(e.detector.gr>3.4 && e.detector.gr<3.7,"100 ms release");
    // Compare short and sustained 1 kHz bursts with Pro-C 3 Bus at 2:1.
    for(int sr:{48000,96000}){
        auto burst=[&](int length,int recovery){
            Dynamics detector;
            detector.setup(sr);detector.set(10,100);
            for(int i=0;i<sr*(length+recovery)/1000;i++){
                double x=i<sr*length/1000?gain(-6)*std::sin(2000*pi*i/sr):0;
                detector.tick({x,x},2,0,-16,.5,6);
            }
            return detector.gr;
        };
        const auto near=[](double a,double b){return std::abs(a-b)<.2;};
        check(near(burst(10,0),4.69),"Bus attack");
        check(near(burst(30,100),1.30) && near(burst(1000,100),3.53),"program release");
        check(near(burst(30,500),.23) && near(burst(1000,500),1.22),"release tails");
    }
    for(double r:{1.,1.5,2.,3.,4.,10.}){
        check(Dynamics::reduction(-3,1-1/r,6)==0,"knee start");
        check(std::abs(Dynamics::reduction(10,1-1/r,6)-10*(1-1/r))<1.e-9,"ratio above knee");
    }
    v[scHP]=specs[scHP].norm(200);
    configure(e,v);
    for(int i=0;i<48000;i++)e.process({.4*std::sin(i*pi/600),0},2);
    check(e.detector.gr<.1,"sidechain rejects low frequencies");
    v[compOn]=0;v[clipOn]=1;v[ceiling]=specs[ceiling].norm(-6);
    v[widthPct]=0;v[oversampling]=0;
    configure(e,v);
    for(int i=0;i<1000;i++){
        auto y=e.process({2,-2},2);
        if(i>=latency)check(std::abs(y[0]-gain(-6))<1.e-10 && y[0]==-y[1],"hard clip");
    }
    // The delayed linear path can bypass the nonlinear residual near
    // Nyquist. Guard the sample ceiling after oversampling, not just the
    // interpolated samples; preserve trim, module off and global bypass.
    for(int sr:{44100,48000,96000})for(int mode=0;mode<3;mode++){
        auto settings=defaults;
        settings[sumOn]=settings[ampOn]=settings[compOn]=0;
        settings[clipOn]=1;settings[oversampling]=mode*.5;
        settings[ceiling]=specs[ceiling].norm(-6);
        const double limit=gain(-6);
        for(double width:{0.,.10,1.}){
            settings[widthPct]=width;
            for(double hz:{997.,10000.,sr*.47,sr*.49}){
                configure(e,settings,sr);
                for(int i=0;i<4096;i++){
                    const double x=.95*std::sin(2*pi*hz*i/sr);
                    auto y=e.process({x,-x},2);
                    check(std::abs(y[0])<=limit+1.e-12 && y[1]==-y[0],"post-OS stereo sample ceiling");
                }
            }
        }
        settings[widthPct]=0;
        configure(e,settings,sr);
        for(int i=0;i<4096;i++){
            const double x=.95*std::sin(2*pi*sr*.47*i/sr);
            e.process({x,0},1);
        }
        check(e.peaks.reduction>.46,"safety clamp contributes to clip meter");
        configure(e,settings,sr);
        for(int i=0;i<1024;i++){
            double x=.05*std::sin(i*.03);
            auto y=e.process({x,0},1);
            double expected=i<latency?0:.05*std::sin((i-latency)*.03);
            check(y[0]==expected,"hard clip stays linear below threshold");
        }
        Engine untrimmed;
        configure(untrimmed,settings,sr);
        settings[outputTrim]=specs[outputTrim].norm(6);
        configure(e,settings,sr);
        for(int i=0;i<4096;i++){
            auto ref=untrimmed.process({.95,-.95},2);
            auto y=e.process({.95,-.95},2);
            check(y[0]==ref[0]*gain(6) && y[1]==-y[0],"output trim remains after the ceiling");
            if(i>=512)check(y[0]>.95*limit*gain(6),"trim may exceed the internal ceiling");
        }
        for(int off:{clipOn,bypass}){
            auto disabled=settings;
            disabled[off]=off==bypass?1:0;
            configure(e,disabled,sr);
            for(int i=0;i<1024;i++){
                double x=.95*std::sin(i*.71);
                double delayed=i<latency?0:.95*std::sin((i-latency)*.71);
                auto y=e.process({x,-x},2);
                double expected=off==clipOn?delayed*gain(6):delayed;
                check(y[0]==expected && y[1]==-expected,"ceiling disabled with module or global bypass");
            }
        }
        settings[outputTrim]=defaults[outputTrim];
        settings[clipOn]=0;
        configure(e,settings,sr);
        double previous=0;
        for(int i=0;i<1024;i++)previous=e.process({.95,0},1)[0];
        for(int enable:{1,0}){
            settings[clipOn]=enable;
            e.set(settings);
            for(int i=0;i<int(.03*sr);i++){
                const double y=e.process({.95,0},1)[0];
                check(std::abs(y-previous)<.01,"clip enable/disable ramp stays smooth");
                previous=y;
            }
            check(std::abs(previous-(enable?limit:.95))<1.e-4,"clip enable/disable settles");
        }
        settings[clipOn]=1; e.set(settings);
        for(int next:{0,1,2}){
            settings[oversampling]=next*.5;
            e.set(settings);
            for(int i=0;i<int(.03*sr)+1024;i++){
                double x=.95*std::sin(2*pi*sr*.49*i/sr);
                auto y=e.process({x,-x},2);
                if(i>=int(.03*sr))
                    check(std::abs(y[0])<=limit+1.e-12 && y[1]==-y[0],"ceiling after settled OS change");
            }
        }
    }
    for(int sr:{44100,96000}){
        configure(e,defaults,sr);
        for(int i=0;i<sr;i++){
            if(i%479==0){
                v=defaults;v[oversampling]=(i%3)*.5;
                v[ampOn]=i%2;v[sumOn]=(i/3)%2;v[clipOn]=(i/5)%2;
                v[bias]=(i%71)/70.;v[sumGain]=(i/9)%2;v[ampGain]=(i/7)%2;
                v[sumHz]=(i/11)%2;v[ampHz]=(i/13)%2;
                v[bypass]=(i/7)%2;v[ampDrive]=(i/13)%2;
                v[ratio]=(i%131)/130.;v[attack]=(i%237)/236.;v[release]=(i%113)/112.;
                e.set(v);
            }
            auto y=e.process({.2*std::sin(i*.02),.24*std::cos(i*.018)},2);
            for(double s:y)check(std::isfinite(s)&&std::abs(s)<2,"automated mode changes");
        }
    }
    // Zero Latency is a separate processing path at 1x, not merely a
    // different host-reported delay or a change to the saved OS parameter.
    for(int sr:{32000,44100,48000,96000,192000})for(int channels:{1,2}){
        auto settings=defaults;
        settings[sumOn]=settings[ampOn]=settings[clipOn]=settings[compOn]=0;
        settings[oversampling]=1;
        Engine direct,normal;
        direct.reset(sr);direct.setLatencyMode(true);direct.set(settings);
        check(direct.mode==0,"zero latency forces 1x");
        for(int i=0;i<1024;i++){
            Pair x{i==0?.5:.2*std::sin(i*.1),channels==2?-.25:0.};
            check(direct.process(x,channels)==x,"zero latency dry path is sample exact");
        }
        // Compare the complete direct chain to the time-aligned normal 1x
        // chain, including stereo linking, program release, emphasis and bias.
        settings[sumOn]=settings[ampOn]=settings[compOn]=1;
        settings[sumGain]=specs[sumGain].norm(12);
        settings[ampGain]=specs[ampGain].norm(-6);
        settings[bias]=.65;
        settings[threshold]=specs[threshold].norm(-24);
        settings[ampDrive]=specs[ampDrive].norm(6);
        settings[sumDrive]=specs[sumDrive].norm(9);
        settings[ceiling]=specs[ceiling].norm(-12);
        settings[outputTrim]=specs[outputTrim].norm(3);
        for(int curve:{0,1})for(double width:{0.,.25,1.})for(int clipEnabled:{0,1}){
            settings[sumMode]=curve;
            settings[widthPct]=width;
            settings[clipOn]=clipEnabled;
            configure(direct,settings,sr);
            auto delayed=settings; delayed[oversampling]=0;
            configure(normal,delayed,sr);
            std::array<Pair,latency> output{};
            for(int i=0;i<4096;i++){
                const double l=i%131==0?.9:.4*std::sin(i*.15);
                const double r=channels==2?-.27*std::sin(i*.28):0.;
                auto y=direct.process({l,r},channels);
                auto old=normal.process({l,r},channels);
                for(int ch=0;ch<channels;ch++){
                    check(std::abs(old[ch]-output[i%latency][ch])<1.e-11,
                          "zero latency matches delayed nonlinear 1x processing");
                    if(clipEnabled)check(std::abs(y[ch])<=gain(-12)*gain(3)+1.e-12,
                                         "direct clipping ceiling before trim");
                }
                output[i%latency]=y;
            }
        }
        settings[bypass]=1;
        configure(direct,settings,sr);
        for(int i=0;i<1024;i++){
            Pair x{1.4*std::sin(i*.71),channels==2?-.3:0.};
            check(direct.process(x,channels)==x,"zero latency global bypass is sample exact");
        }
        direct.setLatencyMode(false);
        direct.set(settings);
        check(direct.mode==2,"return to saved OS");
        for(int i=0;i<=latency;i++){
            Pair impulse{.5,channels==2?-.25:0.};
            check(direct.process(i==0?impulse:Pair{},channels)==(i==latency?impulse:Pair{}),
                  "return to compensated bypass without old history");
        }
        direct.setLatencyMode(true);
        direct.set(settings);
        check(direct.process({.5,0.},channels)==Pair{.5,0.},"return to direct bypass");
        for(double os:{0.,.5,1.}){
            settings[oversampling]=os;
            direct.set(settings);
            check(direct.mode==0,"ignore host OS changes in zero latency path");
        }
    }
    std::puts("DundasBus DSP tests passed.");
}
