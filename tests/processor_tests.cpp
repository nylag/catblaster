// Processor feedback verification: pad illumination mask and per-pad trigger
// counters published from the audio processor to the edit controller.
#include "processor.h"

#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace catblaster;

static int gFailures = 0;

static void check(bool condition, const char* what) {
    std::printf("  %s: %s\n", condition ? "ok" : "FAIL", what);
    if (!condition) ++gFailures;
}

static bool findParam(ParameterChanges& changes, ParamID id, double& value) {
    for (int32 i = 0; i < changes.getParameterCount(); ++i) {
        IParamValueQueue* queue = changes.getParameterData(i);
        if (!queue || queue->getParameterId() != id || queue->getPointCount() <= 0) continue;
        int32 sampleOffset = 0;
        ParamValue v = 0.0;
        if (queue->getPoint(queue->getPointCount() - 1, sampleOffset, v) != kResultTrue) continue;
        value = v;
        return true;
    }
    return false;
}

static uint16_t plainValue(ParamID id, double normalized) {
    return static_cast<uint16_t>(std::lround(normalizedToPlain(id, normalized)));
}

static void runBlock(CatBlasterProcessor& proc, int frames, int notePitch,
                     ParameterChanges& out, uint64* silenceFlagsOut = nullptr,
                     ParameterChanges* inParams = nullptr) {
    EventList events;
    if (notePitch >= 0) {
        Event event{};
        event.type = Event::kNoteOnEvent;
        event.noteOn.pitch = static_cast<int16>(notePitch);
        event.noteOn.velocity = 1.f;
        event.sampleOffset = 0;
        events.addEvent(event);
    }

    float left[512] = {};
    float right[512] = {};
    float* channels[2] = {left, right};
    AudioBusBuffers bus{};
    bus.numChannels = 2;
    bus.channelBuffers32 = channels;

    ProcessData data{};
    data.processMode = kRealtime;
    data.symbolicSampleSize = kSample32;
    data.numSamples = std::min(frames, 512);
    data.numOutputs = 1;
    data.outputs = &bus;
    data.inputEvents = &events;
    data.inputParameterChanges = inParams;
    data.outputParameterChanges = &out;
    proc.process(data);
    if (silenceFlagsOut) *silenceFlagsOut = bus.silenceFlags;
}

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::printf("\n[1] Pad trigger feedback from processor\n");

    auto procStorage = std::make_unique<CatBlasterProcessor>();
    CatBlasterProcessor& proc = *procStorage;
    check(proc.initialize(nullptr) == kResultTrue, "processor initializes");
    ProcessSetup setup{};
    setup.processMode = kRealtime;
    setup.symbolicSampleSize = kSample32;
    setup.maxSamplesPerBlock = 512;
    setup.sampleRate = 48000.0;
    check(proc.setupProcessing(setup) == kResultTrue, "processor setup succeeds");
    proc.setActive(true);

    // Pad 16 (MIDI note 51) lives in trigger parameter group 3, slot 3.
    ParameterChanges out;
    runBlock(proc, 512, 51, out);

    double value = 0.0;
    check(findParam(out, pPadActivity, value) &&
              plainValue(pPadActivity, value) == 0x8000,
          "first hit lights pad 16 (activity mask bit 15)");
    check(findParam(out, pPadTrigger3, value) &&
              plainValue(pPadTrigger3, value) == 0x1000,
          "first hit publishes pad 16 trigger counter nibble = 1");

    // Let the hit age while the pad is still illuminated (~100 ms total).
    out.clearQueue();
    for (int i = 0; i < 9; ++i) runBlock(proc, 512, -1, out);
    out.clearQueue();
    runBlock(proc, 512, -1, out);
    check(!findParam(out, pPadActivity, value),
          "activity mask stays unchanged (bit 15 still lit) 100 ms after the hit");

    // Retrigger the same pad while it is still lit: the mask does not change,
    // but the trigger counter does.
    runBlock(proc, 512, 51, out);
    check(!findParam(out, pPadActivity, value),
          "retrigger while lit leaves the activity mask unchanged");
    check(findParam(out, pPadTrigger3, value) &&
              plainValue(pPadTrigger3, value) == 0x2000,
          "retrigger while lit publishes pad 16 trigger nibble = 2");

    // A different pad reports in its own counter group.
    out.clearQueue();
    runBlock(proc, 512, 36, out);
    check(findParam(out, pPadTrigger0, value) &&
              plainValue(pPadTrigger0, value) == 0x0001,
          "pad 1 trigger publishes in group 0 with nibble = 1");
    check(!findParam(out, pPadTrigger3, value),
          "other trigger groups are not republished for pad 1");

    // All 16 triggers of one pad still increment the 4-bit counter modulo 16.
    out.clearQueue();
    for (int hit = 2; hit <= 17; ++hit) {
        runBlock(proc, 512, 36, out);
        const uint16_t expected = static_cast<uint16_t>(hit & 0x0F);
        if (!findParam(out, pPadTrigger0, value) ||
            plainValue(pPadTrigger0, value) != expected) {
            check(false, "4-bit trigger counter wraps cleanly");
            break;
        }
        if (hit == 17) check(true, "4-bit trigger counter wraps cleanly");
        out.clearQueue();
    }

    // ------------------------------------------------------------------
    std::printf("\n[2] Cat Blast feedback and output RMS meter\n");

    auto blastProcStorage = std::make_unique<CatBlasterProcessor>();
    CatBlasterProcessor& blastProc = *blastProcStorage;
    check(blastProc.initialize(nullptr) == kResultTrue, "Cat Blast processor initializes");
    check(blastProc.setupProcessing(setup) == kResultTrue, "Cat Blast processor setup succeeds");
    blastProc.setActive(true);

    out.clearQueue();
    runBlock(blastProc, 512, -1, out);
    check(findParam(out, pOutputRms, value) && value <= 1e-6,
          "silent block reports zero output RMS");

    // MIDI note 52 triggers Cat Blast and publishes its trigger counter.
    out.clearQueue();
    uint64 blastFlags = ~static_cast<uint64>(0);
    runBlock(blastProc, 512, 52, out, &blastFlags);
    check(blastFlags == 0, "Cat Blast blocks are not flagged silent");
    check(findParam(out, pCatBlast, value) && plainValue(pCatBlast, value) == 1,
          "MIDI note 52 publishes Cat Blast counter = 1");
    check(!findParam(out, pMeow, value), "MIDI note 52 does not publish a Meow counter");
    check(findParam(out, pOutputRms, value) && value > 0.2,
          "Cat Blast drives the output RMS meter up");

    out.clearQueue();
    runBlock(blastProc, 512, 52, out);
    check(findParam(out, pCatBlast, value) && plainValue(pCatBlast, value) == 2,
          "retriggering note 52 increments Cat Blast counter = 2");

    // Editor button path: message -> processor -> same engine trigger.
    HostMessage blastMessage;
    blastMessage.setMessageID("CatBlasterCatBlast");
    check(blastProc.notify(&blastMessage) == kResultTrue, "Cat Blast button message is accepted");
    out.clearQueue();
    runBlock(blastProc, 512, -1, out);
    check(findParam(out, pCatBlast, value) && plainValue(pCatBlast, value) == 3,
          "Cat Blast button message increments the same counter = 3");

    // Let the Cat Blast burst finish and its meter fall back to silence.
    out.clearQueue();
    for (int i = 0; i < 420; ++i) runBlock(blastProc, 512, -1, out); // ~4.5 s incl. pad tails
    check(!findParam(out, pCatBlast, value), "Cat Blast counter stays stable after the burst");
    check(findParam(out, pOutputRms, value) && value < 0.01,
          "output RMS decays back to near zero after Cat Blast");

    // Separate processor for a clean single-hit RMS envelope.
    auto meterProcStorage = std::make_unique<CatBlasterProcessor>();
    CatBlasterProcessor& meterProc = *meterProcStorage;
    check(meterProc.initialize(nullptr) == kResultTrue, "meter processor initializes");
    check(meterProc.setupProcessing(setup) == kResultTrue, "meter processor setup succeeds");
    meterProc.setActive(true);

    ParameterChanges meterOut;
    runBlock(meterProc, 512, -1, meterOut);
    check(findParam(meterOut, pOutputRms, value) && value <= 1e-6,
          "meter starts at zero during silence");

    meterOut.clearQueue();
    runBlock(meterProc, 512, 36, meterOut); // full-velocity factory kick
    const double hitLevel = findParam(meterOut, pOutputRms, value) ? value : -1.0;
    std::printf("    full-velocity factory pad 1 publishes output RMS = %.4f\n", hitLevel);
    check(hitLevel > 0.3, "full-velocity hit drives the Hot Sauce meter well up");

    meterOut.clearQueue();
    for (int i = 0; i < 50; ++i) runBlock(meterProc, 512, -1, meterOut); // ~0.53 s
    const double afterHalfSecond = findParam(meterOut, pOutputRms, value) ? value : -1.0;
    std::printf("    output RMS ~0.53 s after the hit = %.4f\n", afterHalfSecond);
    check(afterHalfSecond >= 0.0 && afterHalfSecond < hitLevel * 0.75,
          "output RMS decays after the hit");

    meterOut.clearQueue();
    for (int i = 0; i < 200; ++i) runBlock(meterProc, 512, -1, meterOut); // ~2.1 s
    check(findParam(meterOut, pOutputRms, value) && value < 0.01,
          "output RMS returns near zero during silence");

    // ------------------------------------------------------------------
    std::printf("\n[3] Meow feedback (MIDI 53 + button message)\n");
    auto meowProcStorage = std::make_unique<CatBlasterProcessor>();
    CatBlasterProcessor& meowProc = *meowProcStorage;
    check(meowProc.initialize(nullptr) == kResultTrue, "Meow processor initializes");
    check(meowProc.setupProcessing(setup) == kResultTrue, "Meow processor setup succeeds");
    meowProc.setActive(true);

    ParameterChanges meowOut;
    runBlock(meowProc, 512, -1, meowOut);
    check(!findParam(meowOut, pMeow, value), "silent blocks publish no Meow counter");

    meowOut.clearQueue();
    uint64 meowFlags = ~static_cast<uint64>(0);
    runBlock(meowProc, 512, 53, meowOut, &meowFlags);
    check(meowFlags == 0, "Meow MIDI trigger blocks are not flagged silent");
    check(findParam(meowOut, pMeow, value) && plainValue(pMeow, value) == 1,
          "MIDI note 53 publishes Meow counter = 1");
    check(!findParam(meowOut, pCatBlast, value), "MIDI note 53 does not trigger Cat Blast");

    // The staggered cats enter over ~0.36 s and drive the output RMS meter.
    double meowMeterPeak = 0.0;
    bool meowBlocksNonSilent = true;
    for (int i = 0; i < 60; ++i) { // ~0.64 s
        meowOut.clearQueue();
        uint64 flags = ~static_cast<uint64>(0);
        runBlock(meowProc, 512, -1, meowOut, &flags);
        if (flags != 0) meowBlocksNonSilent = false;
        if (findParam(meowOut, pOutputRms, value)) {
            meowMeterPeak = std::max(meowMeterPeak, value > 0.0 ? value : 0.0);
        }
    }
    std::printf("    Meow output RMS meter peak = %.4f\n", meowMeterPeak);
    check(meowBlocksNonSilent, "Meow blocks stay non-silent while cats meow");
    check(meowMeterPeak > 0.1, "Meow drives the output RMS meter up");

    meowOut.clearQueue();
    runBlock(meowProc, 512, 53, meowOut);
    check(findParam(meowOut, pMeow, value) && plainValue(pMeow, value) == 2,
          "retriggering note 53 increments Meow counter = 2");

    // Let the longer (~2.2 s) meow sequence finish and the meter decay to silence.
    meowOut.clearQueue();
    for (int i = 0; i < 300; ++i) runBlock(meowProc, 512, -1, meowOut); // ~3.2 s
    check(!findParam(meowOut, pMeow, value), "Meow counter stays stable after the sequence");
    check(findParam(meowOut, pOutputRms, value) && value < 0.01,
          "output RMS decays back to near zero after Meow");

    // Editor button path: message -> processor -> same engine trigger.
    HostMessage meowMessage;
    meowMessage.setMessageID("CatBlasterMeow");
    check(meowProc.notify(&meowMessage) == kResultTrue, "Meow button message is accepted");
    meowOut.clearQueue();
    uint64 meowButtonFlags = ~static_cast<uint64>(0);
    runBlock(meowProc, 512, -1, meowOut, &meowButtonFlags);
    check(meowButtonFlags == 0, "Meow button blocks are not flagged silent");
    check(findParam(meowOut, pMeow, value) && plainValue(pMeow, value) == 3,
          "Meow button message increments the same counter = 3");
    meowProc.terminate();

    // ------------------------------------------------------------------
    std::printf("\n[4] Hot Sauce bottle meter distribution\n");
    auto bottleProcStorage = std::make_unique<CatBlasterProcessor>();
    CatBlasterProcessor& bottleProc = *bottleProcStorage;
    check(bottleProc.initialize(nullptr) == kResultTrue, "bottle processor initializes");
    check(bottleProc.setupProcessing(setup) == kResultTrue, "bottle processor setup succeeds");
    bottleProc.setActive(true);

    ParameterChanges bottleOut;
    double hitPeak = 0.0;
    runBlock(bottleProc, 512, 36, bottleOut); // full-velocity factory pad 1
    for (int i = 0; i < 12; ++i) { // ~0.14 s
        if (findParam(bottleOut, pOutputRms, value)) hitPeak = std::max(hitPeak, value);
        bottleOut.clearQueue();
        runBlock(bottleProc, 512, -1, bottleOut);
    }
    std::printf("    single full-velocity hit meter peak = %.4f\n", hitPeak);
    check(hitPeak >= 0.35 && hitPeak < 0.82,
          "single full-velocity hit peaks mid-scale (below the top bottle stage)");

    // Cat Blast: a global pile-up should push well above a single hit.
    bottleOut.clearQueue();
    runBlock(bottleProc, 512, 52, bottleOut);
    double blastPeak = 0.0;
    for (int i = 0; i < 80; ++i) { // ~0.85 s
        if (findParam(bottleOut, pOutputRms, value)) blastPeak = std::max(blastPeak, value);
        bottleOut.clearQueue();
        runBlock(bottleProc, 512, -1, bottleOut);
    }
    std::printf("    Cat Blast meter peak = %.4f\n", blastPeak);
    check(blastPeak > hitPeak + 0.1, "Cat Blast drives the bottle higher than a single hit");
    check(blastPeak > 0.7, "Cat Blast reaches the upper bottle stages");

    // Let Cat Blast and the meter fully settle before the Hot Sauce test.
    for (int i = 0; i < 300; ++i) { // ~3.2 s
        bottleOut.clearQueue();
        runBlock(bottleProc, 512, -1, bottleOut);
    }

    // Hot Sauce maxed: the loudest sustained case should pin the top stage.
    ParameterChanges hotIn;
    int32 hotQueueIndex = 0;
    IParamValueQueue* hotQueue = hotIn.addParameterData(pHotSauce, hotQueueIndex);
    int32 hotPointIndex = 0;
    const double hotMax = plainToNormalized(pHotSauce, 1.0);
    check(hotQueue != nullptr &&
              hotQueue->addPoint(0, hotMax, hotPointIndex) == kResultTrue,
          "Hot Sauce parameter change is queued");
    bottleOut.clearQueue();
    runBlock(bottleProc, 512, 36, bottleOut, nullptr, &hotIn);
    double hotPeak = 0.0;
    for (int i = 0; i < 40; ++i) { // ~0.43 s
        if (findParam(bottleOut, pOutputRms, value)) hotPeak = std::max(hotPeak, value);
        bottleOut.clearQueue();
        runBlock(bottleProc, 512, -1, bottleOut);
    }
    std::printf("    Hot Sauce maxed meter peak = %.4f\n", hotPeak);
    check(hotPeak > 0.82, "Hot Sauce maxed pins the top bottle stage");
    bottleProc.terminate();

    meterProc.terminate();
    blastProc.terminate();
    proc.terminate();
    std::printf("\n%s (%d failures)\n", gFailures ? "TESTS FAILED" : "PROCESSOR TESTS PASSED",
                gFailures);
    return gFailures ? 1 : 0;
}
