#pragma once

#include "parameters.h"
#include "wavetables.h"

#include <array>
#include <cstdint>

namespace catblaster {

struct PadParams {
    int bodyShape = kSine;
    float bodyPitch = 60.0f;
    float bodySweep = 0.0f;
    float bodyDecay = 0.3f; // seconds
    float bodyLevel = 0.8f;

    float transientLength = 0.01f; // seconds
    int transientShape = kSine;
    float transientPitch = 2000.0f;
    int transientNoise = kWhite;
    float transientMix = 0.5f;
    float transientShaping = 0.5f;
    float transientLevel = 0.5f;

    float fold = 0.0f;
    float crush = 0.0f;
};

// Temporary per-slice modulation applied to transient generation during Cat Blast
// or per-voice modulation during Meow. Derived from the stored pad parameters at
// render time, never written back to them.
struct TransientMod {
    bool active = false;
    float pitchMult = 1.0f;
    int shape = -1;     // -1 keeps the pad parameter
    int noise = -1;     // -1 keeps the pad parameter
    float mix = -1.0f;  // < 0 keeps the pad parameter
    float shaping = -1.0f;
    float level = -1.0f;
    // Direct overrides used by Meow (values <= 0 fall back to the fields above).
    float pitchHz = -1.0f;
    float cutoffHz = -1.0f;
    float drive = -1.0f;
    float envelope = -1.0f;
};

struct PadVoice {
    PadParams params;
    bool active = false;
    float velocity = 0.0f;

    float bodyPhase = 0.0f;
    float bodyEnv = 0.0f;
    float bodyPitchEnv = 0.0f;
    float bodyDecayCoef = 0.0f;
    float bodyPitchCoef = 0.0f;

    float transientPhase = 0.0f;
    int transientSamplesLeft = 0;
    int transientSamplesTotal = 0;

    float shapeLowpass = 0.0f;
    float pink0 = 0.0f, pink1 = 0.0f, pink2 = 0.0f;
    float brown = 0.0f;
    uint32_t rng = 1u;

    int holdCounter = 0;
    float heldSample = 0.0f;

    // MEOW: the transient generator and its shaping filter synthesize a meow
    // for the five animated cat pads; the stored pad parameters are untouched.
    bool meowActive = false;
    float meowBaseFreq = 450.0f;
    float meowDuration = 0.75f;

    void trigger(float velocityIn, float sampleRate);
    // Cat Blast helper: stretches (or restarts) the transient so the glitch has
    // transient material to shape. Does not modify the stored pad parameters.
    void extendTransient(int minTotalSamples);
    void startMeow(float frequencyHz, float durationSeconds, float velocityIn, float sampleRate);
    float render(const WavetableBank& bank, float sampleRate, const TransientMod& mod = {});
    float nextWhite();
    float nextNoise(int type);
};

// Bounded sine wavefolder used by the Hot Sauce stage. Output stays in [-1, 1],
// so it distorts by folding in on itself instead of clipping.
float foldWave(float x, float amount);

class DrumEngine {
public:
    static constexpr float kHotCeiling = 0.95f; // -0.45 dBFS
    static constexpr float kActivityDecaySeconds = 0.25f;
    static constexpr float kCatBlastSeconds = 2.0f;
    static constexpr float kMeowStaggerSeconds = 0.09f;
    // The five animated cat pads (0-based: pads 3, 6, 9, 12, 15).
    static constexpr int kMeowPadCount = 5;
    static constexpr std::array<int, kMeowPadCount> kAnimatedPads = {2, 5, 8, 11, 14};

    void initialize(float sampleRate);
    void setParameter(ParamID id, double normalized);
    void setAllParameters(const ParamValues& values);
    void noteOn(int note, float velocity);
    void triggerPad(int pad, float velocity);
    void triggerCatBlast();
    void triggerMeow();
    void allNotesOff();
    void render(float* left, float* right, int numSamples);
    int activeVoiceCount() const;
    uint16_t activityMask() const;
    uint32_t triggerCount(int pad) const;
    uint32_t catBlastTriggerCount() const { return catBlastTriggerCount_; }
    bool catBlastActive() const { return catBlastActive_; }
    uint32_t meowTriggerCount() const { return meowTriggerCount_; }
    bool meowActive() const;
    float lastMeowBasePitch() const { return meowLastBaseFreq_; }
    const WavetableBank& wavetables() const { return bank_; }

private:
    static constexpr int kGlitchBufferSize = 8192; // power of two

    struct MeowSlot {
        int pad = 0;
        float frequencyHz = 450.0f;
        float durationSeconds = 0.75f;
        float velocity = 0.9f;
    };

    enum CatGlitchMode : int {
        kGlitchNormal = 0,
        kGlitchFold,
        kGlitchHold,
        kGlitchRepeat,
        kGlitchMute
    };

    struct CatBlastSlice {
        TransientMod transient;
        int mode = kGlitchNormal;
        float drive = 1.0f;
        float fold = 0.0f;
        int holdLen = 1;
        int holdPhase = 0;
        float held = 0.0f;
        int bits = 12;
        int repeatLen = 0;
        int repeatPos = 0;
    };

    float applyHotSauce(float x);
    void beginCatBlastSlice();
    float processCatBlastSample(float x);
    float catRandom();
    float meowRandom();
    void triggerMeowSlot(int slot);

    std::array<PadVoice, kNumPads> pads_{};
    std::array<float, kNumPads> activity_{};
    std::array<uint32_t, kNumPads> triggerCounts_{};
    WavetableBank bank_;
    float sampleRate_ = 48000.0f;
    float masterVolume_ = 0.7f;
    float hotSauce_ = 0.0f;
    float limitEnv_ = 0.0f;
    float limitRelease_ = 0.0f;

    // ---- Cat Blast global glitch state -----------------------------------
    bool catBlastActive_ = false;
    float catBlastTimeLeft_ = 0.0f;
    float catBlastEnvelope_ = 0.0f;
    uint32_t catBlastTriggerCount_ = 0;
    uint32_t catBlastRng_ = 0xC0FFEE11u;
    int catBlastNextHitSamples_ = 0;
    int catBlastSliceSamplesLeft_ = 0;
    bool catBlastFirstSlice_ = true;
    CatBlastSlice slice_{};
    std::array<float, kGlitchBufferSize> glitchHistory_{};
    int glitchWrite_ = 0;
    std::array<float, kGlitchBufferSize> repeatBuffer_{};

    // ---- Meow state (staggered synthesis on the animated cat pads) --------
    std::array<MeowSlot, kMeowPadCount> meowSlots_{};
    int meowNextSlot_ = kMeowPadCount;
    int meowNextSlotSamples_ = 0;
    uint32_t meowTriggerCount_ = 0; // survives initialize (editor feedback)
    uint32_t meowRng_ = 0xACE1F00Du;
    float meowLastBaseFreq_ = 450.0f;
};

} // namespace catblaster
