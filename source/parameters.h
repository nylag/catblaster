#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>

namespace catblaster {

using ParamID = uint32_t;

constexpr int kNumPads = 16;
constexpr int kPadBaseNote = 36; // pads are MIDI notes 36..51
constexpr int kCatBlastNote = kPadBaseNote + kNumPads; // MIDI 52 = Cat Blast
constexpr int kMeowNote = kCatBlastNote + 1;           // MIDI 53 = Meow
constexpr int kNumPadParams = 14;

enum PadParamIndex : int {
    kBShape = 0,
    kBPitch,
    kBSweep,
    kBDecay,
    kBLevel,
    kTLength,
    kTShape,
    kTPitch,
    kTNoise,
    kTMix,
    kTShaping,
    kTLevel,
    kFold,
    kCrush
};

static_assert(kCrush + 1 == kNumPadParams, "pad parameter count mismatch");

enum WaveShape : int {
    kSine = 0,
    kTriangle,
    kSaw,
    kReverseSaw,
    kSquare,
    kNumShapes
};

enum NoiseType : int {
    kWhite = 0,
    kPink,
    kBrown,
    kNumNoiseTypes
};

inline constexpr ParamID padParam(int pad, int which) {
    return static_cast<ParamID>(pad * kNumPadParams + which);
}
inline constexpr int paramPad(ParamID id) { return static_cast<int>(id) / kNumPadParams; }
inline constexpr int paramIndex(ParamID id) { return static_cast<int>(id) % kNumPadParams; }
inline constexpr bool isPadParam(ParamID id) {
    return id < static_cast<ParamID>(kNumPads * kNumPadParams);
}

enum GlobalParam : ParamID {
    pMasterVolume = kNumPads * kNumPadParams,
    pHotSauce,
    pPadActivity,  // read-only UI meter: 16-bit lit-pad mask, packed into 0..1
    // Read-only UI counters: four 4-bit trigger counters per parameter, so
    // every pad trigger (including retriggers while still lit) is observable.
    pPadTrigger0,
    pPadTrigger1,
    pPadTrigger2,
    pPadTrigger3,
    pOutputRms,    // read-only UI meter: smoothed final-output RMS, 0..1
    pCatBlast,     // read-only UI counter: increments on every Cat Blast trigger
    pMeow,         // read-only UI counter: increments on every Meow trigger
    kNumParams
};

constexpr int kTriggerPadsPerParam = 4;
constexpr int kNumTriggerParams = 4;
static_assert(kNumTriggerParams * kTriggerPadsPerParam == kNumPads,
              "trigger counter params must cover every pad");

enum ParamUnit : int {
    kUnitGeneric = 0,
    kUnitPercent,
    kUnitSemitones,
    kUnitMilliseconds,
    kUnitHertz,
    kUnitEnum
};

struct ParamInfo {
    std::string name;
    std::string shortName;
    std::string group;
    ParamUnit unit = kUnitGeneric;
    double minPlain = 0.0;
    double maxPlain = 1.0;
    double defaultPlain = 0.0;
    bool isDiscrete = false;
    bool isLog = false;
    int numSteps = 0;
};

// Per-pad factory kit. Column order:
// body shape, body pitch, body sweep, body decay, body level,
// transient length, transient shape, transient pitch, noise type,
// noise/osc mix, transient shaping, transient level, fold, crush.
inline constexpr double kPadDefaults[kNumPads][kNumPadParams] = {
    //  shape         pitch  sweep  decay  body   tLen  tShape       tPitch  noise   mix   tShapeAmt tLevel fold  crush
    {kSine,          45.0,  30.0,  380.0, 0.90,   8.0, kSine,       1600.0, kWhite, 0.25, 0.45,     0.35,  0.00, 0.00}, // kick
    {kTriangle,     185.0,  14.0,  170.0, 0.65,  14.0, kTriangle,   3200.0, kWhite, 0.75, 0.60,     0.55,  0.10, 0.08}, // snare
    {kSquare,       240.0,   0.0,  120.0, 0.30,  10.0, kSquare,     2400.0, kWhite, 0.90, 0.55,     0.70,  0.05, 0.12}, // clap
    {kSquare,       420.0,   0.0,   55.0, 0.35,   4.0, kSquare,     9000.0, kWhite, 1.00, 0.90,     0.45,  0.00, 0.10}, // closed hat
    {kSquare,       420.0,   0.0,  320.0, 0.30,   6.0, kSquare,     8500.0, kWhite, 1.00, 0.90,     0.35,  0.00, 0.10}, // open hat
    {kSine,          95.0,  20.0,  260.0, 0.75,   6.0, kSine,       1200.0, kWhite, 0.20, 0.50,     0.30,  0.00, 0.00}, // tom low
    {kSine,         140.0,  20.0,  220.0, 0.72,   5.0, kSine,       1500.0, kWhite, 0.20, 0.50,     0.28,  0.00, 0.00}, // tom mid
    {kSine,         205.0,  20.0,  180.0, 0.70,   4.0, kSine,       1800.0, kWhite, 0.20, 0.50,     0.25,  0.00, 0.00}, // tom high
    {kTriangle,     740.0,  10.0,   35.0, 0.40,   2.0, kSquare,     5000.0, kWhite, 0.35, 0.80,     0.60,  0.00, 0.05}, // rim
    {kSquare,       540.0,   0.0,  180.0, 0.45,   3.0, kSquare,     3000.0, kPink,  0.40, 0.70,     0.35,  0.00, 0.00}, // cowbell
    {kSine,          55.0,  24.0,  500.0, 0.85,  10.0, kSine,       1200.0, kBrown, 0.40, 0.40,     0.30,  0.05, 0.00}, // kick 2
    {kTriangle,     240.0,  18.0,  220.0, 0.60,  18.0, kSaw,        4000.0, kPink,  0.80, 0.55,     0.50,  0.00, 0.15}, // snare 2
    {kSquare,       190.0,   0.0,  150.0, 0.30,   8.0, kSquare,     1800.0, kPink,  0.92, 0.50,     0.65,  0.05, 0.10}, // clap 2
    {kTriangle,     350.0,   0.0,   90.0, 0.20,  12.0, kTriangle,   7000.0, kPink,  1.00, 0.85,     0.60,  0.00, 0.05}, // shaker
    {kSquare,       300.0,   0.0,  900.0, 0.25,  25.0, kSquare,     6000.0, kWhite, 0.95, 0.80,     0.40,  0.00, 0.15}, // crash
    {kSine,         330.0,  16.0,  140.0, 0.50,   6.0, kTriangle,   2600.0, kWhite, 0.30, 0.60,     0.40,  0.00, 0.00}, // perc
};

inline std::string padName(int pad) { return "Pad " + std::to_string(pad + 1); }

inline const ParamInfo& paramInfo(ParamID id) {
    static const std::array<ParamInfo, kNumParams> infos = [] {
        std::array<ParamInfo, kNumParams> out{};

        auto setPad = [&out](int pad, int which, ParamInfo info) {
            out[padParam(pad, which)] = std::move(info);
        };

        for (int pad = 0; pad < kNumPads; ++pad) {
            const auto pname = padName(pad);
            const auto& d = kPadDefaults[pad];

            auto make = [&](const char* suffix, const char* shortSuffix, const char* group,
                            ParamUnit unit, double lo, double hi, double def,
                            bool discrete = false, bool log = false, int steps = 0) {
                ParamInfo info;
                info.name = pname + " " + suffix;
                info.shortName = shortSuffix;
                info.group = group;
                info.unit = unit;
                info.minPlain = lo;
                info.maxPlain = hi;
                info.defaultPlain = def;
                info.isDiscrete = discrete;
                info.isLog = log;
                info.numSteps = steps;
                return info;
            };

            setPad(pad, kBShape, make("Body Shape", "B Shape", "Body", kUnitEnum,
                                     0, kNumShapes - 1, d[kBShape], true, false, kNumShapes));
            setPad(pad, kBPitch, make("Body Pitch", "B Pitch", "Body", kUnitHertz,
                                     20, 2000, d[kBPitch], false, true));
            setPad(pad, kBSweep, make("Body Sweep", "B Sweep", "Body", kUnitSemitones,
                                     -48, 48, d[kBSweep]));
            setPad(pad, kBDecay, make("Body Decay", "B Decay", "Body", kUnitMilliseconds,
                                     10, 3000, d[kBDecay], false, true));
            setPad(pad, kBLevel, make("Body Level", "B Level", "Body", kUnitPercent,
                                     0, 1, d[kBLevel]));
            setPad(pad, kTLength, make("Transient Length", "T Length", "Transient", kUnitMilliseconds,
                                      0, 100, d[kTLength]));
            setPad(pad, kTShape, make("Transient Shape", "T Shape", "Transient", kUnitEnum,
                                     0, kNumShapes - 1, d[kTShape], true, false, kNumShapes));
            setPad(pad, kTPitch, make("Transient Pitch", "T Pitch", "Transient", kUnitHertz,
                                     50, 16000, d[kTPitch], false, true));
            setPad(pad, kTNoise, make("Transient Noise", "T Noise", "Transient", kUnitEnum,
                                     0, kNumNoiseTypes - 1, d[kTNoise], true, false, kNumNoiseTypes));
            setPad(pad, kTMix, make("Noise / Osc Mix", "T Mix", "Transient", kUnitPercent,
                                   0, 1, d[kTMix]));
            setPad(pad, kTShaping, make("Transient Shaping", "T Shaping", "Transient", kUnitPercent,
                                       0, 1, d[kTShaping]));
            setPad(pad, kTLevel, make("Transient Level", "T Level", "Transient", kUnitPercent,
                                     0, 1, d[kTLevel]));
            setPad(pad, kFold, make("Fold", "Fold", "Pad FX", kUnitPercent,
                                   0, 1, d[kFold]));
            setPad(pad, kCrush, make("Crush", "Crush", "Pad FX", kUnitPercent,
                                    0, 1, d[kCrush]));
        }

        out[pMasterVolume] = {"Master Volume", "Master", "Master", kUnitPercent, 0, 1, 0.7};
        out[pHotSauce] = {"Hot Sauce", "Hot Sauce", "Master", kUnitPercent, 0, 1, 0.0};
        out[pPadActivity] = {"Pad Activity", "Activity", "Master", kUnitGeneric, 0, 65535, 0};
        for (int i = 0; i < kNumTriggerParams; ++i) {
            const std::string suffix = std::to_string(i + 1);
            out[pPadTrigger0 + i] = {"Pad Triggers " + suffix, "Triggers " + suffix,
                                     "Master", kUnitGeneric, 0, 65535, 0};
        }
        out[pOutputRms] = {"Output RMS", "Output RMS", "Master", kUnitGeneric, 0, 1, 0};
        out[pCatBlast] = {"Cat Blast", "Cat Blast", "Master", kUnitGeneric, 0, 65535, 0};
        out[pMeow] = {"Meow", "Meow", "Master", kUnitGeneric, 0, 65535, 0};

        return out;
    }();
    return infos[id];
}

inline double plainToNormalized(ParamID id, double plain) {
    const auto& info = paramInfo(id);
    plain = std::clamp(plain, info.minPlain, info.maxPlain);
    if (info.isLog && info.minPlain > 0.0) {
        return std::log(plain / info.minPlain) / std::log(info.maxPlain / info.minPlain);
    }
    return (plain - info.minPlain) / (info.maxPlain - info.minPlain);
}

inline double normalizedToPlain(ParamID id, double norm) {
    const auto& info = paramInfo(id);
    norm = std::clamp(norm, 0.0, 1.0);
    if (info.isDiscrete && info.numSteps > 1) {
        int step = static_cast<int>(std::lround(norm * (info.numSteps - 1)));
        return info.minPlain + step * (info.maxPlain - info.minPlain) / (info.numSteps - 1);
    }
    if (info.isLog && info.minPlain > 0.0) {
        return info.minPlain * std::pow(info.maxPlain / info.minPlain, norm);
    }
    return info.minPlain + norm * (info.maxPlain - info.minPlain);
}

inline const char* shapeName(int shape) {
    static const char* names[] = {"Sine", "Triangle", "Saw", "Reverse Saw", "Square"};
    return names[std::clamp(shape, 0, kNumShapes - 1)];
}

inline const char* noiseName(int type) {
    static const char* names[] = {"White", "Pink", "Brown"};
    return names[std::clamp(type, 0, kNumNoiseTypes - 1)];
}

inline std::string formatParamValue(ParamID id, double plain) {
    const auto& info = paramInfo(id);
    switch (info.unit) {
        case kUnitPercent:
            return std::to_string(static_cast<int>(std::lround(plain * 100.0))) + " %";
        case kUnitSemitones:
            return (plain > 0 ? "+" : "") + std::to_string(static_cast<int>(std::lround(plain))) + " st";
        case kUnitMilliseconds:
            return std::to_string(static_cast<int>(std::lround(plain))) + " ms";
        case kUnitHertz:
            if (plain >= 1000.0) {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.2f kHz", plain / 1000.0);
                return buf;
            } else {
                char buf[32];
                std::snprintf(buf, sizeof(buf), "%.1f Hz", plain);
                return buf;
            }
        case kUnitEnum: {
            if (isPadParam(id)) {
                const int which = paramIndex(id);
                if (which == kBShape || which == kTShape) {
                    return shapeName(static_cast<int>(std::lround(plain)));
                }
                if (which == kTNoise) {
                    return noiseName(static_cast<int>(std::lround(plain)));
                }
            }
            return std::to_string(static_cast<int>(std::lround(plain)));
        }
        default: {
            char buf[32];
            std::snprintf(buf, sizeof(buf), "%.2f", plain);
            return buf;
        }
    }
}

struct ParamValues {
    double v[kNumParams];

    ParamValues() {
        for (ParamID id = 0; id < kNumParams; ++id) {
            v[id] = paramInfo(id).defaultPlain;
        }
    }

    double get(ParamID id) const { return v[id]; }
    float getf(ParamID id) const { return static_cast<float>(v[id]); }
    int geti(ParamID id) const { return static_cast<int>(std::lround(v[id])); }
    void setPlain(ParamID id, double plain) {
        v[id] = std::clamp(plain, paramInfo(id).minPlain, paramInfo(id).maxPlain);
    }
    void setNormalized(ParamID id, double norm) { v[id] = normalizedToPlain(id, norm); }
    double normalized(ParamID id) const { return plainToNormalized(id, v[id]); }
};

} // namespace catblaster
