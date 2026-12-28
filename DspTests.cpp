#include "Dsp.h"
#include <cstdio>
#include <cstdlib>
using namespace dundasbus;
void check(bool pass,const char* msg){
    if(!pass){std::fprintf(stderr,"Failed: %s\n",msg);std::exit(1);}
}
void configure(Engine& e,Values v,double rate=48000){ e.reset(rate);e.set(v); }
int main(){
    Engine e;
    const auto center=balancedTubes(.5),old=tube::parameters(50,50);
    check(center.a==old.a && center.b==old.b && center.g==old.g,"50/50 is the original pair");
    for(int i=0;i<=100;++i){
        auto t=balancedTubes(.01*i);
        check(std::abs(t.a*t.b*t.g-old.g)<2.e-7,"balance holds small-signal gain");
    }
    check(balancedTubes(0).a==tube::parameters(65,35).a && balancedTubes(1).b==tube::parameters(35,65).b,"tube endpoints");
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
                    settings[balance]=j==2000?0:1;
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
            settings[balance]=.5;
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
    v[attack]=.8;v[release]=0;
    check(hostValue(attack,.667)==.8 && hostValue(attack,.834)==1,"VST3 choice bins");
    configure(e,v);
    for(int i=0;i<48000;i++){
        double x=std::sin(i*pi/24)*gain(-6);
        auto y=e.process({x,-.125*x},2);
        check(y[1]==-.125*y[0],"linked gain, including inverted stereo");
        if(i==500)check(e.detector.gr>2.4 && e.detector.gr<2.65,"attack timing");
    }
    check(std::abs(e.detector.gr-5)<.001,"2:1 plateau");
    for(int i=0;i<4800;i++)e.process({},2);
    check(e.detector.gr>1.42 && e.detector.gr<1.51,"100 ms release");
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
    for(int sr:{44100,96000}){
        configure(e,defaults,sr);
        for(int i=0;i<sr;i++){
            if(i%479==0){
                v=defaults;v[oversampling]=(i%3)*.5;
                v[ampOn]=i%2;v[sumOn]=(i/3)%2;v[clipOn]=(i/5)%2;
                v[bypass]=(i/7)%2;v[ampDrive]=(i/13)%2;
                e.set(v);
            }
            auto y=e.process({.2*std::sin(i*.02),.24*std::cos(i*.018)},2);
            for(double s:y)check(std::isfinite(s)&&std::abs(s)<2,"automated mode changes");
        }
    }
    std::puts("DundasBus DSP tests passed.");
}
