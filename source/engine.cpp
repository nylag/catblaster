#include "engine.h"

#include <algorithm>
#include <cmath>

namespace catblaster {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr float kSilence = 1.0e-5f;
constexpr float kLn1000 = 6.9077553f; // ln(1000): -60 dB in one decay time
} // namespace

void PadVoice::trigger(float velocityIn, float sampleRate) {
    velocity = std::clamp(velocityIn, 0.0f, 1.0f);
    active = true;
    meowActive = false;

    bodyPhase = 0.0f;
    bodyEnv = 1.0f;
    bodyPitchEnv = 1.0f;
    bodyDecayCoef = std::exp(-kLn1000 / std::max(1.0f, params.bodyDecay * sampleRate));
    bodyPitchCoef = std::exp(-1.0f / (0.06f * sampleRate));

    transientPhase = 0.0f;
    transientSamplesTotal = static_cast<int>(std::lround(params.transientLength * sampleRate));
    transientSamplesLeft = transientSamplesTotal;
    shapeLowpass = 0.0f;

    holdCounter = 0;
    heldSample = 0.0f;
}

void PadVoice::extendTransient(int minTotalSamples) {
    if (minTotalSamples <= 0) return;
    if (transientSamplesLeft <= 0) {
        // No remaining transient (including a 0 ms parameter): restart one so
        // Cat Blast has material to modulate.
        transientPhase = 0.0f;
        shapeLowpass = 0.0f;
        transientSamplesTotal = minTotalSamples;
        transientSamplesLeft = minTotalSamples;
        return;
    }
    if (minTotalSamples > transientSamplesTotal) {
        const int elapsed = transientSamplesTotal - transientSamplesLeft;
        transientSamplesTotal = minTotalSamples;
        transientSamplesLeft = std::max(1, minTotalSamples - elapsed);
    }
}

void PadVoice::startMeow(float frequencyHz, float durationSeconds, float velocityIn, float sampleRate) {
    velocity = std::clamp(velocityIn, 0.0f, 1.0f);
    active = true;
    meowActive = true;
    meowBaseFreq = std::max(20.0f, frequencyHz);
    meowDuration = std::max(0.05f, durationSeconds);

    // The body oscillator is silenced: the meow is synthesized entirely by the
    // transient generator and its shaping filter (using the voice's own state).
    bodyEnv = 0.0f;
    bodyPitchEnv = 0.0f;

    transientPhase = 0.0f;
    shapeLowpass = 0.0f;
    transientSamplesTotal = std::max(1, static_cast<int>(std::lround(meowDuration * sampleRate)));
    transientSamplesLeft = transientSamplesTotal;
    pink0 = pink1 = pink2 = 0.0f;
    brown = 0.0f;

    holdCounter = 0;
    heldSample = 0.0f;
}

float PadVoice::nextWhite() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng & 0x00FFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
}

float PadVoice::nextNoise(int type) {
    const float w = nextWhite();
    switch (type) {
        case kPink:
            pink0 = 0.99765f * pink0 + w * 0.0990460f;
            pink1 = 0.96300f * pink1 + w * 0.2965164f;
            pink2 = 0.57000f * pink2 + w * 1.0526913f;
            return (pink0 + pink1 + pink2 + w * 0.1848f) * 0.25f;
        case kBrown:
            brown = (brown + 0.02f * w) / 1.02f;
            return std::clamp(brown * 3.5f, -1.0f, 1.0f);
        case kWhite:
        default:
            return w;
    }
}

