#include "wavetables.h"

#include <cmath>

namespace catblaster {

namespace {

double harmonicAmplitude(int shape, int n) {
    switch (shape) {
        case kSine:
            return n == 1 ? 1.0 : 0.0;
        case kTriangle:
            if (n % 2 == 0) return 0.0;
            return ((n / 2) % 2 == 0 ? 1.0 : -1.0) / (static_cast<double>(n) * n);
        case kSaw:
            return 1.0 / n;
        case kReverseSaw:
            return -1.0 / n;
        case kSquare:
            return (n % 2 == 1) ? 1.0 / n : 0.0;
        default:
            return 0.0;
    }
}

} // namespace

void WavetableBank::initialize(float sampleRate) {
    sampleRate_ = sampleRate;

    constexpr double twoPi = 6.283185307179586476925286766559;

    for (int shape = 0; shape < kNumShapes; ++shape) {
        for (int mip = 0; mip < kNumMips; ++mip) {
            const int maxHarmonics = std::max(1, kBaseHarmonics >> mip);
            auto& table = tables_[static_cast<size_t>(shape)][static_cast<size_t>(mip)];

            double peak = 0.0;
            for (int i = 0; i < kTableSize; ++i) {
                const double theta = twoPi * static_cast<double>(i) / kTableSize;
                const double s = std::sin(theta);
                const double c = std::cos(theta);

                // Recurrence for sin(n*theta) / cos(n*theta) avoids a sin() per harmonic.
                double sn = 0.0;
                double cn = 1.0;
                double sum = 0.0;
                for (int n = 1; n <= maxHarmonics; ++n) {
                    const double nextSn = sn * c + cn * s;
                    const double nextCn = cn * c - sn * s;
                    sn = nextSn;
                    cn = nextCn;
                    const double amp = harmonicAmplitude(shape, n);
                    if (amp != 0.0) sum += amp * sn;
                }

                table[static_cast<size_t>(i)] = static_cast<float>(sum);
                peak = std::max(peak, std::abs(sum));
            }

            if (peak > 1e-12) {
                const auto scale = static_cast<float>(1.0 / peak);
                for (auto& value : table) value *= scale;
            }
        }
    }

    ready_ = true;
}

float WavetableBank::shapeAt(int shape, int mip, float phase) const {
    const auto& table =
        tables_[static_cast<size_t>(std::clamp(shape, 0, kNumShapes - 1))]
               [static_cast<size_t>(std::clamp(mip, 0, kNumMips - 1))];

    phase -= std::floor(phase);
    const float pos = phase * static_cast<float>(kTableSize);
    const int i0 = static_cast<int>(pos) & kTableMask;
    const int i1 = (i0 + 1) & kTableMask;
    const float frac = pos - std::floor(pos);
    return table[static_cast<size_t>(i0)] +
           (table[static_cast<size_t>(i1)] - table[static_cast<size_t>(i0)]) * frac;
}

void WavetableBank::mipForFrequency(float freq, int& m1, int& m2, float& blend) const {
    freq = std::max(1.0f, freq);
    // Harmonics that fit below the Nyquist guard for this frequency.
    const float budget = sampleRate_ * 0.45f / freq;
    const float wanted = static_cast<float>(kBaseHarmonics) / std::max(budget, 1.0f);
    const float m = std::clamp(std::log2(std::max(wanted, 1.0f)),
                              0.0f, static_cast<float>(kNumMips - 1));
    m1 = static_cast<int>(std::floor(m));
    m2 = std::min(m1 + 1, kNumMips - 1);
    blend = m - static_cast<float>(m1);
}

float WavetableBank::sample(int shape, float phase, float freq) const {
    int m1 = 0, m2 = 0;
    float blend = 0.0f;
    mipForFrequency(freq, m1, m2, blend);
    const float a = shapeAt(shape, m1, phase);
    const float b = shapeAt(shape, m2, phase);
    return a + (b - a) * blend;
}

} // namespace catblaster
