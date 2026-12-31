#include "Plugin.h"
#include "Dsp.h"
#include "base/source/fstreamer.h"
#include "pluginterfaces/base/fstrdefs.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "public.sdk/source/main/pluginfactory.h"

#include <atomic>
#include <cstring>
#include <limits>
#include <xmmintrin.h>

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace dundasbus {

const FUID processorId(0x45DE16C2,0xC23E47F7,0xB6B5DD82,0x1FD685D1);
const FUID controllerId(0xAB29486D,0x56804682,0xA8034E56,0x920B883F);
constexpr int32 stateVersion=7;
// Private per-instance mode, not a published/automatable parameter.
constexpr char trackingOn[]="DundasBus.TrackingOn",trackingOff[]="DundasBus.TrackingOff";
constexpr char request[]="DundasBus.Poll",response[]="DundasBus.Meters";

static bool readState(IBStream* state,Values& v,bool& zero){
    if(!state)return false;
    IBStreamer s(state,kLittleEndian);
    int32 version=0;
    if(!s.readInt32(version)||version<1||version>stateVersion)return false;
    v=defaults;
    // v6 stores its Zero Latency flag directly after the 29 old parameters.
    const int count=version==1?retiredBalance:version<4?bias:version<7?sumMode:parameterCount;
    for(int i=0;i<count;i++){
        if(!s.readDouble(v[i]) || !std::isfinite(v[i]))return false;
        v[i]=snap(i,std::clamp(v[i],0.,1.));
    }
    if(version==4){
        // 0.4.0 stored both shelf gains linearly over +/-12 dB.
        for(int id:{sumGain,ampGain})v[id]=specs[id].norm(24*v[id]-12);
    }
    if(version<4){
        // Versions 1–3 share the same marks. Only v3 interpolates between them.
        const Spec oldRatio{"","",2,10,2,{},{2,4,10}};
        const Spec oldAttack{"","",.1,30,30,{},{.1,.3,1,3,10,30}};
        const Spec oldRelease{"","",100,2001,2001,{},{100,300,600,1200,2001}};
        v[ratio]=specs[ratio].norm(oldRatio.plain(v[ratio]));
        v[attack]=specs[attack].norm(oldAttack.plain(v[attack]));
        v[release]=v[release]==1?defaults[release]:specs[release].norm(oldRelease.plain(v[release]));
        v[retiredLift]=defaults[retiredLift];
        v[retiredBalance]=defaults[retiredBalance];
    }
    int32 mode=0;
    if(version>=6 && (!s.readInt32(mode) || (mode!=0 && mode!=1)))return false;
    zero=mode==1;
    return true;
}
class Processor final : public AudioEffect {
public:
    Processor()
    {
        setControllerClass(controllerId);
        store(defaults);
    }
    static FUnknown* create(void*) { return static_cast<IAudioProcessor*>(new Processor); }

    tresult PLUGIN_API initialize(FUnknown* context) override
    {
        const auto status = AudioEffect::initialize(context);
        if (status != kResultOk)
            return status;
        addAudioInput(STR16("Input"), SpeakerArr::kStereo);
        addAudioOutput(STR16("Output"), SpeakerArr::kStereo);
        return kResultOk;
    }

    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* ins, int32 nIn,
                                         SpeakerArrangement* outs, int32 nOut) override
    {
        if (nIn != 1 || nOut != 1 || ins[0] != outs[0] ||
            (ins[0] != SpeakerArr::kMono && ins[0] != SpeakerArr::kStereo))
            return kResultFalse;
        return AudioEffect::setBusArrangements(ins, nIn, outs, nOut);
    }

    tresult PLUGIN_API canProcessSampleSize(int32 size) override
    {
        return size == kSample32 || size == kSample64 ? kResultTrue : kResultFalse;
    }

    uint32 PLUGIN_API getLatencySamples() override
    {
        return zeroLatency.load()?0:latency;
    }

    uint32 PLUGIN_API getTailSamples() override
    {
        return getLatencySamples()+static_cast<uint32>(processSetup.sampleRate * 6.0);
    }


    tresult PLUGIN_API notify(IMessage* message) override {
        if(message && message->getMessageID()){
            const auto* id=message->getMessageID();
            const bool zero=std::strcmp(id,trackingOn)==0;
            if(zero || std::strcmp(id,trackingOff)==0){
                // Publish the new delay before acknowledging the controller,
                // which then asks the host to update latency compensation.
                zeroLatency.store(zero);
                return sendMessageID(zero?trackingOn:trackingOff);
            }
        }
        if(message && message->getMessageID() && !strcmp(message->getMessageID(),request)){
            meterPoll.store(true,std::memory_order_relaxed);
            auto reply=owned(allocateMessage());
            if(!reply || !reply->getAttributes())return kResultFalse;
            reply->setMessageID(response);
            auto* attr=reply->getAttributes();
            auto in=inputMeter.consume(),out=outputMeter.consume();
            attr->setFloat("il",in.left); attr->setFloat("ir",in.right);
            attr->setFloat("iv",in.vu); attr->setFloat("ol",out.left);
            attr->setFloat("or",out.right); attr->setFloat("ov",out.vu);
            attr->setFloat("clip",peakReduction.exchange(0));
            attr->setFloat("gr",compPeak.exchange(0));
            attr->setFloat("sum",sumPeak.exchange(0));
            attr->setFloat("amp",ampPeak.exchange(0));
            return sendMessage(reply);
        }
        return AudioEffect::notify(message);
    }

    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) override {
        if(!std::isfinite(setup.sampleRate) || setup.sampleRate<=0)return kInvalidArgument;
        auto result=AudioEffect::setupProcessing(setup);
        if(result==kResultOk)engine.reset(setup.sampleRate);
        return result;
    }
    tresult PLUGIN_API setProcessing(TBool active) override {
        peakReduction.store(0);compPeak.store(0);inputMeter.consume();outputMeter.consume();
        sumPeak.store(0);ampPeak.store(0);
        if(active)engine.reset(processSetup.sampleRate>0?processSetup.sampleRate:48000.);
        return kResultOk;
    }
    tresult PLUGIN_API getState(IBStream* state) override
    {
        if (!state)
            return kInvalidArgument;
        IBStreamer stream(state, kLittleEndian);
        const auto values = snapshot();
        return stream.writeInt32(stateVersion) && stream.writeDoubleArray(values.data(), parameterCount)
            && stream.writeInt32(zeroLatency.load()?1:0)
            ? kResultOk : kResultFalse;
    }

    tresult PLUGIN_API setState(IBStream* state) override
    {
        Values values;
        bool zero;
        if (!readState(state,values,zero))
            return kResultFalse;
        store(values);
        zeroLatency.store(zero);
        return kResultOk;
    }

    tresult PLUGIN_API process(ProcessData& data) override
    {
        auto values = snapshot();
        Automation automation(data.inputParameterChanges);
        if (data.numSamples <= 0 || data.numInputs == 0 || data.numOutputs == 0) {
            automation.apply(data.numSamples, values, parameters);
            return kResultOk;
        }
        automation.apply(0, values, parameters);
        if (data.symbolicSampleSize == kSample64)
            render(data, data.inputs[0].channelBuffers64, data.outputs[0].channelBuffers64, automation, values);
        else
            render(data, data.inputs[0].channelBuffers32, data.outputs[0].channelBuffers32, automation, values);
        return kResultOk;
    }

