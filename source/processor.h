#pragma once

#include "engine.h"
#include "parameters.h"
#include "state.h"

#include "public.sdk/source/vst/vstaudioeffect.h"

#include <array>
#include <atomic>
#include <vector>

namespace Steinberg {
namespace Vst {

class CatBlasterProcessor : public AudioEffect {
public:
    static FUnknown* createInstance(void* /*context*/) {
        return (IAudioProcessor*)new CatBlasterProcessor();
    }

    CatBlasterProcessor();

    tresult PLUGIN_API initialize(FUnknown* context) SMTG_OVERRIDE;
    tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    tresult PLUGIN_API getControllerClassId(TUID classId) SMTG_OVERRIDE;
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                          SpeakerArrangement* outputs, int32 numOuts) SMTG_OVERRIDE;
    tresult PLUGIN_API canProcessSampleSize(int32 symbolicSampleSize) SMTG_OVERRIDE;
    tresult PLUGIN_API setupProcessing(ProcessSetup& setup) SMTG_OVERRIDE;
    tresult PLUGIN_API setProcessing(TBool state) SMTG_OVERRIDE;
    tresult PLUGIN_API process(ProcessData& data) SMTG_OVERRIDE;
    tresult PLUGIN_API notify(IMessage* message) SMTG_OVERRIDE;

    tresult PLUGIN_API setState(IBStream* state) SMTG_OVERRIDE;
    tresult PLUGIN_API getState(IBStream* state) SMTG_OVERRIDE;

    OBJ_METHODS(CatBlasterProcessor, AudioEffect)
    DEFINE_INTERFACES
    END_DEFINE_INTERFACES(AudioEffect)
    REFCOUNT_METHODS(AudioEffect)

private:
    struct TimelineEvent {
        int32 offset = 0;
        enum Kind { kParam, kNoteOn } kind = kParam;
        catblaster::ParamID paramId = 0;
        double norm = 0.0;
        int16 pitch = 0;
        float velocity = 0.f;
    };

    void applyParameter(catblaster::ParamID id, double norm);
    void renderSegment(float* left, float* right, int32 numSamples);

    struct PreviewEvent {
        int pad = 0;
        float velocity = 0.f;
    };
    static constexpr uint32_t kPreviewQueueSize = 64;
    void pushPreview(int pad, float velocity);
    bool popPreview(PreviewEvent& event);

    catblaster::DrumEngine engine_;
    catblaster::NormalizedParams params_;
    std::vector<TimelineEvent> timeline_;
    std::vector<float> tempL_;
    std::vector<float> tempR_;

    std::array<PreviewEvent, kPreviewQueueSize> previewQueue_{};
    std::atomic<uint32_t> previewWrite_{0};
    std::atomic<uint32_t> previewRead_{0};
    std::atomic<uint32_t> catBlastRequests_{0};
    std::atomic<uint32_t> meowRequests_{0};
    uint16_t lastActivityMask_ = 0;
    std::array<uint16_t, catblaster::kNumTriggerParams> lastTriggerPack_{};
    uint16_t lastCatBlast_ = 0;
    uint16_t lastMeow_ = 0;
    double sampleRate_ = 48000.0;
    double outputRms_ = 0.0;
    int32 lastOutputRms_ = -1;
};

} // namespace Vst
} // namespace Steinberg
