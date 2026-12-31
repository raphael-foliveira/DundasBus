// Load the actual x64 binary into a hidden window and exercise the native editor.
#include "Params.h"
#include "ReductionMeter.h"
#include "Plugin.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"
#include "public.sdk/source/common/memorystream.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/base/ipluginbase.h"
#include "pluginterfaces/base/keycodes.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/gui/iplugview.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdio>
#include <cstring>
using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace dundasbus;

void require(bool ok,const char* name)
{
    if (!ok) { std::fprintf(stderr,"Failed: %s\n",name); std::exit(1); }
}

struct TestHandler final : IComponentHandler {
    IAudioProcessor* audio=nullptr;
    int restarts=0;
    uint32 delay=0;
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID,void** out) override { *out=nullptr; return kNoInterface; }
    tresult PLUGIN_API beginEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID,ParamValue) override { return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID) override { return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override {
        if (flags & kLatencyChanged) {
            ++restarts;
            delay=audio->getLatencySamples();
        }
        return kResultOk;
    }
};

struct TestFrame : IPlugFrame {
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    tresult PLUGIN_API queryInterface(const TUID,void** out) override { *out=nullptr; return kNoInterface; }
    tresult PLUGIN_API resizeView(IPlugView* view,ViewRect* size) override {
        if (view->checkSizeConstraint(size)!=kResultTrue) return kResultFalse;
        return view->onSize(size);
    }
};