float PadVoice::render(const WavetableBank& bank, float sampleRate, const TransientMod& mod) {
    const bool meowing = meowActive;

    // ---- drum body oscillator (silenced while meowing) ------------------
    float body = 0.0f;
    if (!meowing && bodyEnv > kSilence) {
        const float freq = std::clamp(
            params.bodyPitch * std::exp2(params.bodySweep * bodyPitchEnv / 12.0f),
            10.0f, sampleRate * 0.45f);
        bodyPhase += freq / sampleRate;
        bodyPhase -= std::floor(bodyPhase);
        body = bank.sample(params.bodyShape, bodyPhase, freq) * bodyEnv * params.bodyLevel;
        bodyEnv *= bodyDecayCoef;
        bodyPitchEnv *= bodyPitchCoef;
    }

    // ---- transient generator (independent osc + noise + shaping) --------
    // Also the MEOW synth: during a meow the transient generator and its
    // shaping filter are driven by a pitch/filter contour and a vowel envelope.
    float transient = 0.0f;
    if (transientSamplesLeft > 0) {
        const float progress = 1.0f - static_cast<float>(transientSamplesLeft) /
                                          static_cast<float>(transientSamplesTotal);
        float env = 1.0f - progress;
        env *= env;

        TransientMod meowMod;
        const TransientMod* activeMod = &mod;
        bool modOn = mod.active;
        if (meowing) {
            // Pitch contour: rises ~+4 semitones by 30%, then falls to -5 by
            // the end ("mee-ow"). Filter brightness sweeps low -> bright -> dark
            // around the base pitch (1.2x -> 5x -> 1.8x).
            const float riseT = std::clamp(progress / 0.30f, 0.0f, 1.0f);
            const float rise = riseT * riseT * (3.0f - 2.0f * riseT);
            const float fallT = std::clamp((progress - 0.30f) / 0.70f, 0.0f, 1.0f);
            const float fall = fallT * fallT * (3.0f - 2.0f * fallT);
            const float semitones = 4.0f * rise - 9.0f * fall;

            float brightness;
            if (progress < 0.35f) {
                float b = progress / 0.35f;
                b = b * b * (3.0f - 2.0f * b);
                brightness = 1.2f + 3.8f * b;
            } else {
                float b = (progress - 0.35f) / 0.65f;
                b = b * b * (3.0f - 2.0f * b);
                brightness = 5.0f - 3.2f * b;
            }

            // Vowel envelope: 60 ms attack, sustain, release over the last 30%.
            const float attackFrac =
                std::min(0.5f, 60.0f / (1000.0f * std::max(0.05f, meowDuration)));
            float vowelEnv;
            if (progress < attackFrac) {
                const float a = progress / attackFrac;
                vowelEnv = a * a * (3.0f - 2.0f * a);
            } else if (progress < 0.70f) {
                vowelEnv = 1.0f;
            } else {
                const float r = std::clamp((1.0f - progress) / 0.30f, 0.0f, 1.0f);
                vowelEnv = r * r * (3.0f - 2.0f * r);
            }

            meowMod = TransientMod{};
            meowMod.active = true;
            meowMod.pitchHz = std::clamp(
                meowBaseFreq * std::exp2(semitones / 12.0f), 20.0f, sampleRate * 0.45f);
            meowMod.cutoffHz = std::clamp(
                meowMod.pitchHz * brightness, 20.0f, sampleRate * 0.45f);
            meowMod.shape = kSaw;
            meowMod.noise = kBrown;
            meowMod.mix = 0.10f;
            meowMod.drive = 2.2f;
            meowMod.envelope = vowelEnv;
            meowMod.level = 0.20f;
            activeMod = &meowMod;
            modOn = true;
        }

        // Cat Blast (or Meow) modulates the transient generation parameters for
        // this sample only; the stored PadParams are never modified.
        const TransientMod& m = *activeMod;
        const int shape = (modOn && m.shape >= 0) ? m.shape : params.transientShape;
        const int noiseType = (modOn && m.noise >= 0) ? m.noise : params.transientNoise;
        const float pitchMult = (modOn && m.pitchMult > 0.0f) ? m.pitchMult : 1.0f;
        const float mixAmount = (modOn && m.mix >= 0.0f) ? m.mix : params.transientMix;
        const float shaping = (modOn && m.shaping >= 0.0f) ? m.shaping : params.transientShaping;
        const float level = (modOn && m.level >= 0.0f) ? m.level : params.transientLevel;

        float freq;
        if (modOn && m.pitchHz > 0.0f) {
            freq = std::clamp(m.pitchHz, 20.0f, sampleRate * 0.45f);
        } else {
            freq = std::clamp(params.transientPitch * pitchMult, 20.0f, sampleRate * 0.45f);
        }
        const float osc = bank.sample(shape, transientPhase, freq);
        transientPhase += freq / sampleRate;
        transientPhase -= std::floor(transientPhase);

        const float noise = nextNoise(noiseType);
        const float mixed = osc * (1.0f - mixAmount) + noise * mixAmount;

        // Shaping: one-pole tone (200 Hz .. 18 kHz) followed by progressive drive.
        float cutoff;
        if (modOn && m.cutoffHz > 0.0f) {
            cutoff = std::clamp(m.cutoffHz, 20.0f, sampleRate * 0.45f);
        } else {
            cutoff = 200.0f * std::exp2(shaping * 6.4918531f);
        }
        const float a = 1.0f - std::exp(-kTwoPi * cutoff / sampleRate);
        shapeLowpass += a * (mixed - shapeLowpass);
        const float drive = (modOn && m.drive >= 0.0f) ? m.drive : (1.0f + shaping * 4.0f);
        const float sampleEnv = (modOn && m.envelope >= 0.0f) ? m.envelope : env;
        transient = std::tanh(shapeLowpass * drive) * sampleEnv * level;

        --transientSamplesLeft;
    }

    if (meowing && transientSamplesLeft <= 0) {
        meowActive = false;
        active = false;
    } else if (!meowing && bodyEnv < kSilence && transientSamplesLeft <= 0) {
        active = false;
    }

    float x = (body + transient) * velocity;

    // ---- per-pad wavefold ------------------------------------------------
    if (params.fold > 1.0e-4f) {
        const float wet = std::sin(x * (1.0f + params.fold * 11.0f));
        const float mix = std::min(1.0f, params.fold * 4.0f);
        x = x * (1.0f - mix) + wet * mix;
    }

    // ---- per-pad hard clip decimator -------------------------------------
    if (params.crush > 1.0e-4f) {
        const int hold = 1 + static_cast<int>(params.crush * params.crush * 63.0f);
        if (++holdCounter >= hold) {
            holdCounter = 0;
            const float drive = 1.0f + params.crush * 7.0f;
            const float clipped = std::clamp(x * drive, -1.0f, 1.0f);
            const float bits = 15.0f - params.crush * 12.0f; // 15 .. 3 bits
            const float steps = std::exp2(bits - 1.0f);
            heldSample = std::round(clipped * steps) / steps;
        }
        x = heldSample;
    }

    return x;
}

