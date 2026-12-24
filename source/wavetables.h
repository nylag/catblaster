#pragma once

#include "parameters.h"

#include <array>
#include <algorithm>
#include <cmath>

namespace catblaster {

constexpr int kTableSize = 2048;
constexpr int kTableMask = kTableSize - 1;
constexpr int kNumMips = 8;
constexpr int kBaseHarmonics = 256;

// Band-limited wavetable bank for the five drum shapes (sine, triangle, saw,
// reverse saw, square). Every shape starts at a zero crossing rising, and has
// kNumMips octave-spaced harmonic budgets so high-pitched drums stay clean.
class WavetableBank {
public:
    void initialize(float sampleRate);
    bool isReady() const { return ready_; }

    // Linear-interpolated read of one shape at one mip level. Phase wraps.
    float shapeAt(int shape, int mip, float phase) const;

    // Mip levels that bracket the given frequency, and the crossfade weight.
    void mipForFrequency(float freq, int& m1, int& m2, float& blend) const;

    // Convenience: mip-selected, interpolated sample for a frequency.
    float sample(int shape, float phase, float freq) const;

private:
    using MipTable = std::array<float, kTableSize>;
    using ShapeTables = std::array<MipTable, kNumMips>;

    std::array<ShapeTables, kNumShapes> tables_{};
    float sampleRate_ = 48000.0f;
    bool ready_ = false;
};

} // namespace catblaster