int wmain(int argc,wchar_t** argv)
{
    require(argc>=2,"binary path");
    {
        SaturationLight lamp;
        int band=0;
        for(double db:{.005,.1,1.2,3.2,6.2}){
            lamp.update(1-std::pow(10.,-db/20),0,true);
            require(lamp.band()==band++,"saturation colours");
        }
        lamp.update(0,.15,true);
        require(lamp.band()==4,"peak hold");
        lamp.update(0,.17,true);
        require(lamp.band()==0,"decay to unlit");
        lamp.update(.5,.18,true);lamp.update(.5,.19,false);
        require(lamp.band()==0,"immediate dark when bypassed");
    }
    {
        ReductionMeter meter;
        require(!meter.update(0,0) && ReductionMeter::deflection(0)==0 &&
                ReductionMeter::deflection(25)==1,"GR scale endpoints");
        for (int db=1;db<=20;++db)
            require(ReductionMeter::deflection(db)>ReductionMeter::deflection(db-1),"GR tick order");
        meter.update(6,.04);
        const double struck=meter.position;
        require(struck>0 && struck<ReductionMeter::deflection(6),"needle responds to a short hit");
        for (int i=2;i<=25;++i) meter.update(6,i*.04);
        require(meter.position==ReductionMeter::deflection(6),"needle settles on calibrated tick");
        meter.update(0,1.04);
        require(meter.position>struck,"needle returns more slowly than it rises");
        for (int i=27;i<=55;++i) meter.update(0,i*.04);
        require(meter.position==0 && !meter.update(0,2.4),"needle comes to rest");
    }
    {
        MeterPort port;
        port.publish({.125,.75,.5});
        port.publish({.5,.25,.375});
        const auto levels=port.consume();
        require(levels.left==.5 && levels.right==.75 && levels.vu==.375,
                "per-channel maxima and most recent VU");
        const auto empty=port.consume();
        require(empty.left==0 && empty.right==0 && empty.vu<0,"meter poll consumes peaks");
        PeakDisplay led;
        led.update(1.2,0);
        led.update(0,.79);
        require(led.held>0 && led.level<0,"overload holds while bar falls");
        led.update(0,.81);
        require(led.held<0,"overload clears after 800 ms");
    }
    auto lib=LoadLibraryW(argv[1]);
    require(lib,"load module");
    auto init=reinterpret_cast<bool(*)()>(GetProcAddress(lib,"InitDll"));
    auto quit=reinterpret_cast<bool(*)()>(GetProcAddress(lib,"ExitDll"));
    auto factory=reinterpret_cast<IPluginFactory*(*)()>(GetProcAddress(lib,"GetPluginFactory"));
    require(init && quit && factory && init(),"entry points");
    auto f=factory();
    PClassInfo info{};
    require(f && f->getClassInfo(1,&info)==kResultOk,"factory");
    IEditController* ctl=nullptr;
    require(f->createInstance(info.cid,IEditController::iid,(void**)&ctl)==kResultOk,"controller");
    HostApplication host;
    require(ctl->initialize(&host)==kResultOk,"init");
    require(f->getClassInfo(0,&info)==kResultOk,"audio class");
    IComponent* component=nullptr;
    require(f->createInstance(info.cid,IComponent::iid,(void**)&component)==kResultOk,"component");
    require(component->initialize(&host)==kResultOk,"audio init");
    IAudioProcessor* audio=nullptr;
    IConnectionPoint *pc=nullptr,*cc=nullptr;
    require(component->queryInterface(IAudioProcessor::iid,(void**)&audio)==kResultOk &&
            component->queryInterface(IConnectionPoint::iid,(void**)&pc)==kResultOk &&
            ctl->queryInterface(IConnectionPoint::iid,(void**)&cc)==kResultOk,"interfaces");
    pc->connect(cc); cc->connect(pc);

    require(audio->getLatencySamples()==60,"fixed latency");
    auto snapshot=owned(new MemoryStream);
    require(component->getState(snapshot)==kResultOk,"save state");
    snapshot->seek(0,IBStream::kIBSeekSet,nullptr);
    ctl->setParamNormalized(compOn,0);
    require(ctl->setComponentState(snapshot)==kResultOk && ctl->getParamNormalized(compOn)==1,"restore");
    TestHandler handler;
    handler.audio=audio;
    ctl->setComponentHandler(&handler);
    require(ctl->getParameterCount()==parameterCount,"count");
    for(int version:{1,2,3}){
        auto legacy=owned(new MemoryStream);
        Values values=defaults;
        values[ratio]=.5;values[attack]=.8;values[release]=version==3?.25:1;
        values[retiredLift]=1;values[retiredBalance]=.8;
        legacy->write(&version,sizeof(version),nullptr);
        legacy->write(values.data(),sizeof(double)*(version==1?21:22),nullptr);
        legacy->seek(0,IBStream::kIBSeekSet,nullptr);
        require(ctl->setComponentState(legacy)==kResultOk &&
                plain(ratio,ctl->getParamNormalized(ratio))==4 &&
                plain(attack,ctl->getParamNormalized(attack))==10 &&
                plain(release,ctl->getParamNormalized(release))==(version==3?300:100) &&
                ctl->getParamNormalized(bias)==0 && ctl->getParamNormalized(sumGain)==.5 &&
                ctl->getParamNormalized(ampGain)==.5,"migrate old dynamics and start with neutral emphasis");
    }
    for(double gainDB:{-12.,-9.5,0.,7.25,12.}){
        auto legacy=owned(new MemoryStream);
        int version=4;
        Values values=defaults;
        values[sumGain]=(gainDB+12)/24;
        values[ampGain]=1-values[sumGain];
        legacy->write(&version,sizeof(version),nullptr);
        legacy->write(values.data(),sizeof(double)*29,nullptr);
        legacy->seek(0,IBStream::kIBSeekSet,nullptr);
        require(component->setState(legacy)==kResultOk,"load 0.4.0 shelf gains");
        auto migrated=owned(new MemoryStream);
        require(component->getState(migrated)==kResultOk,"save migrated shelf gains");
        migrated->seek(0,IBStream::kIBSeekSet,nullptr);
        require(ctl->setComponentState(migrated)==kResultOk &&
                std::abs(plain(sumGain,ctl->getParamNormalized(sumGain))-gainDB)<1.e-8 &&
                std::abs(plain(ampGain,ctl->getParamNormalized(ampGain))+gainDB)<1.e-8,
                "preserve dB values across 0.4.0 migration and 0.4.1 recall");
    }
    snapshot->seek(0,IBStream::kIBSeekSet,nullptr);
    require(component->setState(snapshot)==kResultOk,"restore processor after migration");
    snapshot->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(snapshot)==kResultOk,"restore after migration");
    for(int id:{ratio,attack,release,sumGain,ampGain}){
        ParameterInfo pi{};
        require(ctl->getParameterInfo(id,pi)==kResultOk && pi.stepCount==0 &&
                pi.defaultNormalizedValue==defaults[id],"continuous host control");
        require(std::abs(ctl->plainParamToNormalized(id,plain(id,.634))-.634)<1.e-8,
                "host follows marked range");
    }
    auto view=ctl->createView(ViewType::kEditor);
    HWND parent=CreateWindowExW(0,L"STATIC",L"Host",WS_POPUP,0,0,992,500,nullptr,nullptr,nullptr,nullptr);
    require(parent && view && view->attached(parent,kPlatformTypeHWND)==kResultOk,"attach");
    auto child=GetWindow(parent,GW_CHILD);
    require(child,"child");
    auto render=[&](const wchar_t* path=nullptr,int lamps=-1,int clipBand=-1){
        RECT rc{};
        GetClientRect(child,&rc);
        Gdiplus::Bitmap image(rc.right,rc.bottom,PixelFormat32bppRGB);
        {
            Gdiplus::Graphics g(&image);
            auto dc=g.GetHDC();
            SendMessageW(child,WM_PRINTCLIENT,WPARAM(dc),PRF_CLIENT);
            g.ReleaseHDC(dc);
        }
        if(lamps>=0){
            for(int x:{135,681}){
                Gdiplus::Color pixel;
                require(image.GetPixel(x,121,&pixel)==Gdiplus::Ok,"sample LED centre");
                bool green=pixel.GetGreen()>180 && pixel.GetRed()<125;
                require(green==bool(lamps & (x==135?1:2)),"stage LED shows real audio or bypass");
            }
        }
        if(clipBand>=0){
            Gdiplus::Color pixel;
            require(image.GetPixel(829,121,&pixel)==Gdiplus::Ok,"clipper LED pixel");
            const int band=pixel.GetRed()<130?(pixel.GetGreen()>180?1:0):
                pixel.GetGreen()>195?2:pixel.GetGreen()>120?3:4;
            require(band==clipBand,"clipper LED follows reduction");
        }
        if (path) {
            CLSID png{0x557cf406,0x1a04,0x11d3,{0x9a,0x73,0,0,0xf8,0x1e,0xf3,0x2e}};
            require(image.Save(path,&png)==Gdiplus::Ok,"save preview");
        }
    };
    render(argc>2?argv[2]:nullptr,0);
    auto click=[&](int x,int y,UINT flags=0){
        SendMessageW(child,WM_LBUTTONDOWN,MK_LBUTTON|flags,MAKELPARAM(x,y));
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(x,y));
    };
    ParameterInfo modeInfo{};
    require(ctl->getParameterInfo(sumMode,modeInfo)==kResultOk && modeInfo.id==29 &&
            modeInfo.stepCount==1 && modeInfo.defaultNormalizedValue==0 &&
            (modeInfo.flags & ParameterInfo::kCanAutomate),"appended Cubic / Clip list");
    click(112,146);
    require(ctl->getParamNormalized(sumMode)==1 && ctl->getParamNormalized(sumOn)==1,
            "choose Clip without toggling Summing");
    render(argc>7?argv[7]:nullptr);
    click(55,146);
    require(ctl->getParamNormalized(sumMode)==0,"choose Cubic");
    click(112,146);click(112,146,MK_CONTROL);
    require(ctl->getParamNormalized(sumMode)==0,"reset Summing Mode");
    click(730,108);
    require(ctl->getParamNormalized(clipOn)==1,"enable clipper");
    click(730,108,MK_CONTROL);
    require(ctl->getParamNormalized(clipOn)==0,"reset clipper");
    for(int id:{sumEmph,ampEmph}){
        int x=id==sumEmph?85:631;
        click(x,364);
        require(ctl->getParamNormalized(id)==0,"bypass emphasis");
        click(x,364);
        require(ctl->getParamNormalized(id)==1,"enable emphasis");
    }
    for(int id:{sumHz,sumGain,ampHz,ampGain,bias}){
        const bool hz=id==sumHz || id==ampHz;
        const int center=id==sumHz || id==sumGain?85:631;
        const int x=id==bias?631:center+(hz?-32:32);
        const int y=id==bias?296:414;
        SendMessageW(child,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(x,y));
        SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(x,y-12));
        SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(x,y-12));
        require(ctl->getParamNormalized(id)>defaults[id],"drag individual emphasis and bias knobs");
        SendMessageW(child,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(x,y));
        const int expected=hz?4200:id==sumGain?24:id==ampGain?-24:5;
        for(auto k:std::to_wstring(expected)+L"\r")SendMessageW(child,WM_CHAR,k,0);
        require(std::abs(plain(id,ctl->getParamNormalized(id))-expected)<1.e-6,"type emphasis and bias");
        click(x,y,MK_CONTROL);
        require(ctl->getParamNormalized(id)==defaults[id],"reset emphasis and bias");
    }
    auto typeValue=[&](int id,int x,const wchar_t* text,double expected){
        SendMessageW(child,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(x,232));
        for(auto k:std::wstring(text))SendMessageW(child,WM_CHAR,k,0);
        require(std::abs(ctl->normalizedParamToPlain(id,ctl->getParamNormalized(id))-expected)<1.e-6,
                "type continuous compressor value");
        click(x,232,MK_CONTROL);
    };
    typeValue(ratio,311,L"2.75\r",2.75);
    typeValue(attack,404,L"7.6\r",7.6);
    typeValue(release,497,L"185\r",185);
    click(541,42);
    require(ctl->getParamNormalized(oversampling)==0,"OS off");
    click(605,42);
    require(ctl->getParamNormalized(oversampling)==1,"OS 4x");
    click(666,44);
    require(handler.restarts==1 && handler.delay==0,"host sees zero delay on first notification");
    render(argc>6?argv[6]:nullptr);
    click(541,42);
    require(ctl->getParamNormalized(oversampling)==1 && ctl->getParameterCount()==parameterCount,
            "OS control disabled without an extra automation parameter");
    auto tracked=owned(new MemoryStream);
    require(component->getState(tracked)==kResultOk,"save zero latency mode");
    auto restore=[&](MemoryStream* state){
        state->seek(0,IBStream::kIBSeekSet,nullptr);
        require(component->setState(state)==kResultOk,"restore processor mode");
        state->seek(0,IBStream::kIBSeekSet,nullptr);
        require(ctl->setComponentState(state)==kResultOk,"restore controller mode");
        SendMessageW(child,WM_TIMER,1,0);render();
    };
    click(666,44);
    require(handler.restarts==2 && handler.delay==60 && ctl->getParamNormalized(oversampling)==1,
            "return to saved compensated oversampling");
    restore(tracked);restore(tracked);
    require(handler.restarts==3 && handler.delay==0 && ctl->getParamNormalized(oversampling)==1,
            "recall zero latency and notify only on change");
    // IBStream::write takes a mutable buffer, even when serializing defaults.
    auto stateValues=defaults;
    for(int mode:{-1,2}){
        auto invalid=owned(new MemoryStream);
        int version=6;
        invalid->write(&version,sizeof(version),nullptr);
        invalid->write(stateValues.data(),sizeof(double)*29,nullptr);
        if(mode!=-1)invalid->write(&mode,sizeof(mode),nullptr);
        invalid->seek(0,IBStream::kIBSeekSet,nullptr);
        require(component->setState(invalid)!=kResultOk && audio->getLatencySamples()==0,"invalid mode leaves latency unchanged");
        invalid->seek(0,IBStream::kIBSeekSet,nullptr);
        require(ctl->setComponentState(invalid)!=kResultOk && handler.restarts==3,"invalid mode leaves controller unchanged");
    }
    auto legacy6=owned(new MemoryStream);
    int v6=6,tracking=1;
    legacy6->write(&v6,sizeof(v6),nullptr);
    legacy6->write(stateValues.data(),sizeof(double)*29,nullptr);
    legacy6->write(&tracking,sizeof(tracking),nullptr);
    click(112,146);
    restore(legacy6);
    require(ctl->getParamNormalized(sumMode)==0 && audio->getLatencySamples()==0,
            "0.5.0 recalls Cubic and preserves Zero Latency");
    auto legacy5=owned(new MemoryStream);
    int version=5;
    legacy5->write(&version,sizeof(version),nullptr);
    legacy5->write(stateValues.data(),sizeof(double)*29,nullptr);
    restore(legacy5);
    require(handler.restarts==4 && handler.delay==60,"0.4.1 state restores normal latency");
    SendMessageW(child,WM_LBUTTONDOWN,MK_LBUTTON,MAKELPARAM(218,232));
    SendMessageW(child,WM_MOUSEMOVE,MK_LBUTTON,MAKELPARAM(218,272));
    SendMessageW(child,WM_LBUTTONUP,0,MAKELPARAM(218,272));
    require(ctl->getParamNormalized(threshold)<.6,"drag threshold");
    SendMessageW(child,WM_LBUTTONDBLCLK,MK_LBUTTON,MAKELPARAM(218,232));
    for(auto k:std::wstring(L"-18\r"))SendMessageW(child,WM_CHAR,k,0);
    require(ctl->getParamNormalized(threshold)==.625,"type threshold");
    click(218,232,MK_CONTROL);
    require(ctl->getParamNormalized(threshold)==.75,"reset threshold");
    // Exercise both processing precisions and host modes on the real binary.
    // Check the bypass path as well as the neutral chain, including a return
    // to normal mode. The stored oversampling choice remains 4x throughout.
    auto alignment=[&](auto sample,int channels,int processMode,double rate){
        using Sample=decltype(sample);
        constexpr int precision=sizeof(Sample)==4?kSample32:kSample64;
        SpeakerArrangement layout=channels==1?SpeakerArr::kMono:SpeakerArr::kStereo;
        require(audio->setBusArrangements(&layout,1,&layout,1)==kResultOk,"set layout");
        ProcessSetup config{processMode,precision,128,rate};
        require(audio->setupProcessing(config)==kResultOk,"alignment setup");
        Sample l[128]{},r[128]{},ol[128]{},orr[128]{};
        Sample* input[]={l,r};Sample* output[]={ol,orr};
        AudioBusBuffers in{},out{};
        in.numChannels=out.numChannels=channels;
        if constexpr(sizeof(Sample)==4){in.channelBuffers32=input;out.channelBuffers32=output;}
        else {in.channelBuffers64=input;out.channelBuffers64=output;}
        ProcessData data{};
        data.processMode=processMode;data.symbolicSampleSize=precision;
        data.numSamples=128;data.numInputs=data.numOutputs=1;data.inputs=&in;data.outputs=&out;
        l[0]=.5;r[0]=-.25;
        for(int dry:{0,1})for(int zero:{0,1,0}){
            auto values=defaults;
            if(dry)values[bypass]=1;
            else values[sumOn]=values[ampOn]=values[clipOn]=values[compOn]=0;
            auto preset=owned(new MemoryStream);
            int ver=7;
            preset->write(&ver,sizeof(ver),nullptr);
            preset->write(values.data(),sizeof(double)*parameterCount,nullptr);
            preset->write(&zero,sizeof(zero),nullptr);
            preset->seek(0,IBStream::kIBSeekSet,nullptr);
            require(component->setState(preset)==kResultOk,"restore test impulse state");
            require(component->setActive(true)==kResultOk && audio->setProcessing(true)==kResultOk,"start impulse");
            const int delay=zero?0:60;
            out.silenceFlags=0;
            require(audio->getLatencySamples()==delay && audio->process(data)==kResultOk,"process actual delay");
            for(int ch=0;ch<channels;ch++)for(int i=0;i<128;i++)
                require(output[ch][i]==(i==delay?input[ch][0]:0),"measured and reported latency match");
            audio->setProcessing(false);component->setActive(false);
        }
    };
    for(double rate:{44100.,48000.,96000.})for(int channels:{1,2})for(int mode:{kOffline,kRealtime}){
        alignment(0.f,channels,mode,rate);
        alignment(0.,channels,mode,rate);
    }
    restore(snapshot);
    ProcessSetup setup{kRealtime,kSample32,512,48000.};
    require(audio->setupProcessing(setup)==kResultOk && component->setActive(true)==kResultOk,"setup");
    audio->setProcessing(true);
    float left[512]{},right[512]{},out1[512]{},out2[512]{};
    float* src[]={left,right};float* dst[]={out1,out2};
    AudioBusBuffers in{},out{};
    in.numChannels=out.numChannels=2;in.channelBuffers32=src;out.channelBuffers32=dst;
    ProcessData data{};
    data.numSamples=512;data.numInputs=data.numOutputs=1;data.inputs=&in;data.outputs=&out;
    for(int k=0;k<80;k++){
        for(int j=0;j<512;j++){
            int n=k*512+j;
            left[j]=.62f*std::sin(n*.071f);right[j]=.49f*std::sin(n*.089f);
        }
        require(audio->process(data)==kResultOk,"process");
        if(k%8==0)SendMessageW(child,WM_TIMER,1,0);
    }
    auto* controller=static_cast<IEditController*>(ctl);
    require(controller!=nullptr && std::isfinite(out2[500]) && std::abs(out2[500])<.5f,"compression");
    SendMessageW(child,WM_TIMER,1,0);
    render(argc>3?argv[3]:nullptr,3);
    click(37,121);render(nullptr,2);click(37,121);
    click(583,121);render(nullptr,1);click(583,121);
    click(918,36);render(nullptr,0);click(918,36);
    ParameterChanges changes(parameterCount);
    auto automate=[&](ParamID id,double n){
        int32 index=0;
        auto* queue=changes.addParameterData(id,index);
        require(queue && queue->addPoint(0,n,index)==kResultOk,"queue edit");
        ctl->setParamNormalized(id,n);
    };
    automate(sumMode,1);automate(sumDrive,specs[sumDrive].norm(3));
    automate(clipOn,1);automate(ceiling,specs[ceiling].norm(-10));
    automate(bias,.30);automate(sumGain,specs[sumGain].norm(3));automate(ampGain,specs[ampGain].norm(-2));
    automate(ampHz,specs[ampHz].norm(1800));automate(ratio,specs[ratio].norm(2.75));automate(attack,specs[attack].norm(7.6));
    automate(release,specs[release].norm(185));
    data.inputParameterChanges=&changes;
    for(int i=0;i<32;i++){
        require(audio->process(data)==kResultOk,"continuous compressor automation");
        data.inputParameterChanges=nullptr;
    }
    SendMessageW(child,WM_TIMER,1,0);
    if(argc>5)render(argv[5]);
    auto clipped=owned(new MemoryStream);
    require(component->getState(clipped)==kResultOk,"save automated Summing Mode");
    click(55,146);
    clipped->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(clipped)==kResultOk && ctl->getParamNormalized(sumMode)==1,
            "read automated Clip selection from processor state");
    changes.clearQueue();
    automate(ceiling,.5);automate(widthPct,0);
    automate(sumOn,0);automate(ampOn,0);automate(compOn,0);automate(oversampling,0);
    data.inputParameterChanges=&changes;
    // Drain the previous audio and the parameter ramps before testing each
    // colour. Poll with the lamp disabled to clear its held maximum.
    for(int i=0;i<512;i++)left[i]=right[i]=0;
    for(int i=0;i<3;i++){
        require(audio->process(data)==kResultOk,"drain previous signal");
        data.inputParameterChanges=nullptr;
    }
    click(730,108);SendMessageW(child,WM_TIMER,1,0);click(730,108);
    int band=0;
    for(double db:{-14.,-11.5,-10.,-8.,-5.}){
        for(int i=0;i<512;i++){left[i]=0;right[i]=float(std::pow(10.,db/20));}
        for(int i=0;i<4;i++){
            require(audio->process(data)==kResultOk,"clipper meter audio");
            data.inputParameterChanges=nullptr;
        }
        SendMessageW(child,WM_TIMER,1,0);
        render(nullptr,-1,band++);
    }
    click(730,108);render(nullptr,-1,0);
    snapshot->seek(0,IBStream::kIBSeekSet,nullptr);
    require(ctl->setComponentState(snapshot)==kResultOk,"restore editor settings");
    SendMessageW(child,WM_TIMER,1,0);
    audio->setProcessing(false);component->setActive(false);
    ViewRect r(0,0,1240,5);
    require(view->checkSizeConstraint(&r)==kResultTrue && r.getHeight()==625,"aspect");
    require(view->onSize(&r)==kResultOk,"resize");
    render(argc>4?argv[4]:nullptr);
    ctl->setComponentHandler(nullptr);
    require(view->removed()==kResultOk,"detach");
    view->release();
    DestroyWindow(parent);
    pc->disconnect(cc);
    cc->disconnect(pc);
    cc->release(); pc->release(); audio->release();
    component->terminate();
    component->release();
    ctl->terminate();
    ctl->release();
    f->release();
    quit();
    FreeLibrary(lib);
    std::puts("Editor smoke test passed.");
}
