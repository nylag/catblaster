#include "engine.h"
#include "parameters.h"
#include "wavetables.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

int gFailures = 0;

void check(bool ok, const std::string& label) {
    std::printf("  %s: %s\n", ok ? "ok" : "FAIL", label.c_str());
    if (!ok) ++gFailures;
    std::fflush(stdout);
}

void checkNear(double value, double expected, double tol, const std::string& label) {
    const bool ok = std::abs(value - expected) <= tol;
    std::printf("  %s: %s (got %.6f, expected %.6f +/- %.6f)\n",
                ok ? "ok" : "FAIL", label.c_str(), value, expected, tol);
    if (!ok) ++gFailures;
    std::fflush(stdout);
}

struct Buffers {
    std::vector<float> l, r;
    explicit Buffers(int n) : l(static_cast<size_t>(n), 0.f), r(static_cast<size_t>(n), 0.f) {}
};

float peak(const std::vector<float>& v, int from = 0, int to = -1) {
    if (to < 0) to = static_cast<int>(v.size());
    float p = 0.f;
    for (int i = from; i < to; ++i) p = std::max(p, std::abs(v[static_cast<size_t>(i)]));
    return p;
}

float rms(const std::vector<float>& v, int from = 0, int to = -1) {
    if (to < 0) to = static_cast<int>(v.size());
    double sum = 0.0;
    for (int i = from; i < to; ++i) {
        const double x = v[static_cast<size_t>(i)];
        sum += x * x;
    }
    return static_cast<float>(std::sqrt(sum / std::max(1, to - from)));
}

int signChanges(const std::vector<float>& v, int from, int to) {
    int changes = 0;
    int lastSign = 0;
    for (int i = from; i < to; ++i) {
        const float x = v[static_cast<size_t>(i)];
        if (std::abs(x) < 1e-6f) continue;
        const int sign = x > 0.f ? 1 : -1;
        if (lastSign != 0 && sign != lastSign) ++changes;
        lastSign = sign;
    }
    return changes;
}

double meanAbsDiff(const std::vector<float>& v, int from = 0, int to = -1) {
    if (to < 0) to = static_cast<int>(v.size());
    double sum = 0.0;
    for (int i = from + 1; i < to; ++i) {
        sum += std::abs(v[static_cast<size_t>(i)] - v[static_cast<size_t>(i - 1)]);
    }
    return sum / std::max(1, to - from - 1);
}

int equalNeighbours(const std::vector<float>& v) {
    int count = 0;
    for (size_t i = 1; i < v.size(); ++i) {
        if (v[i] == v[i - 1]) ++count;
    }
    return count;
}

int distinctValues(const std::vector<float>& v) {
    std::set<int> values;
    for (float x : v) values.insert(static_cast<int>(std::lround(x * 1.0e6)));
    return static_cast<int>(values.size());
}

int lastNonZero(const std::vector<float>& v, float threshold = 1e-7f) {
    for (int i = static_cast<int>(v.size()) - 1; i >= 0; --i) {
        if (std::abs(v[static_cast<size_t>(i)]) > threshold) return i;
    }
    return -1;
}

float maxAbsDifference(const std::vector<float>& a, const std::vector<float>& b) {
    float diff = 0.f;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i) {
        diff = std::max(diff, std::abs(a[i] - b[i]));
    }
    return diff;
}

constexpr float kSr = 48000.f;

catblaster::ParamValues baseParams() {
    catblaster::ParamValues p;
    p.setPlain(catblaster::pMasterVolume, 1.0);
    p.setPlain(catblaster::pHotSauce, 0.0);
    return p;
}

void setPad(catblaster::ParamValues& p, int pad, int which, double plain) {
    p.setPlain(catblaster::padParam(pad, which), plain);
}

void renderPad(catblaster::DrumEngine& engine, const catblaster::ParamValues& p, int pad,
               Buffers& buf, float velocity = 1.f) {
    engine.setAllParameters(p);
    engine.allNotesOff();
    engine.triggerPad(pad, velocity);
    std::fill(buf.l.begin(), buf.l.end(), 0.f);
    std::fill(buf.r.begin(), buf.r.end(), 0.f);
    engine.render(buf.l.data(), buf.r.data(), static_cast<int>(buf.l.size()));
}

} // namespace