private:
    using AtomicValues = std::array<std::atomic<double>, parameterCount>;

    struct Point {
        IParamValueQueue* queue;
        ParamID id;
        int32 index,offset;
        ParamValue value;

        void next()
        {
            if (index >= queue->getPointCount() || queue->getPoint(index++, offset, value) != kResultOk)
                queue = nullptr;
        }
    };

    struct Automation {
        // Only initialize and visit the queues actually supplied by the host.
        // All storage stays on the stack, even for sample-accurate automation.
        std::array<Point, parameterCount> points;
        unsigned count=0;
        // Most samples have no host automation event, even in an automated block.
        static constexpr auto noOffset=std::numeric_limits<int32>::max();
        int32 nextOffset=noOffset;

        explicit Automation(IParameterChanges* changes)
        {
            if (!changes)
                return;
            const int32 numQueues=changes->getParameterCount();
            for (int32 i=0;i<numQueues && count<points.size();++i) {
                auto* queue = changes->getParameterData(i);
                if (!queue) continue;
                const auto id=queue->getParameterId();
                if (id>=parameterCount) continue;
                auto& point=points[count];
                point={queue,id,0,0,0.};
                point.next();
                if (point.queue) {
                    nextOffset=std::min(nextOffset,point.offset);
                    ++count;
                }
            }
        }

        bool apply(int32 sample, Values& values, AtomicValues& shared)
        {
            if (sample<nextOffset || nextOffset==noOffset)
                return false;
            bool changed = false;
            nextOffset=noOffset;
            for (unsigned i=0;i<count;++i) {
                auto& point=points[i];
                const auto id=point.id;
                while (point.queue && point.offset <= sample) {
                    if (std::isfinite(point.value)) {
                        values[id] = hostValue(id,point.value);
                        shared[id].store(values[id], std::memory_order_relaxed);
                        changed = true;
                    }
                    point.next();
                }
                if (point.queue) nextOffset=std::min(nextOffset,point.offset);
            }
            return changed;
        }
    };

    template<class Sample>
    void render(ProcessData& data, Sample** inputs, Sample** outputs, Automation& automation, Values& values)
    {
        const int channels = std::min({2, data.inputs[0].numChannels, data.outputs[0].numChannels});
        if(channels<1)return;
        const uint64 inputSilence = data.inputs[0].silenceFlags;
        uint64 outputSilence = (uint64{1} << channels) - 1;
        const auto csr=_mm_getcsr();
        _mm_setcsr(csr | 0x8040); // Flush denormals just for this block.
        // The audio thread alone changes DSP mode and clears its histories.
        engine.setLatencyMode(zeroLatency.load());
        engine.peaks={};
        engine.inputMeter.beginBlock();
        engine.outputMeter.beginBlock();
        engine.set(values);
        // Only sample the nonlinear curves while the editor is polling.
        if(meterPoll.exchange(false,std::memory_order_relaxed))watchLeft=int(engine.rate*.5);
        engine.watchPeaks=watchLeft>0;
        watchLeft=std::max(0,watchLeft-data.numSamples);
        for (int i = 0; i < data.numSamples; ++i) {
            if (automation.apply(i,values,parameters)) engine.set(values);
            Pair samples{};
            for (int ch=0;ch<channels;++ch) {
                if (!(inputSilence & (uint64{1} << ch)) && std::isfinite(inputs[ch][i]))
                    samples[ch]=inputs[ch][i];
            }
            auto frame=engine.process(samples,channels);
            for (int ch=0;ch<channels;++ch) {
                outputs[ch][i]=static_cast<Sample>(frame[ch]);
                if (outputs[ch][i]!=Sample{})
                    outputSilence &= ~(uint64{1} << ch);
            }
        }
        _mm_setcsr(csr);
        // Collect maxima across all audio blocks between editor polls.
        publishPeak(peakReduction,engine.peaks.reduction);
        publishPeak(compPeak,engine.peaks.compression);
        if(engine.watchPeaks){
            publishPeak(sumPeak,engine.peaks.summing);
            publishPeak(ampPeak,engine.peaks.amplifier);
        }
        inputMeter.publish(engine.inputMeter.reading);
        outputMeter.publish(engine.outputMeter.reading);
        data.outputs[0].silenceFlags = outputSilence;
    }

    Values snapshot() const
    {
        Values values;
        for (unsigned i = 0; i < parameterCount; ++i)
            values[i] = parameters[i].load(std::memory_order_relaxed);
        return values;
    }

    void store(const Values& values)
    {
        for (unsigned i = 0; i < parameterCount; ++i)
            parameters[i].store(values[i],std::memory_order_relaxed);
    }

    Engine engine;
    std::atomic<bool> zeroLatency{false};
    AtomicValues parameters;
    std::atomic<float> peakReduction {0.0f};
    MeterPort inputMeter,outputMeter;
    std::atomic<float> compPeak{0},sumPeak{0},ampPeak{0};
    std::atomic<bool> meterPoll{false};
    int watchLeft=0;
};