float foldWave(float x, float amount) {
    if (amount <= 1.0e-4f) return x;
    const float drive = 1.0f + amount * 15.0f;
    float y = std::sin(x * drive);
    y = std::sin(y * (1.0f + amount * 5.0f));
    return std::clamp(y, -1.0f, 1.0f);
}

void DrumEngine::initialize(float sampleRate) {
    sampleRate_ = sampleRate > 0.0f ? sampleRate : 48000.0f;
    bank_.initialize(sampleRate_);
    limitRelease_ = std::exp(-1.0f / (0.12f * sampleRate_));
    limitEnv_ = 0.0f;

    for (int i = 0; i < kNumPads; ++i) {
        pads_[static_cast<size_t>(i)] = PadVoice{};
        pads_[static_cast<size_t>(i)].rng = 0x9E3779B9u * static_cast<uint32_t>(i + 1) + 0x1234567u;
        activity_[static_cast<size_t>(i)] = 0.0f;
        // triggerCounts_ intentionally survives re-initialization so a sample
        // rate change does not reset the UI's trigger sequence.
    }

    // Cat Blast runtime state resets, but catBlastTriggerCount_ survives so the
    // editor's trigger baseline stays consistent across a sample-rate change.
    catBlastActive_ = false;
    catBlastTimeLeft_ = 0.0f;
    catBlastEnvelope_ = 0.0f;
    catBlastNextHitSamples_ = 0;
    catBlastSliceSamplesLeft_ = 0;
    catBlastFirstSlice_ = true;
    catBlastRng_ = 0xC0FFEE11u;
    slice_ = CatBlastSlice{};
    glitchHistory_.fill(0.0f);
    repeatBuffer_.fill(0.0f);
    glitchWrite_ = 0;

    // Meow runtime state resets, but meowTriggerCount_ survives so the editor's
    // trigger baseline stays consistent across a sample-rate change.
    meowSlots_.fill(MeowSlot{});
    meowNextSlot_ = kMeowPadCount;
    meowNextSlotSamples_ = 0;
    meowRng_ = 0xACE1F00Du;
    meowLastBaseFreq_ = 450.0f;

    ParamValues defaults;
    setAllParameters(defaults);
}

