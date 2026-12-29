#pragma once

// Independent scalar schedule from v0.4.1. Include disabled blocks with
// pending residuals, every phase, ring wraps and changes of sample rate ratio.
static void checkResidualSchedule(){
    Filters filters;
    std::array<double,41> two{};
    std::array<double,81> four{};
    designFir<2>(two);designFir<4>(four);
    Shaper optimized;
    double history[21]{},delta[21]{};
    auto shape=[](double z){return clip(z,.33,.2);};
    for(int n=0;n<12000;n++){
        const int os=(n/47)%3, f=1<<os;
        const bool enabled=(n%139)<118;
        const double x=.7*std::sin(n*.53)+.25*std::cos(n*.017);
        const int i=n%21;
        history[i]=x;
        if(enabled && !os){
            const double u=history[(i+11)%21];
            delta[(i+10)%21]+=shape(u)-u;
        }else if(enabled){
            const auto* h=f==2?two.data():four.data();
            for(int p=0;p<f;p++){
                double u=0;
                for(int j=p,k=0;j<=20*f;j+=f,++k)u+=h[j]*history[(i+21-k)%21];
                u*=f;
                const double d=shape(u)-u;
                for(int k=p?1:0;k<=20;k++)delta[(i+k)%21]+=h[k*f-p]*d;
            }
        }
        const double ref=history[(i+1)%21]+delta[i];
        delta[i]=0;
        check(std::abs(optimized.run(x,os,filters,enabled,shape)-ref)<1.e-13,
              "residual response matches scalar schedule");
    }
}

static void checkBypassRecovery(){
    for(int sr:{44100,48000,96000})for(int mode=0;mode<3;mode++)
    for(int channels:{1,2})for(int driven:{0,1}){
        auto settings=defaults;
        settings[oversampling]=.5*mode;
        settings[threshold]=specs[threshold].norm(-24);
        settings[clipOn]=1;
        settings[ceiling]=specs[ceiling].norm(-12);
        if(driven){
            settings[bias]=.7;
            settings[ampGain]=specs[ampGain].norm(9);
            settings[sumGain]=specs[sumGain].norm(-6);
        }
        Engine wet,test;
        configure(wet,settings,sr);
        configure(test,settings,sr);
        test.watchPeaks=true;
        const int fade=int(.015*sr);
        auto source=[&](int i){
            const double level=i<3*fade?.85:.12;
            return Pair{level*std::sin(i*.13),channels==1?0.:level*std::cos(i*.031)};
        };
        for(int i=0;i<7*fade;i++){
            if(i==fade || i==5*fade){
                settings[bypass]=i==fade;
                test.set(settings);
            }
            const auto in=source(i);
            const auto reference=wet.process(in,channels);
            test.inputMeter.beginBlock();test.outputMeter.beginBlock();test.peaks={};
            const auto y=test.process(in,channels);
            const auto dry=source(i-latency);
            const double mix=test.now[bypass];
            check(test.detector.gr==wet.detector.gr,"detector follows program during bypass");
            for(int ch=0;ch<channels;ch++)
                check(std::abs(y[ch]-blend(reference[ch],dry[ch],mix))<1.e-12,
                      "no stale samples or missing tail on bypass re-entry");
            if(i>=2*fade && i<5*fade){
                check(y==dry && test.refill>0,"settled bypass exactly dry");
                check(test.outputMeter.reading.left==std::abs(dry[0]) &&
                      test.inputMeter.reading.left==std::abs(in[0]) &&
                      test.peaks.reduction==0 && test.peaks.compression==0 &&
                      test.peaks.summing==0 && test.peaks.amplifier==0,"dry meter semantics");
            }
            if(i>=6*fade)check(mix==0,"normal fade duration retained");
        }
    }
}
