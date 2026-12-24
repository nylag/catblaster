#pragma once

#include "parameters.h"

#include "pluginterfaces/base/ibstream.h"

#include <array>
#include <cstdint>

namespace catblaster {

constexpr int32_t kStateMagic = 0x42424C52; // 'BBLR'
constexpr int32_t kStateVersion = 1;

using NormalizedParams = std::array<double, kNumParams>;

inline NormalizedParams defaultNormalizedParams() {
    NormalizedParams out{};
    ParamValues defaults;
    for (ParamID id = 0; id < kNumParams; ++id) {
        out[id] = defaults.normalized(id);
    }
    return out;
}

inline Steinberg::tresult writeParamState(Steinberg::IBStream* stream, const NormalizedParams& params) {
    using namespace Steinberg;
    int32_t magic = kStateMagic;
    int32_t version = kStateVersion;
    int32_t count = static_cast<int32_t>(kNumParams);
    if (stream->write(&magic, sizeof(magic)) != kResultTrue) return kResultFalse;
    if (stream->write(&version, sizeof(version)) != kResultTrue) return kResultFalse;
    if (stream->write(&count, sizeof(count)) != kResultTrue) return kResultFalse;
    for (ParamID id = 0; id < kNumParams; ++id) {
        // Read-only UI feedback (pad illumination + trigger counters) is
        // runtime state and is never persisted.
        float value = id >= pPadActivity ? 0.f : static_cast<float>(params[id]);
        if (stream->write(&value, sizeof(value)) != kResultTrue) return kResultFalse;
    }
    return kResultTrue;
}

inline Steinberg::tresult readParamState(Steinberg::IBStream* stream, NormalizedParams& params) {
    using namespace Steinberg;
    int32_t magic = 0;
    int32_t version = 0;
    int32_t count = 0;
    if (stream->read(&magic, sizeof(magic)) != kResultTrue || magic != kStateMagic) return kResultFalse;
    if (stream->read(&version, sizeof(version)) != kResultTrue || version != kStateVersion) return kResultFalse;
    if (stream->read(&count, sizeof(count)) != kResultTrue || count < 0) return kResultFalse;

    params = defaultNormalizedParams();
    const int32_t readable = count < static_cast<int32_t>(kNumParams) ? count : static_cast<int32_t>(kNumParams);
    for (int32_t i = 0; i < readable; ++i) {
        float value = 0.f;
        if (stream->read(&value, sizeof(value)) != kResultTrue) return kResultFalse;
        if (static_cast<ParamID>(i) < pPadActivity) {
            params[static_cast<size_t>(i)] = std::clamp(static_cast<double>(value), 0.0, 1.0);
        }
    }
    return kResultTrue;
}

} // namespace catblaster