void DrumEngine::setParameter(ParamID id, double normalized) {
    if (id >= kNumParams) return;
    const double plain = normalizedToPlain(id, normalized);

    if (id == pMasterVolume) {
        masterVolume_ = static_cast<float>(plain);
        return;
    }
    if (id == pHotSauce) {
        hotSauce_ = static_cast<float>(plain);
        return;
    }
    if (id >= pPadActivity) {
        return; // UI-only meter/counter params, written by the processor
    }

    const int pad = paramPad(id);
    const int which = paramIndex(id);
    auto& p = pads_[static_cast<size_t>(pad)].params;

    switch (which) {
        case kBShape: p.bodyShape = static_cast<int>(std::lround(plain)); break;
        case kBPitch: p.bodyPitch = static_cast<float>(plain); break;
        case kBSweep: p.bodySweep = static_cast<float>(plain); break;
        case kBDecay: p.bodyDecay = static_cast<float>(plain / 1000.0); break;
        case kBLevel: p.bodyLevel = static_cast<float>(plain); break;
        case kTLength: p.transientLength = static_cast<float>(plain / 1000.0); break;
        case kTShape: p.transientShape = static_cast<int>(std::lround(plain)); break;
        case kTPitch: p.transientPitch = static_cast<float>(plain); break;
        case kTNoise: p.transientNoise = static_cast<int>(std::lround(plain)); break;
        case kTMix: p.transientMix = static_cast<float>(plain); break;
        case kTShaping: p.transientShaping = static_cast<float>(plain); break;
        case kTLevel: p.transientLevel = static_cast<float>(plain); break;
        case kFold: p.fold = static_cast<float>(plain); break;
        case kCrush: p.crush = static_cast<float>(plain); break;
        default: break;
    }
}

void DrumEngine::setAllParameters(const ParamValues& values) {
    for (ParamID id = 0; id < kNumParams; ++id) {
        setParameter(id, values.normalized(id));
    }
}

void DrumEngine::noteOn(int note, float velocity) {
    if (note == kCatBlastNote) {
        if (velocity > 0.0f) triggerCatBlast();
        return;
    }
    if (note == kMeowNote) {
        if (velocity > 0.0f) triggerMeow();
        return;
    }
    const int pad = note - kPadBaseNote;
    if (pad < 0 || pad >= kNumPads) return;
    if (velocity <= 0.0f) return; // ignore note-off-as-zero-velocity
    triggerPad(pad, velocity);
}

void DrumEngine::triggerPad(int pad, float velocity) {
    if (pad < 0 || pad >= kNumPads) return;
    auto& voice = pads_[static_cast<size_t>(pad)];
    voice.trigger(velocity, sampleRate_);
    if (catBlastActive_) {
        const float seconds = 0.03f + 0.07f * catRandom();
        voice.extendTransient(std::max(1, static_cast<int>(seconds * sampleRate_)));
    }
    activity_[static_cast<size_t>(pad)] = 1.0f;
    ++triggerCounts_[static_cast<size_t>(pad)];
}

void DrumEngine::triggerCatBlast() {
    catBlastActive_ = true;
    catBlastTimeLeft_ = kCatBlastSeconds;
    catBlastEnvelope_ = 1.0f;
    catBlastNextHitSamples_ = 0;
    catBlastSliceSamplesLeft_ = 0;
    catBlastFirstSlice_ = true;
    ++catBlastTriggerCount_;
    catBlastRng_ ^= 0x9E3779B9u * (catBlastTriggerCount_ | 1u);
    if (catBlastRng_ == 0) catBlastRng_ = 0xC0FFEE11u;

    // Give voices that are already ringing transient material to modulate.
    for (auto& pad : pads_) {
        if (!pad.active) continue;
        const float seconds = 0.03f + 0.07f * catRandom();
        pad.extendTransient(std::max(1, static_cast<int>(seconds * sampleRate_)));
    }
}

