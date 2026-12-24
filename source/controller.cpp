#include "controller.h"
#include "editor.h"
#include "pluginids.h"

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

namespace Steinberg {
namespace Vst {

using namespace catblaster;

namespace {
constexpr UnitID kUnitBody = 1;
constexpr UnitID kUnitTransient = 2;
constexpr UnitID kUnitPadFx = 3;
constexpr UnitID kUnitMaster = 4;

UnitID groupToUnitId(const std::string& group) {
    if (group == "Body") return kUnitBody;
    if (group == "Transient") return kUnitTransient;
    if (group == "Pad FX") return kUnitPadFx;
    return kUnitMaster;
}

const char* unitName(UnitID id) {
    switch (id) {
        case kUnitBody: return "Body";
        case kUnitTransient: return "Transient";
        case kUnitPadFx: return "Pad FX";
        default: return "Master";
    }
}

const char* unitForParam(ParamUnit unit) {
    switch (unit) {
        case kUnitPercent: return "%";
        case kUnitSemitones: return "st";
        case kUnitMilliseconds: return "ms";
        case kUnitHertz: return "Hz";
        default: return "";
    }
}

std::string trim(std::string s) {
    auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
} // namespace

tresult PLUGIN_API CatBlasterController::initialize(FUnknown* context) {
    tresult result = EditControllerEx1::initialize(context);
    if (result != kResultTrue) return result;

    UnitInfo root{};
    root.id = kRootUnitId;
    root.parentUnitId = kNoParentUnitId;
    UString(root.name, USTRINGSIZE(root.name)).assign(USTRING("CatBlaster"));
    addUnit(new Unit(root));

    constexpr UnitID unitIds[] = {kUnitBody, kUnitTransient, kUnitPadFx, kUnitMaster};
    for (UnitID uid : unitIds) {
        UnitInfo info{};
        info.id = uid;
        info.parentUnitId = kRootUnitId;
        UString(info.name, USTRINGSIZE(info.name)).assign(USTRING(unitName(uid)));
        addUnit(new Unit(info));
    }

    for (ParamID id = 0; id < kNumParams; ++id) {
        const auto& info = paramInfo(id);
        Parameter* param = new Parameter();
        ParameterInfo& pinfo = param->getInfo();
        UString(pinfo.title, USTRINGSIZE(pinfo.title)).assign(USTRING(info.name.c_str()));
        UString(pinfo.shortTitle, USTRINGSIZE(pinfo.shortTitle)).assign(USTRING(info.shortName.c_str()));
        UString(pinfo.units, USTRINGSIZE(pinfo.units)).assign(USTRING(unitForParam(info.unit)));
        pinfo.id = id;
        pinfo.unitId = groupToUnitId(info.group);
        pinfo.flags = id >= pPadActivity
            ? static_cast<uint32> (ParameterInfo::kIsReadOnly | ParameterInfo::kIsHidden)
            : static_cast<uint32> (ParameterInfo::kCanAutomate);
        pinfo.defaultNormalizedValue = plainToNormalized(id, info.defaultPlain);
        pinfo.stepCount = info.isDiscrete
            ? static_cast<int32>((info.numSteps > 1 ? info.numSteps - 1
                                                   : static_cast<int>(info.maxPlain - info.minPlain)))
            : kStepCountContinuous;
        param->setNormalized(pinfo.defaultNormalizedValue);
        parameters.addParameter(param);
    }

    return kResultTrue;
}

tresult PLUGIN_API CatBlasterController::terminate() {
    return EditControllerEx1::terminate();
}

NormalizedParams CatBlasterController::currentNormalized() {
    NormalizedParams out{};
    for (ParamID id = 0; id < kNumParams; ++id) {
        out[static_cast<size_t>(id)] = getParamNormalized(id);
    }
    return out;
}

tresult PLUGIN_API CatBlasterController::setComponentState(IBStream* state) {
    NormalizedParams loaded;
    tresult result = readParamState(state, loaded);
    if (result != kResultTrue) return result;
    for (ParamID id = 0; id < kNumParams; ++id) {
        setParamNormalized(id, loaded[static_cast<size_t>(id)]);
    }
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterController::getState(IBStream* state) {
    return writeParamState(state, currentNormalized());
}

tresult PLUGIN_API CatBlasterController::setState(IBStream* state) {
    NormalizedParams loaded;
    tresult result = readParamState(state, loaded);
    if (result != kResultTrue) return result;
    for (ParamID id = 0; id < kNumParams; ++id) {
        setParamNormalized(id, loaded[static_cast<size_t>(id)]);
    }
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterController::getParamStringByValue(ParamID tag, ParamValue valueNormalized,
                                                              String128 string) {
    if (tag >= kNumParams) return kInvalidArgument;
    const std::string text = formatParamValue(tag, normalizedToPlain(tag, valueNormalized));
    UString(string, 128).fromAscii(text.c_str());
    return kResultTrue;
}

tresult PLUGIN_API CatBlasterController::getParamValueByString(ParamID tag, TChar* string,
                                                              ParamValue& valueNormalized) {
    if (tag >= kNumParams) return kInvalidArgument;

    UString wrapper(string, -1);
    char ascii[128] = {};
    wrapper.toAscii(ascii, static_cast<int32>(sizeof(ascii)));
    std::string text = trim(std::string(ascii));
    const std::string lowered = lower(text);
    const auto& info = paramInfo(tag);

    if (info.unit == kUnitEnum && isPadParam(tag)) {
        const int which = paramIndex(tag);
        if (which == kBShape || which == kTShape) {
            for (int i = 0; i < kNumShapes; ++i) {
                if (lowered == lower(shapeName(i))) {
                    valueNormalized = plainToNormalized(tag, static_cast<double>(i));
                    return kResultTrue;
                }
            }
        }
        if (which == kTNoise) {
            for (int i = 0; i < kNumNoiseTypes; ++i) {
                if (lowered == lower(noiseName(i))) {
                    valueNormalized = plainToNormalized(tag, static_cast<double>(i));
                    return kResultTrue;
                }
            }
        }
    }

    char* end = nullptr;
    double value = std::strtod(text.c_str(), &end);
    if (end == text.c_str()) return kResultFalse;
    const std::string suffix = lower(trim(end));
    if (suffix == "khz") value *= 1000.0;
    if (info.unit == kUnitPercent) value /= 100.0;
    valueNormalized = plainToNormalized(tag, value);
    return kResultTrue;
}

IPlugView* PLUGIN_API CatBlasterController::createView(FIDString name) {
    if (name && std::strcmp(name, ViewType::kEditor) == 0) {
        return new CatBlasterEditor(this);
    }
    return nullptr;
}

tresult PLUGIN_API CatBlasterController::getMidiControllerAssignment(int32 busIndex, int16 /*channel*/,
                                                                    CtrlNumber midiControllerNumber,
                                                                    ParamID& tag) {
    if (busIndex != 0) return kResultFalse;
    if (midiControllerNumber == kCtrlModWheel) {
        tag = pHotSauce;
        return kResultTrue;
    }
    return kResultFalse;
}

} // namespace Vst
} // namespace Steinberg
