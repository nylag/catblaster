#include "controller.h"
#include "pluginids.h"
#include "processor.h"

#include "public.sdk/source/main/pluginfactory.h"

#define stringPluginName "CatBlaster"
#define stringCompanyName "CatBlaster Audio"
#define stringCompanyWeb "https://github.com/steinbergmedia/vst3sdk"
#define stringCompanyEmail "mailto:developer@example.com"
#define FULL_VERSION_STR "1.0.0"

BEGIN_FACTORY_DEF(stringCompanyName, stringCompanyWeb, stringCompanyEmail)

DEF_CLASS2(INLINE_UID_FROM_FUID(Steinberg::Vst::CatBlasterProcessorUID),
           Steinberg::PClassInfo::kManyInstances,
           kVstAudioEffectClass,
           stringPluginName,
           Steinberg::Vst::kDistributable,
           CatBlasterCategory,
           FULL_VERSION_STR,
           kVstVersionString,
           Steinberg::Vst::CatBlasterProcessor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(Steinberg::Vst::CatBlasterControllerUID),
           Steinberg::PClassInfo::kManyInstances,
           kVstComponentControllerClass,
           stringPluginName " Controller",
           0,
           "",
           FULL_VERSION_STR,
           kVstVersionString,
           Steinberg::Vst::CatBlasterController::createInstance)

END_FACTORY