void DrumEngine::triggerMeow() {
    ++meowTriggerCount_;
    meowRng_ ^= 0x9E3779B9u * (meowTriggerCount_ | 1u);
    if (meowRng_ == 0) meowRng_ = 0xACE1F00Du;

    // Random base pitch per burst, log-uniform between the lower/realistic
    // (~350 Hz) and higher/cute (~600 Hz) meow registers.
    const float r = meowRandom();
    float base = std::exp(std::log(350.0f) + r * (std::log(600.0f) - std::log(350.0f)));
    base = std::clamp(base, 350.0f, 600.0f);
    meowLastBaseFreq_ = base;

    // Shuffle the five animated cat pads so the staggered order varies.
    std::array<int, kMeowPadCount> order = kAnimatedPads;
    for (int i = kMeowPadCount - 1; i > 0; --i) {
        const int j = static_cast<int>(meowRandom() * static_cast<float>(i + 1)) % (i + 1);
        std::swap(order[static_cast<size_t>(i)], order[static_cast<size_t>(j)]);
    }
    for (int i = 0; i < kMeowPadCount; ++i) {
        MeowSlot& slot = meowSlots_[static_cast<size_t>(i)];
        slot.pad = order[static_cast<size_t>(i)];
        const float cents = -50.0f + 100.0f * meowRandom();
        slot.frequencyHz = base * std::exp2(cents / 1200.0f);
        // Long drawl: 1.3 .. 1.8 s per cat (the pitch/filter contour stretches
        // proportionally with the duration, so the meow sounds slower).
        slot.durationSeconds = 1.30f + 0.50f * meowRandom();
        slot.velocity = 0.9f;
    }
    meowNextSlot_ = 0;
    meowNextSlotSamples_ = 0;
}

float DrumEngine::meowRandom() {
    meowRng_ ^= meowRng_ << 13;
    meowRng_ ^= meowRng_ >> 17;
    meowRng_ ^= meowRng_ << 5;
    return static_cast<float>(meowRng_ & 0x00FFFFFFu) / 16777216.0f;
}

void DrumEngine::triggerMeowSlot(int slot) {
    if (slot < 0 || slot >= kMeowPadCount) return;
    const MeowSlot& ms = meowSlots_[static_cast<size_t>(slot)];
    auto& voice = pads_[static_cast<size_t>(ms.pad)];
    voice.startMeow(ms.frequencyHz, ms.durationSeconds, ms.velocity, sampleRate_);
    activity_[static_cast<size_t>(ms.pad)] = 1.0f;
    ++triggerCounts_[static_cast<size_t>(ms.pad)];
}

bool DrumEngine::meowActive() const {
    if (meowNextSlot_ < kMeowPadCount) return true;
    for (int pad : kAnimatedPads) {
        const auto& voice = pads_[static_cast<size_t>(pad)];
        if (voice.active && voice.meowActive) return true;
    }
    return false;
}

void DrumEngine::allNotesOff() {
    for (auto& pad : pads_) pad.active = false;
    meowNextSlot_ = kMeowPadCount;
    meowNextSlotSamples_ = 0;
}

float DrumEngine::catRandom() {
    catBlastRng_ ^= catBlastRng_ << 13;
    catBlastRng_ ^= catBlastRng_ >> 17;
    catBlastRng_ ^= catBlastRng_ << 5;
    return static_cast<float>(catBlastRng_ & 0x00FFFFFFu) / 16777216.0f;
}