class MarkedRange final : public RangeParameter {
public:
    MarkedRange(const Steinberg::Vst::TChar* title,ParamID id,const Steinberg::Vst::TChar* units,const Spec& s)
      : RangeParameter(title,id,units,s.low,s.high,s.initial),spec(s){
        getInfo().defaultNormalizedValue=defaults[id];
        setNormalized(defaults[id]);
        setPrecision(id==sumHz || id==ampHz?0:id==dundasbus::release || id==sumGain || id==ampGain?1:2);
    }
    ParamValue toPlain(ParamValue n)const override{return spec.plain(n);}
    ParamValue toNormalized(ParamValue p)const override{return spec.norm(p);}
private:
    const Spec& spec;
};

tresult PLUGIN_API Controller::initialize(FUnknown* context)
{
    const auto status=EditController::initialize(context);
    if (status!=kResultOk) return status;
    for (unsigned i=0;i<parameterCount;++i) {
        const auto& spec=specs[i];
        String128 title{}, unit{}, text{};
        UString(title,128).fromAscii(spec.title.c_str());
        UString(unit,128).fromAscii(spec.unit.c_str());
        if (i==retiredLift || i==retiredBalance)
            parameters.addParameter(title,nullptr,0,defaults[i],ParameterInfo::kIsHidden|ParameterInfo::kIsReadOnly,i);
        else if (i==bypass)
            parameters.addParameter(title,nullptr,1,0,ParameterInfo::kCanAutomate|ParameterInfo::kIsBypass,i);
        else if (spec.steps()) {
            auto* list=new StringListParameter(title,i,nullptr,ParameterInfo::kCanAutomate|ParameterInfo::kIsList);
            for (const auto& item:spec.options) {
                UString(text,128).fromAscii(item.c_str());
                list->appendString(text);
            }
            list->getInfo().defaultNormalizedValue=defaults[i];
            list->setNormalized(defaults[i]);
            parameters.addParameter(list);
        } else if(!spec.marks.empty()){
            parameters.addParameter(new MarkedRange(title,i,unit,spec));
        } else {
            auto* param=new RangeParameter(title,i,unit,spec.low,spec.high,spec.initial,0,ParameterInfo::kCanAutomate);
            param->setPrecision(i==scHP?0:1);
            parameters.addParameter(param);
        }
    }
    return kResultOk;
}

