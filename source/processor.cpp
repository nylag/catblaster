#include "processor.h"
#include "pluginids.h"

#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace Steinberg {
namespace Vst {

using namespace catblaster;

namespace {
// Smoothed final-output RMS meter (drives the Hot Sauce bottle artwork).
// The soft response curve keeps typical hits in the middle bottle stages and
// reserves the top stage for genuinely hot, sustained output (instead of
// saturating the meter on every moderate hit). A short release lets the
// artwork fall back between hits.
constexpr double kOutputRmsReference = 0.20;
constexpr double kOutputRmsAttackSeconds = 0.012;
constexpr double kOutputRmsReleaseSeconds = 0.12;
} // namespace

CatBlasterProcessor::CatBlasterProcessor()
: params_(defaultNormalizedParams()) {
    timeline_.reserve(128);
}

tresult PLUGIN_API CatBlasterProcessor::initialize(FUnknown* context) {
    tresult result = AudioEffect::initialize(context);
    if (result != kResultTrue) return result;

    addAudioOutput(STR16("Audio Output"), SpeakerArr::kStereo);
    addEventInput(STR16("Event Input"), 1);
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterProcessor::terminate() {
    engine_.allNotesOff();
    return AudioEffect::terminate();
}

tresult PLUGIN_API CatBlasterProcessor::getControllerClassId(TUID classId) {
    CatBlasterControllerUID.toTUID(classId);
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterProcessor::setBusArrangements(SpeakerArrangement* inputs, int32 numIns,
                                                          SpeakerArrangement* outputs, int32 numOuts) {
    if (numIns == 0 && numOuts == 1 && outputs[0] == SpeakerArr::kStereo) {
        return AudioEffect::setBusArrangements(inputs, numIns, outputs, numOuts);
    }
    return kResultFalse;
}

tresult PLUGIN_API CatBlasterProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return (symbolicSampleSize == kSample32 || symbolicSampleSize == kSample64) ? kResultTrue
                                                                                : kResultFalse;
}

tresult PLUGIN_API CatBlasterProcessor::setupProcessing(ProcessSetup& setup) {
    tresult result = AudioEffect::setupProcessing(setup);
    if (result != kResultTrue) return result;

    sampleRate_ = setup.sampleRate > 0.0 ? setup.sampleRate : 48000.0;
    outputRms_ = 0.0;
    lastOutputRms_ = -1;
    engine_.initialize(static_cast<float>(setup.sampleRate));
    for (ParamID id = 0; id < kNumParams; ++id) {
        engine_.setParameter(id, params_[id]);
    }
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterProcessor::setProcessing(TBool state) {
    if (!state) engine_.allNotesOff();
    return AudioEffect::setProcessing(state);
}

void CatBlasterProcessor::applyParameter(ParamID id, double norm) {
    if (id >= kNumParams) return;
    params_[id] = std::clamp(norm, 0.0, 1.0);
    engine_.setParameter(id, params_[id]);
}

void CatBlasterProcessor::pushPreview(int pad, float velocity) {
    const uint32_t w = previewWrite_.load(std::memory_order_relaxed);
    const uint32_t r = previewRead_.load(std::memory_order_acquire);
    if (w - r >= kPreviewQueueSize) return; // full: drop the oldest is not worth it
    previewQueue_[w % kPreviewQueueSize] = {pad, velocity};
    previewWrite_.store(w + 1, std::memory_order_release);
}

bool CatBlasterProcessor::popPreview(PreviewEvent& event) {
    const uint32_t r = previewRead_.load(std::memory_order_relaxed);
    const uint32_t w = previewWrite_.load(std::memory_order_acquire);
    if (r == w) return false;
    event = previewQueue_[r % kPreviewQueueSize];
    previewRead_.store(r + 1, std::memory_order_release);
    return true;
}

tresult PLUGIN_API CatBlasterProcessor::notify(IMessage* message) {
    if (message != nullptr && message->getMessageID() != nullptr &&
        std::strcmp(message->getMessageID(), "CatBlasterCatBlast") == 0) {
        catBlastRequests_.fetch_add(1, std::memory_order_release);
        return kResultTrue;
    }
    if (message != nullptr && message->getMessageID() != nullptr &&
        std::strcmp(message->getMessageID(), "CatBlasterMeow") == 0) {
        meowRequests_.fetch_add(1, std::memory_order_release);
        return kResultTrue;
    }
    if (message != nullptr && message->getMessageID() != nullptr &&
        std::strcmp(message->getMessageID(), "CatBlasterPadPreview") == 0) {
        if (IAttributeList* attributes = message->getAttributes()) {
            int64 pad = -1;
            double velocity = 0.85;
            if (attributes->getInt("pad", pad) == kResultTrue &&
                pad >= 0 && pad < kNumPads) {
                if (attributes->getFloat("velocity", velocity) != kResultTrue)
                    velocity = 0.85;
                pushPreview(static_cast<int>(pad), static_cast<float>(velocity));
            }
        }
        return kResultTrue;
    }
    return AudioEffect::notify(message);
}

tresult PLUGIN_API CatBlasterProcessor::setState(IBStream* state) {
    NormalizedParams loaded;
    tresult result = readParamState(state, loaded);
    if (result != kResultTrue) return result;

    params_ = loaded;
    for (ParamID id = 0; id < kNumParams; ++id) {
        engine_.setParameter(id, params_[id]);
    }
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterProcessor::getState(IBStream* state) {
    return writeParamState(state, params_);
}

void CatBlasterProcessor::renderSegment(float* left, float* right, int32 numSamples) {
    if (numSamples <= 0) return;
    engine_.render(left, right, numSamples);
}

tresult PLUGIN_API CatBlasterProcessor::process(ProcessData& data) {
    const int32 numSamples = data.numSamples;
    timeline_.clear();

    // Cat Blast button presses arrive from the editor as messages.
    uint32_t blastRequests = catBlastRequests_.exchange(0, std::memory_order_acq_rel);
    while (blastRequests-- > 0) engine_.triggerCatBlast();
    uint32_t meowRequests = meowRequests_.exchange(0, std::memory_order_acq_rel);
    while (meowRequests-- > 0) engine_.triggerMeow();

    // Pad clicks arrive as controller messages: turn them into note-ons.
    PreviewEvent preview;
    while (popPreview(preview)) {
        TimelineEvent te;
        te.offset = 0;
        te.kind = TimelineEvent::kNoteOn;
        te.pitch = static_cast<int16>(kPadBaseNote + preview.pad);
        te.velocity = preview.velocity;
        timeline_.push_back(te);
    }

    if (data.inputParameterChanges) {
        const int32 numQueues = data.inputParameterChanges->getParameterCount();
        for (int32 q = 0; q < numQueues; ++q) {
            IParamValueQueue* queue = data.inputParameterChanges->getParameterData(q);
            if (!queue) continue;
            const int32 numPoints = queue->getPointCount();
            for (int32 p = 0; p < numPoints; ++p) {
                int32 sampleOffset = 0;
                ParamValue value = 0.0;
                if (queue->getPoint(p, sampleOffset, value) == kResultTrue) {
                    TimelineEvent ev;
                    ev.offset = sampleOffset;
                    ev.kind = TimelineEvent::kParam;
                    ev.paramId = static_cast<ParamID>(queue->getParameterId());
                    ev.norm = value;
                    timeline_.push_back(ev);
                }
            }
        }
    }

    if (data.inputEvents) {
        const int32 numEvents = data.inputEvents->getEventCount();
        for (int32 e = 0; e < numEvents; ++e) {
            Event event{};
            if (data.inputEvents->getEvent(e, event) != kResultTrue) continue;
            if (event.type == Event::kNoteOnEvent) {
                TimelineEvent te;
                te.offset = event.sampleOffset;
                te.kind = TimelineEvent::kNoteOn;
                te.pitch = event.noteOn.pitch;
                te.velocity = event.noteOn.velocity;
                timeline_.push_back(te);
            }
        }
    }

    std::stable_sort(timeline_.begin(), timeline_.end(),
                     [](const TimelineEvent& a, const TimelineEvent& b) { return a.offset < b.offset; });

    // Cat Blast and Meow can make sound even with no voices or events yet (they
    // schedule their own pad hits), so never flag a block as silent while active.
    const bool activeAtStart = engine_.activeVoiceCount() > 0 || engine_.catBlastActive() ||
                               engine_.meowActive();

    float* outL = nullptr;
    float* outR = nullptr;
    if (data.numOutputs > 0 && data.outputs[0].numChannels >= 2) {
        if (data.symbolicSampleSize == kSample32) {
            outL = data.outputs[0].channelBuffers32[0];
            outR = data.outputs[0].channelBuffers32[1];
        } else {
            if (static_cast<int32>(tempL_.size()) < numSamples) {
                tempL_.resize(static_cast<size_t>(numSamples));
                tempR_.resize(static_cast<size_t>(numSamples));
            }
            outL = tempL_.data();
            outR = tempR_.data();
        }
    }

    int32 cursor = 0;
    for (const auto& ev : timeline_) {
        const int32 target = std::clamp(ev.offset, 0, numSamples);
        if (target > cursor && outL) {
            renderSegment(outL + cursor, outR + cursor, target - cursor);
        }
        cursor = target;
        switch (ev.kind) {
            case TimelineEvent::kParam:
                applyParameter(ev.paramId, ev.norm);
                break;
            case TimelineEvent::kNoteOn:
                engine_.noteOn(ev.pitch, ev.velocity);
                break;
        }
    }
    if (cursor < numSamples && outL) {
        renderSegment(outL + cursor, outR + cursor, numSamples - cursor);
    }

    if (data.symbolicSampleSize == kSample64 && outL && data.numOutputs > 0 &&
        data.outputs[0].numChannels >= 2) {
        double* dstL = data.outputs[0].channelBuffers64[0];
        double* dstR = data.outputs[0].channelBuffers64[1];
        for (int32 s = 0; s < numSamples; ++s) {
            dstL[s] = static_cast<double>(outL[s]);
            dstR[s] = static_cast<double>(outR[s]);
        }
    }

    // Final-output RMS meter (post master + Hot Sauce), smoothed so brief
    // blocks never flash-miss a hit and the artwork doesn't flicker.
    if (outL != nullptr && numSamples > 0) {
        const float* rightSamples = outR != nullptr ? outR : outL;
        double sumSquares = 0.0;
        for (int32 s = 0; s < numSamples; ++s) {
            const double l = static_cast<double>(outL[s]);
            const double r = static_cast<double>(rightSamples[s]);
            sumSquares += l * l + r * r;
        }
        const double blockRms = std::sqrt(sumSquares / (2.0 * numSamples));
        // Soft squeeze: 1 - exp(-rms / 0.20) spreads loud output across the
        // upper stages so the bottle is no longer pegged at the top stage.
        const double ratio = std::clamp(blockRms / kOutputRmsReference, 0.0, 4.0);
        const double target = 1.0 - std::exp(-ratio);
        const double seconds = static_cast<double>(numSamples) / sampleRate_;
        if (seconds > 0.0) {
            const double tau =
                target > outputRms_ ? kOutputRmsAttackSeconds : kOutputRmsReleaseSeconds;
            const double alpha = 1.0 - std::exp(-seconds / tau);
            outputRms_ += (target - outputRms_) * alpha;
        }
    }

    if (data.numOutputs > 0) {
        const bool silent = !activeAtStart && engine_.activeVoiceCount() == 0 &&
                            !engine_.catBlastActive() && !engine_.meowActive() &&
                            timeline_.empty();
        data.outputs[0].silenceFlags = silent ? ~static_cast<uint64>(0) : 0;
        if (silent && data.outputs[0].numChannels > 0) {
            if (data.symbolicSampleSize == kSample32 && data.outputs[0].channelBuffers32) {
                for (int32 ch = 0; ch < data.outputs[0].numChannels; ++ch) {
                    if (float* buffer = data.outputs[0].channelBuffers32[ch]) {
                        std::fill(buffer, buffer + numSamples, 0.0f);
                    }
                }
            } else if (data.symbolicSampleSize == kSample64 && data.outputs[0].channelBuffers64) {
                for (int32 ch = 0; ch < data.outputs[0].numChannels; ++ch) {
                    if (double* buffer = data.outputs[0].channelBuffers64[ch]) {
                        std::fill(buffer, buffer + numSamples, 0.0);
                    }
                }
            }
        }
    }

    // Forward pad illumination, per-pad trigger counters, output RMS and the
    // Cat Blast counter to the editor as read-only parameters. The counters
    // make retriggers observable even while a pad is still lit (the activity
    // mask alone would not change).
    auto publishParam = [&data](ParamID id, double normalized) -> bool {
        if (data.outputParameterChanges == nullptr) return false;
        int32 index = 0;
        IParamValueQueue* queue = data.outputParameterChanges->addParameterData(id, index);
        if (queue == nullptr) return false;
        int32 pointIndex = 0;
        return queue->addPoint(0, normalized, pointIndex) == kResultTrue;
    };

    const uint16_t activityMask = engine_.activityMask();
    if (activityMask != lastActivityMask_) {
        if (publishParam(pPadActivity, static_cast<ParamValue>(activityMask) / 65535.0)) {
            lastActivityMask_ = activityMask;
        }
    }

    for (int g = 0; g < kNumTriggerParams; ++g) {
        uint16_t packed = 0;
        for (int slot = 0; slot < kTriggerPadsPerParam; ++slot) {
            const uint32_t count =
                engine_.triggerCount(g * kTriggerPadsPerParam + slot) & 0x0Fu;
            packed = static_cast<uint16_t>(packed | (count << (slot * 4)));
        }
        if (packed != lastTriggerPack_[static_cast<size_t>(g)]) {
            const ParamID id = static_cast<ParamID>(pPadTrigger0 + g);
            if (publishParam(id, static_cast<ParamValue>(packed) / 65535.0)) {
                lastTriggerPack_[static_cast<size_t>(g)] = packed;
            }
        }
    }

    const int32 rmsQuantized = static_cast<int32>(std::lround(outputRms_ * 1000.0));
    if (rmsQuantized != lastOutputRms_) {
        if (publishParam(pOutputRms, outputRms_)) lastOutputRms_ = rmsQuantized;
    }

    const uint16_t blastCounter = static_cast<uint16_t>(engine_.catBlastTriggerCount() & 0xFFFFu);
    if (blastCounter != lastCatBlast_) {
        if (publishParam(pCatBlast, static_cast<ParamValue>(blastCounter) / 65535.0)) {
            lastCatBlast_ = blastCounter;
        }
    }

    const uint16_t meowCounter = static_cast<uint16_t>(engine_.meowTriggerCount() & 0xFFFFu);
    if (meowCounter != lastMeow_) {
        if (publishParam(pMeow, static_cast<ParamValue>(meowCounter) / 65535.0)) {
            lastMeow_ = meowCounter;
        }
    }

    return kResultTrue;
}

} // namespace Vst
} // namespace Steinberg