void DrumEngine::beginCatBlastSlice() {
    CatBlastSlice& s = slice_;

    // Transient generation parameters are pushed up and randomized per slice:
    // pitch jumps up to 4x, the tone filter opens, noise dominates and the
    // level rises, with waveform/noise type changing slice to slice.
    s.transient = TransientMod{};
    s.transient.active = true;
    s.transient.pitchMult = 1.0f + 3.0f * catRandom();
    s.transient.shape = static_cast<int>(catRandom() * static_cast<float>(kNumShapes)) % kNumShapes;
    s.transient.noise = static_cast<int>(catRandom() * static_cast<float>(kNumNoiseTypes)) %
                        kNumNoiseTypes;
    s.transient.mix = 0.55f + 0.45f * catRandom();
    s.transient.shaping = 0.75f + 0.25f * catRandom();
    s.transient.level = 0.80f + 0.20f * catRandom();

    const float sliceSeconds = 0.006f + 0.020f * catRandom();
    catBlastSliceSamplesLeft_ = std::max(1, static_cast<int>(sliceSeconds * sampleRate_));

    s.drive = 1.0f + 2.5f * catRandom();
    s.fold = 0.25f + 0.65f * catRandom();

    const float pick = catRandom();
    if (catBlastFirstSlice_) {
        // Make sure the very first slice is audible and punchy.
        catBlastFirstSlice_ = false;
        s.mode = kGlitchFold;
        s.drive = 1.4f + 1.2f * catRandom();
        s.fold = 0.30f + 0.40f * catRandom();
    } else if (pick < 0.30f) {
        s.mode = kGlitchFold;
    } else if (pick < 0.50f) {
        s.mode = kGlitchHold;
    } else if (pick < 0.68f) {
        s.mode = kGlitchRepeat;
    } else if (pick < 0.80f) {
        s.mode = kGlitchMute;
    } else {
        s.mode = kGlitchNormal;
    }

    const int maxHold = std::max(1, static_cast<int>(0.004f * sampleRate_));
    s.holdLen = 1 + static_cast<int>(catRandom() * static_cast<float>(maxHold));
    s.holdPhase = 0;
    s.held = 0.0f;
    s.bits = 3 + static_cast<int>(catRandom() * 9.0f); // 3 .. 11 bits

    const int maxRepeat = std::min(kGlitchBufferSize / 2,
                                   std::max(1, static_cast<int>(0.035f * sampleRate_)));
    const int minRepeat = std::min(maxRepeat, std::max(1, static_cast<int>(0.006f * sampleRate_)));
    s.repeatLen = minRepeat + static_cast<int>(catRandom() * static_cast<float>(maxRepeat - minRepeat + 1));
    s.repeatLen = std::clamp(s.repeatLen, 1, maxRepeat);
    s.repeatPos = 0;

    if (s.mode == kGlitchRepeat) {
        const int mask = kGlitchBufferSize - 1;
        for (int j = 0; j < s.repeatLen; ++j) {
            int idx = (glitchWrite_ - s.repeatLen + j) & mask;
            if (idx < 0) idx += kGlitchBufferSize;
            repeatBuffer_[static_cast<size_t>(j)] = glitchHistory_[static_cast<size_t>(idx)];
        }
    }
}

float DrumEngine::processCatBlastSample(float x) {
    CatBlastSlice& s = slice_;
    float y = x;

    switch (s.mode) {
        case kGlitchMute:
            y = 0.0f;
            break;
        case kGlitchHold: {
            if (s.holdPhase <= 0) {
                s.holdPhase = s.holdLen;
                const float driven = std::clamp(x * s.drive, -1.0f, 1.0f);
                const float steps = std::exp2(static_cast<float>(s.bits - 1));
                s.held = std::round(driven * steps) / steps;
            }
            --s.holdPhase;
            y = s.held;
            break;
        }
        case kGlitchRepeat:
            if (s.repeatLen > 0) {
                if (s.repeatPos >= s.repeatLen) s.repeatPos = 0;
                y = foldWave(repeatBuffer_[static_cast<size_t>(s.repeatPos++)] * s.drive, s.fold);
            } else {
                y = foldWave(x * s.drive, s.fold);
            }
            break;
        case kGlitchFold:
            y = foldWave(x * s.drive, s.fold);
            break;
        case kGlitchNormal:
        default:
            break;
    }

    y = std::clamp(y, -1.0f, 1.0f);
    glitchHistory_[static_cast<size_t>(glitchWrite_ & (kGlitchBufferSize - 1))] = y;
    ++glitchWrite_;
    return y;
}

