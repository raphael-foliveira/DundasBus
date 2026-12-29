// Standalone, non-real-time benchmark. Copy this file beside the reference
// Dsp.h (or compile it with a matching include path) to measure the same cases.
#include "Dsp.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <algorithm>
using namespace dundasbus;

int main(int argc,char** argv){
    const int blocks=argc>1?std::max(1,std::atoi(argv[1])):512;
    const int runs=argc>2?std::max(1,std::atoi(argv[2])):5;
    constexpr int block=64;
    using Clock=std::chrono::steady_clock;
    std::puts("rate,channels,os,case,meters,ns_per_frame,checksum");
    for(int rate:{44100,48000,96000}){
        std::vector<Pair> input(blocks*block);
        for(size_t i=0;i<input.size();i++){
            const double t=i*(2*pi/rate);
            input[i]={.52*std::sin(t*997)+.22*std::sin(t*8171),
                      .44*std::cos(t*1231)+.28*std::sin(t*6737)};
        }
        for(int channels:{1,2})for(int os:{1,2,4})for(int test=0;test<5;test++)
        for(bool meters:{false,true}){
            const char* names[]={"default","driven","bypass","driven_bypass","off"};
            auto v=defaults;
            v[oversampling]=os==1?0:os==2?.5:1;
            if(test==1 || test==3){
                v[sumDrive]=v[ampDrive]=1;
                v[sumGain]=specs[sumGain].norm(12);
                v[ampGain]=specs[ampGain].norm(-9);
                v[bias]=.8;v[clipOn]=1;v[ceiling]=.5;
            }
            if(test==2 || test==3)v[bypass]=1;
            if(test==4)v[sumOn]=v[compOn]=v[ampOn]=v[clipOn]=0;
            Engine engine;
            engine.reset(rate);
            engine.watchPeaks=meters;
            auto render=[&](){
                double sum=0;
                for(int b=0;b<blocks;b++){
                    engine.set(v);
                    engine.inputMeter.beginBlock();engine.outputMeter.beginBlock();
                    engine.peaks={};
                    for(int j=0;j<block;j++){
                        auto y=engine.process(input[b*block+j],channels);
                        sum+=y[0]+(channels==2?y[1]:0.);
                    }
                    const auto& p=engine.peaks;
                    sum+=p.summing+p.amplifier+p.reduction+p.compression+
                        engine.inputMeter.reading.vu+engine.outputMeter.reading.vu;
                }
                return sum;
            };
            double checksum=render();
            std::vector<double> times;
            for(int r=0;r<runs;r++){
                const auto start=Clock::now();
                checksum+=render();
                const auto dt=Clock::now()-start;
                times.push_back(std::chrono::duration<double,std::nano>(dt).count()/input.size());
            }
            std::sort(times.begin(),times.end());
            std::printf("%d,%d,%d,%s,%d,%.3f,%.17g\n",rate,channels,os,names[test],int(meters),times[runs/2],checksum);
        }
    }
}