void Controller::toggleLatency(){
    sendMessageID(zeroLatency?trackingOff:trackingOn);
}
void Controller::latencyChanged(bool zero,bool userEdit){
    if(zeroLatency==zero)return;
    zeroLatency=zero;
    if(componentHandler)componentHandler->restartComponent(kLatencyChanged);
    if(userEdit)setDirty(true);
}
tresult PLUGIN_API Controller::notify(IMessage* message){
    if(message && message->getMessageID()){
        const auto* id=message->getMessageID();
        const bool zero=std::strcmp(id,trackingOn)==0;
        if(zero || std::strcmp(id,trackingOff)==0){
            latencyChanged(zero,true);
            return kResultOk;
        }
    }
    if(message && message->getMessageID() && !strcmp(message->getMessageID(),response)){
        auto* a=message->getAttributes();
        if(!a)return kResultFalse;
        auto read=[&](const char* name){double v=0;a->getFloat(name,v);return v;};
        inputMeter.publish({read("il"),read("ir"),read("iv")});
        outputMeter.publish({read("ol"),read("or"),read("ov")});
        publishPeak(peakReduction,read("clip"));publishPeak(compPeak,read("gr"));
        publishPeak(sumPeak,read("sum"));publishPeak(ampPeak,read("amp"));
        return kResultOk;
    }
    return EditController::notify(message);
}
MeterReading Controller::pollMeters(){
    sendMessageID(request);
    return {peakReduction.exchange(0),inputMeter.consume(),outputMeter.consume(),compPeak.exchange(0),
            sumPeak.exchange(0),ampPeak.exchange(0)};
}
tresult PLUGIN_API Controller::setComponentState(IBStream* state)
{
    Values values;
    bool zero;
    if (!readState(state,values,zero))
        return kResultFalse;
    for (unsigned i=0;i<parameterCount;++i)
        EditController::setParamNormalized(i,values[i]);
    latencyChanged(zero,false);
    return kResultOk;
}

tresult PLUGIN_API Controller::setParamNormalized(ParamID id,ParamValue value)
{
    if (id>=parameterCount || !std::isfinite(value)) return kInvalidArgument;
    return EditController::setParamNormalized(id,hostValue(id,value));
}

} // namespace dundasbus

BEGIN_FACTORY_DEF("DundasDSP", "", "")
DEF_CLASS2(INLINE_UID_FROM_FUID(dundasbus::processorId), PClassInfo::kManyInstances, kVstAudioEffectClass,
           "DundasBus", Vst::kDistributable, "Fx|Dynamics", "0.6.0", kVstVersionString,
           dundasbus::Processor::create)
DEF_CLASS2(INLINE_UID_FROM_FUID(dundasbus::controllerId), PClassInfo::kManyInstances, kVstComponentControllerClass,
           "DundasBus Controller", 0, "", "0.6.0", kVstVersionString, dundasbus::Controller::create)
END_FACTORY