int main() {
    using namespace catblaster;

    std::printf("CatBlaster DSP verification\n\n");

    // ------------------------------------------------------------------
    std::printf("[1] Wavetable bank shapes, phase and band limiting\n");
    {
        WavetableBank bank;
        bank.initialize(kSr);
        check(bank.isReady(), "bank initialized");
        checkNear(bank.shapeAt(kSine, 0, 0.f), 0.0, 1e-6, "sine starts at zero crossing");
        checkNear(bank.shapeAt(kSine, 0, 0.25f), 1.0, 1e-3, "sine peaks at quarter cycle");
        check(bank.shapeAt(kSquare, 0, 0.25f) > 0.6f, "square positive in first half");
        check(bank.shapeAt(kSquare, 0, 0.75f) < -0.6f, "square negative in second half");
        check(bank.shapeAt(kSaw, 0, 0.1f) > 0.f && bank.shapeAt(kSaw, 0, 0.9f) < 0.f,
              "saw ramps from positive to negative");
        checkNear(bank.shapeAt(kReverseSaw, 0, 0.13f), -bank.shapeAt(kSaw, 0, 0.13f), 1e-5,
                  "reverse saw is the negation of saw");
        check(std::abs(bank.shapeAt(kTriangle, 0, 0.5f)) < 0.02f, "triangle is zero at half cycle");

        int m1 = 0, m2 = 0, h1 = 0, h2 = 0;
        float blend = 0.f, blend2 = 0.f;
        bank.mipForFrequency(100.f, m1, m2, blend);
        bank.mipForFrequency(8000.f, h1, h2, blend2);
        check(h2 > m2, "higher pitch selects a more band-limited mip");
    }

    // ------------------------------------------------------------------
    std::printf("\n[2] Silence when idle\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        Buffers buf(1024);
        engine.render(buf.l.data(), buf.r.data(), 1024);
        checkNear(peak(buf.l), 0.0, 1e-9, "idle engine renders silence");
        check(engine.activeVoiceCount() == 0, "no active voices while idle");
    }

    // ------------------------------------------------------------------
    std::printf("\n[3] Pad mapping, velocity and note range\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        const auto p = baseParams();
        engine.setAllParameters(p);

        engine.noteOn(kPadBaseNote, 1.f);
        check(engine.activeVoiceCount() == 1, "note 36 triggers pad 1");
        engine.noteOn(kMeowNote + 1, 1.f);
        check(engine.activeVoiceCount() == 1, "notes above 53 are ignored");
        engine.noteOn(kPadBaseNote + kNumPads - 1, 1.f);
        check(engine.activeVoiceCount() == 2, "note 51 triggers pad 16");
        engine.allNotesOff();
        check(engine.activeVoiceCount() == 0, "all notes off clears voices");

        auto voiceParams = baseParams();
        setPad(voiceParams, 0, kBShape, kSine);
        setPad(voiceParams, 0, kBPitch, 220);
        setPad(voiceParams, 0, kBSweep, 0);
        setPad(voiceParams, 0, kBDecay, 2000);
        setPad(voiceParams, 0, kTLength, 0);

        Buffers loud(8192), quiet(8192);
        renderPad(engine, voiceParams, 0, loud, 1.0f);
        renderPad(engine, voiceParams, 0, quiet, 0.25f);
        checkNear(peak(quiet.l) / peak(loud.l), 0.25, 0.01, "velocity scales output linearly");
    }

    // ------------------------------------------------------------------
    std::printf("\n[4] Body oscillator frequency and pitch sweep\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);

        auto p = baseParams();
        setPad(p, 0, kBShape, kSine);
        setPad(p, 0, kBPitch, 440);
        setPad(p, 0, kBSweep, 0);
        setPad(p, 0, kBDecay, 3000);
        setPad(p, 0, kBLevel, 1.0);
        setPad(p, 0, kTLength, 0);
        setPad(p, 0, kTLevel, 0.0);

        Buffers buf(48000);
        renderPad(engine, p, 0, buf);
        // 440 Hz sine -> 880 sign changes per second.
        checkNear(signChanges(buf.l, 0, 48000), 880, 24, "440 Hz body gives 880 zero crossings");

        setPad(p, 0, kBSweep, 24);
        Buffers swept(24000);
        renderPad(engine, p, 0, swept);
        const int early = signChanges(swept.l, 0, 4800);
        const int late = signChanges(swept.l, 14400, 19200);
        std::printf("    sweep crossings early=%d late=%d\n", early, late);
        check(early > late * 2, "positive sweep starts high and falls back to the base pitch");
    }

    // ------------------------------------------------------------------
    std::printf("\n[5] Body decay envelope\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        auto p = baseParams();
        setPad(p, 0, kBShape, kSine);
        setPad(p, 0, kBPitch, 200);
        setPad(p, 0, kBSweep, 0);
        setPad(p, 0, kBLevel, 1.0);
        setPad(p, 0, kTLength, 0);

        setPad(p, 0, kBDecay, 50);
        Buffers shortDecay(24000);
        renderPad(engine, p, 0, shortDecay);

        setPad(p, 0, kBDecay, 800);
        Buffers longDecay(24000);
        renderPad(engine, p, 0, longDecay);

        const float shortTail = rms(shortDecay.l, 9600, 14400);
        const float longTail = rms(longDecay.l, 9600, 14400);
        std::printf("    tail rms short=%.5f long=%.5f\n", shortTail, longTail);
        check(longTail > shortTail * 5.f, "longer decay keeps ringing at 200-300 ms");
    }

    // ------------------------------------------------------------------
    std::printf("\n[6] Transient length is exact and independent of the body\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);

        auto transientOnly = baseParams();
        setPad(transientOnly, 0, kBLevel, 0.0);
        setPad(transientOnly, 0, kTLevel, 1.0);
        setPad(transientOnly, 0, kTMix, 0.0);
        setPad(transientOnly, 0, kTPitch, 1000);
        setPad(transientOnly, 0, kTShaping, 0.5);

        setPad(transientOnly, 0, kTLength, 10);
        Buffers ten(9600);
        renderPad(engine, transientOnly, 0, ten);
        const int total10 = static_cast<int>(0.010f * kSr);
        const int last10 = lastNonZero(ten.l);
        std::printf("    10 ms transient last nonzero sample=%d (length %d)\n", last10, total10);
        check(last10 >= 0 && last10 < total10 + 2, "10 ms transient stops at 10 ms");
        checkNear(rms(ten.l, total10 + 4), 0.0, 1e-9, "silence after the transient length");

        setPad(transientOnly, 0, kTLength, 50);
        Buffers fifty(9600);
        renderPad(engine, transientOnly, 0, fifty);
        check(lastNonZero(fifty.l) > total10 * 2, "50 ms transient extends past 10 ms");
        checkNear(rms(fifty.l, static_cast<int>(0.050f * kSr) + 4), 0.0, 1e-9,
                  "50 ms transient stops at 50 ms");

        setPad(transientOnly, 0, kTLength, 0);
        Buffers zero(9600);
        renderPad(engine, transientOnly, 0, zero);
        checkNear(peak(zero.l), 0.0, 1e-9, "0 ms transient is completely disabled");

        // Body parameters must not alter the transient generator.
        auto a = transientOnly;
        auto b = transientOnly;
        setPad(a, 0, kTLength, 100);
        setPad(b, 0, kTLength, 100);
        setPad(a, 0, kBPitch, 80);
        setPad(b, 0, kBPitch, 900);
        setPad(a, 0, kBShape, kSine);
        setPad(b, 0, kBShape, kSquare);
        Buffers bufA(9600), bufB(9600);
        renderPad(engine, b, 0, bufB);
        renderPad(engine, a, 0, bufA);
        check(maxAbsDifference(bufA.l, bufB.l) < 1e-7f,
              "changing body pitch/shape does not change transient output");

        // The transient keeps sounding after the body has died away.
        auto longTransient = baseParams();
        setPad(longTransient, 0, kBLevel, 0.5);
        setPad(longTransient, 0, kBDecay, 10);
        setPad(longTransient, 0, kTLength, 100);
        setPad(longTransient, 0, kTLevel, 0.8);
        Buffers tail(9600);
        renderPad(engine, longTransient, 0, tail);
        check(rms(tail.l, 1440, 3840) > 0.002f, "transient still sounds after body decay");
    }

    // ------------------------------------------------------------------
    std::printf("\n[7] Transient wavetable shapes\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        auto p = baseParams();
        setPad(p, 0, kBLevel, 0.0);
        setPad(p, 0, kTLength, 100);
        setPad(p, 0, kTLevel, 1.0);
        setPad(p, 0, kTMix, 0.0);
        setPad(p, 0, kTPitch, 200);
        setPad(p, 0, kTShaping, 1.0);

        auto renderShape = [&](int shape) {
            setPad(p, 0, kTShape, shape);
            Buffers buf(4800);
            renderPad(engine, p, 0, buf);
            return buf;
        };

        const auto sine = renderShape(kSine);
        const auto square = renderShape(kSquare);
        const auto saw = renderShape(kSaw);
        const auto reverse = renderShape(kReverseSaw);
        const auto triangle = renderShape(kTriangle);

        std::printf("    rms sine=%.4f square=%.4f tri=%.4f\n",
                    rms(sine.l), rms(square.l), rms(triangle.l));
        auto crest = [](const Buffers& b) { return peak(b.l) / std::max(1e-9f, rms(b.l)); };
        check(crest(square) < crest(sine), "square has a lower crest factor than sine");
        check(std::abs(rms(triangle.l) - rms(sine.l)) > 0.01f, "triangle differs from sine");
        check(maxAbsDifference(saw.l, reverse.l) > 0.1f, "saw and reverse saw differ");
        bool negated = true;
        for (size_t i = 0; i < saw.l.size(); ++i) {
            if (std::abs(saw.l[i] + reverse.l[i]) > 2e-4f) { negated = false; break; }
        }
        check(negated, "reverse saw is the exact negation of saw");

        const std::array<const Buffers*, 5> shapes{&sine, &triangle, &saw, &reverse, &square};
        bool allDistinct = true;
        for (size_t i = 0; i < shapes.size(); ++i) {
            for (size_t j = i + 1; j < shapes.size(); ++j) {
                if (maxAbsDifference(shapes[i]->l, shapes[j]->l) < 0.05f) allDistinct = false;
            }
        }
        check(allDistinct, "all five wavetable shapes produce distinct output");
    }

    // ------------------------------------------------------------------
    std::printf("\n[8] Noise types and transient shaping\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        auto p = baseParams();
        setPad(p, 0, kBLevel, 0.0);
        setPad(p, 0, kTLength, 100);
        setPad(p, 0, kTLevel, 1.0);
        setPad(p, 0, kTMix, 1.0);
        setPad(p, 0, kTShaping, 1.0);

        auto renderNoise = [&](int type) {
            setPad(p, 0, kTNoise, type);
            Buffers buf(4800);
            renderPad(engine, p, 0, buf);
            return meanAbsDiff(buf.l, 0, 2400);
        };

        const double white = renderNoise(kWhite);
        const double pink = renderNoise(kPink);
        const double brown = renderNoise(kBrown);
        std::printf("    hf energy white=%.5f pink=%.5f brown=%.5f\n", white, pink, brown);
        check(white > pink && pink > brown, "white is brighter than pink, pink brighter than brown");
        check(brown > 0.0, "brown noise is not silent");

        setPad(p, 0, kTNoise, kWhite);
        setPad(p, 0, kTMix, 1.0);
        setPad(p, 0, kTShaping, 0.05);
        Buffers dark(4800);
        renderPad(engine, p, 0, dark);
        setPad(p, 0, kTShaping, 0.95);
        Buffers bright(4800);
        renderPad(engine, p, 0, bright);
        std::printf("    shaping hf dark=%.5f bright=%.5f\n",
                    meanAbsDiff(dark.l), meanAbsDiff(bright.l));
        check(meanAbsDiff(bright.l) > meanAbsDiff(dark.l) * 1.5,
              "higher shaping opens the tone and adds high frequency energy");
    }

    // ------------------------------------------------------------------
    std::printf("\n[9] Per-pad fold and crush\n");
    {
        checkNear(foldWave(0.37f, 0.0f), 0.37, 1e-7, "fold 0 is a bypass");
        bool bounded = true;
        for (float x = -4.f; x <= 4.f; x += 0.01f) {
            if (std::abs(foldWave(x, 1.0f)) > 1.0001f) bounded = false;
        }
        check(bounded, "wavefolder output stays bounded to +/-1");

        int directionChanges = 0;
        float previous = foldWave(-1.f, 1.f);
        float previousDirection = 0.f;
        for (float x = -1.f; x <= 1.f; x += 0.005f) {
            const float y = foldWave(x, 1.f);
            const float direction = y - previous;
            if (previousDirection != 0.f && direction * previousDirection < 0.f) ++directionChanges;
            if (std::abs(direction) > 1e-6f) previousDirection = direction;
            previous = y;
        }
        check(directionChanges >= 2, "fold transfer curve is non-monotonic (folds back on itself)");

        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        auto p = baseParams();
        setPad(p, 0, kBShape, kSine);
        setPad(p, 0, kBPitch, 200);
        setPad(p, 0, kBSweep, 0);
        setPad(p, 0, kBDecay, 2000);
        setPad(p, 0, kBLevel, 0.7);
        setPad(p, 0, kTLength, 0);

        setPad(p, 0, kFold, 0.0);
        Buffers clean(12000);
        renderPad(engine, p, 0, clean);
        setPad(p, 0, kFold, 0.8);
        Buffers folded(12000);
        renderPad(engine, p, 0, folded);
        check(meanAbsDiff(folded.l, 1000, 11000) > meanAbsDiff(clean.l, 1000, 11000),
              "fold adds harmonic movement to the pad");

        setPad(p, 0, kFold, 0.0);
        setPad(p, 0, kCrush, 0.0);
        Buffers untouched(12000);
        renderPad(engine, p, 0, untouched);

        setPad(p, 0, kCrush, 1.0);
        Buffers crushed(12000);
        renderPad(engine, p, 0, crushed);

        std::printf("    equal neighbours clean=%d crushed=%d, distinct clean=%d crushed=%d\n",
                    equalNeighbours(untouched.l), equalNeighbours(crushed.l),
                    distinctValues(untouched.l), distinctValues(crushed.l));
        check(equalNeighbours(crushed.l) > equalNeighbours(untouched.l) + 1000,
              "crush holds samples (sample-rate decimation)");
        check(distinctValues(crushed.l) < distinctValues(untouched.l),
              "crush reduces distinct values (bit-depth reduction)");
        check(peak(crushed.l) <= 1.0001f, "crush hard clip stays within +/-1");

        auto independent = baseParams();
        setPad(independent, 0, kCrush, 1.0);
        setPad(independent, 1, kCrush, 0.0);
        setPad(independent, 0, kBDecay, 1000);
        setPad(independent, 1, kBDecay, 1000);
        setPad(independent, 0, kTLength, 0);
        setPad(independent, 1, kTLength, 0);
        Buffers pad0(6000), pad1(6000);
        renderPad(engine, independent, 0, pad0);
        renderPad(engine, independent, 1, pad1);
        check(equalNeighbours(pad0.l) > 1000 && equalNeighbours(pad1.l) < 100,
              "crush is per pad: pad 1 is decimated while pad 2 is clean");
    }

    // ------------------------------------------------------------------
    std::printf("\n[10] Hot Sauce master destruction\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        auto p = baseParams();
        setPad(p, 0, kBShape, kSine);
        setPad(p, 0, kBPitch, 110);
        setPad(p, 0, kBSweep, 0);
        setPad(p, 0, kBDecay, 2000);
        setPad(p, 0, kBLevel, 0.9);
        setPad(p, 0, kTLength, 0);

        p.setPlain(pHotSauce, 0.0);
        Buffers clean(24000);
        renderPad(engine, p, 0, clean);
        p.setPlain(pHotSauce, 1.0);
        Buffers hot(24000);
        renderPad(engine, p, 0, hot);

        std::printf("    peak clean=%.4f hot=%.4f\n", peak(clean.l), peak(hot.l));
        check(peak(hot.l) <= DrumEngine::kHotCeiling + 1e-4f, "hot sauce never exceeds its ceiling");
        check(peak(hot.l) > 0.5f, "hot sauce fills the limit (loud output)");
        check(meanAbsDiff(hot.l, 1000, 20000) > meanAbsDiff(clean.l, 1000, 20000),
              "hot sauce adds harmonic destruction");

        p.setPlain(pHotSauce, 1.0);
        engine.setAllParameters(p);
        engine.allNotesOff();
        for (int pad = 0; pad < kNumPads; ++pad) engine.triggerPad(pad, 1.0f);
        Buffers wall(4800);
        std::fill(wall.l.begin(), wall.l.end(), 0.f);
        std::fill(wall.r.begin(), wall.r.end(), 0.f);
        engine.render(wall.l.data(), wall.r.data(), static_cast<int>(wall.l.size()));
        check(peak(wall.l) <= DrumEngine::kHotCeiling + 1e-4f,
              "16 simultaneous pads stay under the ceiling");
    }

    // ------------------------------------------------------------------
    std::printf("\n[11] Parameter table\n");
    {
        check(kNumParams == 234, "parameter count is 234 (16 pads x 14 + master + hot sauce + activity + 4 trigger counters + output RMS + cat blast + meow)");
        bool valid = true;
        for (ParamID id = 0; id < kNumParams; ++id) {
            const auto& info = paramInfo(id);
            if (info.minPlain >= info.maxPlain || info.defaultPlain < info.minPlain ||
                info.defaultPlain > info.maxPlain || info.name.empty()) {
                valid = false;
            }
            const double expectedNorm = info.isDiscrete && info.numSteps > 1
                ? static_cast<double>(std::lround(0.37 * (info.numSteps - 1))) / (info.numSteps - 1)
                : 0.37;
            if (std::abs(plainToNormalized(id, normalizedToPlain(id, 0.37)) - expectedNorm) > 1e-6) {
                std::printf("    round-trip mismatch id=%u (%s)\n", id, info.name.c_str());
                valid = false;
            }
            if (formatParamValue(id, info.defaultPlain).empty()) valid = false;
        }
        check(valid, "all parameter ranges/defaults/round-trips/format strings valid");

        bool mapping = true;
        for (int pad = 0; pad < kNumPads; ++pad) {
            for (int which = 0; which < kNumPadParams; ++which) {
                const ParamID id = padParam(pad, which);
                if (paramPad(id) != pad || paramIndex(id) != which) mapping = false;
            }
        }
        check(mapping, "pad parameter index mapping round-trips");
        check(kPadBaseNote + kNumPads - 1 == 51, "pads cover MIDI notes 36..51");
    }

    // ------------------------------------------------------------------
    std::printf("\n[12] Factory kit\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        ParamValues defaults;
        int silentPads = 0;
        for (int pad = 0; pad < kNumPads; ++pad) {
            Buffers buf(12000);
            renderPad(engine, defaults, pad, buf);
            if (peak(buf.l) < 0.001f) ++silentPads;
        }
        check(silentPads == 0, "all 16 pads make sound with the factory kit");
    }

    // ------------------------------------------------------------------
    std::printf("\n[13] Pad activity mask (UI illumination)\n");
    {
        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        engine.setAllParameters(baseParams());
        check(engine.activityMask() == 0, "no activity before triggering");

        engine.triggerPad(0, 1.f);
        check(engine.activityMask() == 0x0001, "pad 1 sets bit 0");
        engine.triggerPad(15, 1.f);
        check(engine.activityMask() == 0x8001, "pad 16 sets bit 15");

        Buffers shortBuf(4800); // 100 ms
        engine.render(shortBuf.l.data(), shortBuf.r.data(), 4800);
        check(engine.activityMask() == 0x8001, "activity still lit 100 ms after the hit");

        Buffers longBuf(48000); // 1 s
        engine.render(longBuf.l.data(), longBuf.r.data(), 48000);
        check(engine.activityMask() == 0, "activity decays to zero after the illumination tail");

        // Trigger counters: every trigger increments its pad's counter even
        // when the pad is still lit, which is what restarts pad animations.
        check(engine.triggerCount(0) == 1, "pad 1 counted its first trigger");
        check(engine.triggerCount(15) == 1, "pad 16 counted its first trigger");
        check(engine.triggerCount(7) == 0, "untouched pad counter stays at zero");
        engine.triggerPad(0, 0.5f);
        check(engine.triggerCount(0) == 2, "retriggering increments the pad's trigger counter");
        engine.noteOn(kPadBaseNote + 15, 1.f);
        check(engine.triggerCount(15) == 2, "MIDI note retrigger increments the pad's counter");
        engine.noteOn(kPadBaseNote - 1, 1.f);
        check(engine.triggerCount(0) == 2, "notes outside the pad range are not counted");
    }

    // ------------------------------------------------------------------
    std::printf("\n[14] Cat Blast (MIDI 52 + global glitch/stutter)\n");
    {
        auto cleanParams = baseParams();
        setPad(cleanParams, 0, kBShape, kSine);
        setPad(cleanParams, 0, kBPitch, 220);
        setPad(cleanParams, 0, kBSweep, 0);
        setPad(cleanParams, 0, kBDecay, 1200);
        setPad(cleanParams, 0, kBLevel, 0.8);
        setPad(cleanParams, 0, kTLength, 0);
        setPad(cleanParams, 0, kTLevel, 0.0);
        setPad(cleanParams, 0, kTNoise, kWhite);
        setPad(cleanParams, 0, kFold, 0.0);
        setPad(cleanParams, 0, kCrush, 0.0);

        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        engine.setAllParameters(cleanParams);
        Buffers baseline(6000);
        engine.triggerPad(0, 1.f);
        engine.render(baseline.l.data(), baseline.r.data(), 6000);
        engine.allNotesOff();
        Buffers quiet(48000); // let the pad illumination meter decay to off
        engine.render(quiet.l.data(), quiet.r.data(), 48000);
        check(engine.activityMask() == 0, "pad illumination clears after the baseline hit");

        check(kCatBlastNote == 52, "Cat Blast is assigned to MIDI note 52");
        engine.noteOn(kCatBlastNote, 1.f);
        check(engine.catBlastTriggerCount() == 1, "note 52 triggers Cat Blast");
        check(engine.catBlastActive(), "Cat Blast becomes active");
        check(engine.activeVoiceCount() == 0, "note 52 itself plays no drum voice");
        check(engine.activityMask() == 0 && engine.triggerCount(0) == 1,
              "note 52 itself does not light or count a pad");

        engine.noteOn(kCatBlastNote, 0.f);
        check(engine.catBlastTriggerCount() == 1, "velocity-0 note 52 is ignored");
        engine.noteOn(kMeowNote + 1, 1.f);
        check(engine.catBlastTriggerCount() == 1, "notes above 53 are ignored");

        // The blast renders a bounded, glitchy burst even with no input MIDI.
        Buffers burst(24000); // 0.5 s
        engine.render(burst.l.data(), burst.r.data(), 24000);
        check(engine.catBlastActive(), "Cat Blast is still active 0.5 s in");
        check(peak(burst.l) <= 1.0001f, "Cat Blast output stays bounded within +/-1");
        check(rms(burst.l) > 0.01f, "Cat Blast makes sound without incoming MIDI");
        check(peak(burst.l) > 0.1f, "Cat Blast scheduled hits are audible");
        check(engine.activityMask() != 0, "Cat Blast scheduled hits illuminate pads");

        // Retrigger extends the burst.
        engine.noteOn(kCatBlastNote, 1.f);
        check(engine.catBlastTriggerCount() == 2, "retriggering note 52 increments its counter");
        Buffers second(48000); // 1 s
        engine.render(second.l.data(), second.r.data(), 48000);
        check(engine.catBlastActive(), "retrigger extends Cat Blast beyond the original end");
        Buffers third(60000); // 1.25 s -> 2.75 s after the first trigger
        engine.render(third.l.data(), third.r.data(), 60000);
        check(!engine.catBlastActive(), "Cat Blast ends by itself after its 2 s burst");
        check(peak(second.l) <= 1.0001f && peak(third.l) <= 1.0001f,
              "burst stays bounded through its tail");

        // After the burst the stored pad parameters are untouched: a clean
        // (noise-free) pad renders identically without re-applying parameters.
        engine.allNotesOff();
        engine.triggerPad(0, 1.f);
        Buffers afterBlast(6000);
        engine.render(afterBlast.l.data(), afterBlast.r.data(), 6000);

        auto reference = std::make_unique<DrumEngine>();
        reference->initialize(kSr);
        reference->setAllParameters(cleanParams);
        Buffers expected(6000);
        reference->triggerPad(0, 1.f);
        reference->render(expected.l.data(), expected.r.data(), 6000);
        check(maxAbsDifference(expected.l, baseline.l) < 1e-6f, "clean pad baseline is deterministic");
        check(maxAbsDifference(expected.l, afterBlast.l) < 1e-6f,
              "Cat Blast does not alter stored pad/transient parameters");
        check(peak(afterBlast.l) > 0.05f, "normal pad playback returns after Cat Blast");

        // Cat Blast generates transient material even for a pad with both its
        // body and transient levels at zero, and pushes it up in frequency.
        auto silentEngine = std::make_unique<DrumEngine>();
        silentEngine->initialize(kSr);
        auto silentParams = baseParams();
        setPad(silentParams, 0, kBLevel, 0.0);
        setPad(silentParams, 0, kTLength, 0);
        setPad(silentParams, 0, kTLevel, 0.0);
        setPad(silentParams, 0, kTNoise, kWhite);
        silentEngine->setAllParameters(silentParams);
        Buffers silent(2400);
        silentEngine->triggerPad(0, 1.f);
        silentEngine->render(silent.l.data(), silent.r.data(), 2400);
        check(peak(silent.l) < 1e-7f, "silent pad stays silent normally");

        silentEngine->allNotesOff();
        silentEngine->triggerCatBlast();
        silentEngine->triggerPad(0, 1.f);
        Buffers blasted(2400);
        silentEngine->render(blasted.l.data(), blasted.r.data(), 2400);
        check(rms(blasted.l) > 0.01f, "Cat Blast creates transient material for a silent pad");
        check(signChanges(blasted.l, 0, 2400) > 80,
              "Cat Blast transient is pitched/filtered up (dense zero crossings)");
    }

    // ------------------------------------------------------------------
    std::printf("\n[15] Meow (MIDI 53 + animated cat pads synth meow)\n");
    {
        auto makeSilentParams = []() {
            auto p = baseParams();
            for (int pad = 0; pad < kNumPads; ++pad) {
                setPad(p, pad, kBLevel, 0.0);
                setPad(p, pad, kTLength, 0);
                setPad(p, pad, kTLevel, 0.0);
                setPad(p, pad, kFold, 0.0);
                setPad(p, pad, kCrush, 0.0);
            }
            return p;
        };

        {
            auto silentStorage = std::make_unique<DrumEngine>();
            silentStorage->initialize(kSr);
            silentStorage->setAllParameters(makeSilentParams());
            Buffers silentNorm(2400);
            silentStorage->triggerPad(2, 1.f);
            silentStorage->render(silentNorm.l.data(), silentNorm.r.data(), 2400);
            check(peak(silentNorm.l) < 1e-7f,
                  "animated pad with silent parameters renders silence");
        }

        auto engineStorage = std::make_unique<DrumEngine>();
        DrumEngine& engine = *engineStorage;
        engine.initialize(kSr);
        engine.setAllParameters(makeSilentParams());

        check(kMeowNote == 53, "Meow is assigned to MIDI note 53");
        engine.noteOn(kMeowNote, 1.f);
        check(engine.meowTriggerCount() == 1, "note 53 triggers Meow");
        check(engine.meowActive(), "Meow sequence becomes active");
        check(engine.activeVoiceCount() == 0, "note 53 itself plays no voice yet");
        check(engine.activityMask() == 0, "note 53 itself does not light a pad before rendering");
        check(engine.catBlastTriggerCount() == 0, "note 53 does not trigger Cat Blast");
        engine.noteOn(kMeowNote, 0.f);
        check(engine.meowTriggerCount() == 1, "velocity-0 note 53 is ignored");
        engine.noteOn(kMeowNote + 1, 1.f);
        check(engine.meowTriggerCount() == 1, "notes above 53 are ignored");
        engine.noteOn(kMeowNote, 1.f); // clean retrigger: exactly one sequence pending
        check(engine.meowTriggerCount() == 2, "retriggering note 53 increments its counter");

        const float basePitch = engine.lastMeowBasePitch();
        check(basePitch >= 350.0f && basePitch <= 600.0f,
              "random meow base pitch starts within 350..600 Hz");

        // Render the whole staggered burst: each cat now meows ~2x longer
        // (1.3..1.8 s, staggered 90 ms => the sequence lasts ~1.7..2.2 s).
        Buffers seqEarly(48000); // 1.0 s
        engine.render(seqEarly.l.data(), seqEarly.r.data(), 48000);
        check(engine.meowActive(), "longer meow sequence is still active after 1.0 s");

        Buffers seqLate(72000); // 1.5 s more (2.5 s total)
        engine.render(seqLate.l.data(), seqLate.r.data(), 72000);
        check(!engine.meowActive(), "Meow sequence ends on its own within 2.5 s");
        check(engine.activeVoiceCount() == 0, "all meow voices released after the sequence");
        Buffers seq(120000);
        std::copy(seqEarly.l.begin(), seqEarly.l.end(), seq.l.begin());
        std::copy(seqLate.l.begin(), seqLate.l.end(), seq.l.begin() + 48000);
        for (int pad = 0; pad < kNumPads; ++pad) {
            const bool animated = pad == 2 || pad == 5 || pad == 8 || pad == 11 || pad == 14;
            if (animated) {
                check(engine.triggerCount(pad) == 1, "animated pad " + std::to_string(pad + 1) + " triggered once");
            } else {
                check(engine.triggerCount(pad) == 0, "non-animated pad " + std::to_string(pad + 1) + " untouched");
            }
        }
        std::printf("    meow sequence peak = %.4f\n", peak(seq.l));
        check(peak(seq.l) <= 1.0001f, "Meow output stays bounded within +/-1");
        check(peak(seq.l) > 0.05f, "Meow is audible even with silent stored pad parameters");
        check(rms(seq.l, 2400, 48000) > 0.005f, "Meow sequence carries sustained sound");
        check(rms(seq.l, 0, 2400) > 1e-4f, "first meow cat starts immediately");

        // Staggered onset: energy arrives in successive ~90 ms steps. Compare the
        // first 60 ms with a window after all five cats have entered (~0.5 s).
        const float earlyRms = rms(seq.l, 0, 2880);
        const float fullRms = rms(seq.l, 24000, 28800);
        check(fullRms > earlyRms, "staggered cats build up over time");

        // Base pitch randomization covers both registers across bursts.
        float minPitch = 10000.f, maxPitch = 0.f;
        bool pitchesInRange = true;
        for (int i = 0; i < 48; ++i) {
            engine.triggerMeow();
            const float f = engine.lastMeowBasePitch();
            minPitch = std::min(minPitch, f);
            maxPitch = std::max(maxPitch, f);
            if (f < 350.0f || f > 600.0f) pitchesInRange = false;
        }
        check(pitchesInRange, "every randomized meow base pitch stays in 350..600 Hz");
        check(minPitch < 430.0f && maxPitch > 520.0f,
              "randomized base pitch sweeps lower and higher registers");

        // Retriggering mid-sequence restarts the stagger from the first cat.
        engine.allNotesOff();
        auto retrig = std::make_unique<DrumEngine>();
        retrig->initialize(kSr);
        retrig->setAllParameters(makeSilentParams());
        retrig->triggerMeow();
        Buffers part(9600); // 0.2 s: cats at 0, 90 and 180 ms have started
        retrig->render(part.l.data(), part.r.data(), 9600);
        int started = 0;
        for (int pad = 0; pad < kNumPads; ++pad) started += retrig->triggerCount(pad) > 0 ? 1 : 0;
        check(started == 3, "0.2 s into the stagger three cats have fired");
        check(retrig->meowActive(), "Meow is still active mid-sequence");
        retrig->triggerMeow();
        Buffers restart(9600);
        retrig->render(restart.l.data(), restart.r.data(), 9600);
        check(retrig->meowActive(), "retriggering Meow restarts the sequence");
        int totalTriggers = 0;
        for (int pad = 0; pad < kNumPads; ++pad) totalTriggers += retrig->triggerCount(pad);
        check(totalTriggers == 6, "retrigger replays the stagger from the first cat");
        Buffers rest(120000); // 2.5 s: restarted 1.3..1.8 s meows all finish
        retrig->render(rest.l.data(), rest.r.data(), 120000);
        check(!retrig->meowActive(), "restarted Meow sequence finishes");

        // Stored pad parameters are untouched: a deterministic pad renders the
        // same before and after a Meow burst.
        auto makeCleanParams = []() {
            auto p = baseParams();
            setPad(p, 2, kBShape, kSine);
            setPad(p, 2, kBPitch, 220);
            setPad(p, 2, kBSweep, 0);
            setPad(p, 2, kBDecay, 500);
            setPad(p, 2, kBLevel, 0.8);
            setPad(p, 2, kTLength, 15);
            setPad(p, 2, kTShape, kSine);
            setPad(p, 2, kTPitch, 1200);
            setPad(p, 2, kTMix, 0.0);
            setPad(p, 2, kTShaping, 0.4);
            setPad(p, 2, kTLevel, 0.4);
            setPad(p, 2, kFold, 0.0);
            setPad(p, 2, kCrush, 0.0);
            return p;
        };
        const auto cleanParams = makeCleanParams();
        auto reference = std::make_unique<DrumEngine>();
        reference->initialize(kSr);
        reference->setAllParameters(cleanParams);
        Buffers before(12000);
        reference->triggerPad(2, 1.f);
        reference->render(before.l.data(), before.r.data(), 12000);

        auto meowEngine = std::make_unique<DrumEngine>();
        meowEngine->initialize(kSr);
        meowEngine->setAllParameters(cleanParams);
        meowEngine->triggerMeow();
        Buffers burst(120000); // 2.5 s full sequence
        meowEngine->render(burst.l.data(), burst.r.data(), 120000);
        check(!meowEngine->meowActive(), "Meow finished before parameter check");
        Buffers after(12000);
        meowEngine->triggerPad(2, 1.f);
        meowEngine->render(after.l.data(), after.r.data(), 12000);
        check(maxAbsDifference(before.l, after.l) < 1e-6f,
              "Meow does not alter stored pad/transient parameters");
        check(peak(before.l) > 0.05f && peak(after.l) > 0.05f,
              "normal pad playback returns after Meow");

        // Pitch contour and vowel envelope on a single PadVoice: the meow
        // pitch rises toward ~30% then falls, while the envelope attacks,
        // sustains and releases.
        WavetableBank bank;
        bank.initialize(kSr);
        PadVoice voice;
        voice.params = PadParams{};
        voice.params.bodyLevel = 0.0f;
        voice.params.fold = 0.0f;
        voice.params.crush = 0.0f;
        voice.rng = 0x2468ACE1u;
        voice.startMeow(440.0f, 0.75f, 1.0f, kSr);
        std::vector<float> meow(36000, 0.f);
        for (int i = 0; i < 36000; ++i) meow[static_cast<size_t>(i)] = voice.render(bank, kSr);
        check(!voice.active && !voice.meowActive, "single PadVoice meow ends at its duration");
        auto crossings = [&](int from, int to) {
            return signChanges(meow, from, to);
        };
        const int earlyZc = crossings(1200, 2160);   // ~25-45 ms, near base pitch
        const int peakZc = crossings(11040, 12000);  // ~230-250 ms, rising peak (+4 st)
        const int lateZc = crossings(32400, 33360);  // ~675-695 ms, falling tail (-5 st)
        std::printf("    meow zero crossings early=%d peak=%d late=%d\n", earlyZc, peakZc, lateZc);
        check(peakZc > earlyZc, "meow pitch rises into the middle of the sound");
        check(peakZc > lateZc * 1.3, "meow pitch falls toward the end");
        const float attackRms = rms(meow, 0, 480);        // first 10 ms (attack)
        const float sustainRms = rms(meow, 9600, 14400);  // 200-300 ms (sustain)
        const float tailRms = rms(meow, 34560, 36000);    // last 30 ms (release)
        std::printf("    meow rms attack=%.4f sustain=%.4f tail=%.4f\n",
                    attackRms, sustainRms, tailRms);
        check(sustainRms > attackRms * 1.5f, "meow envelope has a soft attack");
        check(sustainRms > tailRms * 3.0f, "meow envelope releases over the tail");
        check(peak(meow) <= 0.35f, "single meow voice stays within its gain budget");
        check(signChanges(meow, 0, 36000) > 250, "meow is a pitched tonal sound");
    }

    std::printf("\n%s (%d failures)\n", gFailures ? "TESTS FAILED" : "ALL TESTS PASSED", gFailures);
    return gFailures ? 1 : 0;
}