float DrumEngine::applyHotSauce(float x) {
    if (hotSauce_ <= 1.0e-4f) {
        limitEnv_ = 0.0f;
        return x;
    }

    float y = foldWave(x, hotSauce_);
    y *= 1.0f + hotSauce_ * 6.0f;

    // Ultra limiter: instant attack, 120 ms release, hard ceiling.
    const float magnitude = std::abs(y);
    limitEnv_ = magnitude > limitEnv_ ? magnitude : limitEnv_ * limitRelease_;
    const float gain = limitEnv_ > kHotCeiling ? kHotCeiling / limitEnv_ : 1.0f;
    y *= gain;

    return std::clamp(y, -kHotCeiling, kHotCeiling);
}

void DrumEngine::render(float* left, float* right, int numSamples) {
    if (left == nullptr) return;

    const float dt = 1.0f / std::max(1.0f, sampleRate_);
    constexpr float kBlastTailFade = 0.08f;

    for (int i = 0; i < numSamples; ++i) {
        if (catBlastActive_) {
            catBlastTimeLeft_ -= dt;
            if (catBlastTimeLeft_ <= 0.0f) {
                catBlastActive_ = false;
                catBlastTimeLeft_ = 0.0f;
                catBlastEnvelope_ = 0.0f;
                catBlastSliceSamplesLeft_ = 0;
                catBlastNextHitSamples_ = 0;
            } else {
                catBlastEnvelope_ = std::min(1.0f, catBlastTimeLeft_ / kBlastTailFade);
            }
        }

        if (catBlastActive_) {
            // Make Cat Blast audible even without incoming MIDI: schedule
            // randomized, transient-heavy pad hits for the whole burst.
            if (catBlastNextHitSamples_ <= 0) {
                const int pad = static_cast<int>(catRandom() * static_cast<float>(kNumPads)) % kNumPads;
                const float velocity = 0.8f + 0.2f * catRandom();
                triggerPad(pad, velocity);
                catBlastNextHitSamples_ = std::max(
                    1, static_cast<int>((0.055f + 0.115f * catRandom()) * sampleRate_));
            } else {
                --catBlastNextHitSamples_;
            }

            if (catBlastSliceSamplesLeft_ <= 0) beginCatBlastSlice();
            --catBlastSliceSamplesLeft_;
        }

        // Meow: staggered triggers across the five animated cat pads.
        if (meowNextSlot_ < kMeowPadCount) {
            if (meowNextSlotSamples_ <= 0) {
                triggerMeowSlot(meowNextSlot_);
                ++meowNextSlot_;
                meowNextSlotSamples_ = std::max(
                    1, static_cast<int>(std::lround(kMeowStaggerSeconds * sampleRate_)));
            } else {
                --meowNextSlotSamples_;
            }
        }

        TransientMod mod;
        if (catBlastActive_) mod = slice_.transient;

        float mix = 0.0f;
        for (auto& pad : pads_) {
            if (pad.active) mix += pad.render(bank_, sampleRate_, mod);
        }

        float output = mix;
        if (catBlastActive_) {
            const float wet = processCatBlastSample(mix);
            const float env = catBlastEnvelope_;
            // The glitch stage replaces the mix fully during the burst and
            // fades back to dry at the tail; keep the blend bounded too.
            output = std::clamp(mix * (1.0f - env) + wet * env, -1.0f, 1.0f);
        }

        output *= masterVolume_;
        output = applyHotSauce(output);

        left[i] = output;
        if (right != nullptr) right[i] = output;
    }

    // Pad illumination meter: block-rate exponential decay (~250 ms).
    const float decay = std::exp(-static_cast<float>(numSamples) /
                                 (kActivityDecaySeconds * sampleRate_));
    for (auto& value : activity_) value *= decay;
}

int DrumEngine::activeVoiceCount() const {
    int count = 0;
    for (const auto& pad : pads_) {
        if (pad.active) ++count;
    }
    return count;
}

uint16_t DrumEngine::activityMask() const {
    uint16_t mask = 0;
    for (int i = 0; i < kNumPads; ++i) {
        if (activity_[static_cast<size_t>(i)] > 0.05f) {
            mask = static_cast<uint16_t>(mask | (1u << i));
        }
    }
    return mask;
}

uint32_t DrumEngine::triggerCount(int pad) const {
    if (pad < 0 || pad >= kNumPads) return 0;
    return triggerCounts_[static_cast<size_t>(pad)];
}

} // namespace catblaster
