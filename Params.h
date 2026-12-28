#pragma once
#include <array>
#include <cmath>
#include <algorithm>
#include <string>
#include <vector>

namespace dundasbus {
// Append only. Preset files and DAW automation use these IDs.
enum Id {
    bypass, inputTrim, sumOn, sumDrive, compOn, threshold, ratio, attack, release,
    knee, scHP, makeup, mix, ampOn, ampDrive, lift, clipOn, ceiling, widthPct,
    outputTrim, oversampling, balance, parameterCount
};
using Values = std::array<double,parameterCount>;
constexpr double autoReleaseMs=2001; // The clockwise endpoint is reserved for Auto.
struct Spec {
    std::string title, unit;
    double low, high, initial;
    std::vector<std::string> options{};
    // Interpolate between the old switch positions so saved settings and
    // automation at those positions still address the same values.
    std::vector<double> marks{};
    int steps() const { return options.empty()?0:int(options.size())-1; }
    double plain(double n) const {
        if(marks.empty())return low+(high-low)*n;
        const double pos=std::clamp(n,0.,1.)*(marks.size()-1);
        const size_t i=std::min(size_t(pos),marks.size()-2);
        return marks[i]+(pos-i)*(marks[i+1]-marks[i]);
    }
    double norm(double p) const {
        p=std::clamp(p,low,high);
        if(marks.empty())return (p-low)/(high-low);
        size_t i=0;
        while(i+2<marks.size() && p>marks[i+1])++i;
        return (i+(p-marks[i])/(marks[i+1]-marks[i]))/(marks.size()-1);
    }
};
inline const Spec specs[parameterCount]={
    {"Bypass","",0,1,0,{"Off","On"}},
    {"Input","dB",-24,24,0},
    {"Summing","",0,1,1,{"Off","On"}},
    {"Summing Drive","dB",-24,12,-9},
    {"Compressor","",0,1,1,{"Off","On"}},
    {"Threshold","dB",-48,0,-12},
    {"Ratio",":1",2,10,2,{},{2,4,10}},
    {"Attack","ms",.1,30,30,{},{.1,.3,1,3,10,30}},
    {"Release","ms",100,autoReleaseMs,autoReleaseMs,{},{100,300,600,1200,autoReleaseMs}},
    {"Knee","dB",0,18,6},
    {"Sidechain HPF","Hz",0,300,80},
    {"Makeup","dB",-12,18,0},
    {"Compressor Mix","%",0,100,100},
    {"Amplifier","",0,1,1,{"Off","On"}},
    {"Amplifier Drive","dB",-24,12,-12},
    {"HF Lift","",0,1,0,{"Off","On"}},
    {"Clipper","",0,1,0,{"Off","On"}},
    {"Clip Threshold","dBFS",-24,0,-1},
    {"Clip Knee","%",0,100,10},
    {"Output","dB",-24,24,0},
    {"Oversampling","",0,2,2,{"Off","2x","4x"}},
    {"Balance (Triode)","%",35,65,50}
};
inline double snap(int id,double n) {
    int s=specs[id].steps();
    return s?std::round(n*s)/s:n;
}
// VST3 StringListParameter partitions [0,1] into equal-width buckets.
// Some hosts send bucket interiors rather than the discrete tick values.
inline double hostValue(int id,double value) {
    const double n=std::clamp(value,0.,1.);
    const int s=specs[id].steps();
    return s?std::min(s,int(n*(s+1)))/double(s):n;
}
inline double plain(int id,double n){return specs[id].plain(snap(id,n));}
inline const Values defaults=[] {
    Values v{};
    for(int i=0;i<parameterCount;++i)v[i]=specs[i].norm(specs[i].initial);
    return v;
}();
}
