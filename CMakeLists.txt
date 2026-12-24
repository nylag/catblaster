cmake_minimum_required(VERSION 3.25.0)

project(catblaster
    VERSION 1.0.0
    DESCRIPTION "CatBlaster - 16-pad drum synthesizer"
    LANGUAGES C CXX
)

set(SMTG_ENABLE_VST3_PLUGIN_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VST3_HOSTING_EXAMPLES ON CACHE BOOL "" FORCE)
set(SMTG_ENABLE_VSTGUI_SUPPORT ON CACHE BOOL "" FORCE)
set(SMTG_CREATE_PLUGIN_LINK OFF CACHE BOOL "" FORCE)
set(SMTG_CREATE_MODULE_INFO ON CACHE BOOL "" FORCE)
set(SMTG_RUN_VST_VALIDATOR OFF CACHE BOOL "" FORCE)

# Path to a local Steinberg VST3 SDK checkout. The SDK is not vendored in this
# repository; by default it is expected next to this folder as ../external/vst3sdk.
set(VST3SDK_PATH "${CMAKE_CURRENT_SOURCE_DIR}/../external/vst3sdk"
    CACHE PATH "Path to the Steinberg VST3 SDK checkout (with VSTGUI)")
if(NOT EXISTS "${VST3SDK_PATH}/CMakeLists.txt")
    message(FATAL_ERROR
        "VST3SDK_PATH does not point to a VST3 SDK checkout: ${VST3SDK_PATH}\n"
        "Pass -DVST3SDK_PATH=<path to vst3sdk> when configuring.")
endif()
get_filename_component(VST3SDK_DIR "${VST3SDK_PATH}" ABSOLUTE)

add_subdirectory("${VST3SDK_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/vst3sdk")

set(core_sources
    source/parameters.h
    source/wavetables.h
    source/wavetables.cpp
    source/engine.h
    source/engine.cpp
)

set(plugin_sources
    ${core_sources}
    source/pluginids.h
    source/state.h
    source/processor.h
    source/processor.cpp
    source/controller.h
    source/controller.cpp
    source/editor.h
    source/editor.cpp
    source/entry.cpp
    ${VST3SDK_DIR}/public.sdk/source/main/moduleinit.cpp
)

if(SMTG_WIN)
    list(APPEND plugin_sources ${VST3SDK_DIR}/public.sdk/source/main/dllmain.cpp)
elseif(SMTG_MAC)
    list(APPEND plugin_sources ${VST3SDK_DIR}/public.sdk/source/main/macmain.cpp)
elseif(SMTG_LINUX)
    list(APPEND plugin_sources ${VST3SDK_DIR}/public.sdk/source/main/linuxmain.cpp)
endif()

smtg_add_vst3plugin(catblaster PACKAGE_NAME "CatBlaster" SOURCES_LIST ${plugin_sources})
smtg_target_configure_version_file(catblaster)

# Pad-face artwork (see tools/convert_pad_assets.ps1) and the Hot Sauce bottle
# stages. Packaged into Contents/Resources/<file> so the editor loads them via
# CResourceDescription.
smtg_target_add_plugin_resources(catblaster
    RESOURCES
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_blac_cat.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_cathi.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_cat_kitty.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_catlook.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_catstare.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/face_kitten.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/000.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/001.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/002.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/003.png
        ${CMAKE_CURRENT_SOURCE_DIR}/resources/004.png
)

target_compile_features(catblaster PRIVATE cxx_std_17)
target_include_directories(catblaster PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/source")
target_link_libraries(catblaster PRIVATE sdk vstgui_support)

if(SMTG_WIN)
    target_compile_definitions(catblaster PRIVATE NOMINMAX _USE_MATH_DEFINES)
endif()

# Standalone DSP verification executable (no VST3 SDK dependency)
add_executable(catblaster_tests tests/engine_tests.cpp ${core_sources})
target_compile_features(catblaster_tests PRIVATE cxx_std_17)
target_include_directories(catblaster_tests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/source")

# Processor-to-editor pad feedback verification (uses VST3 hosting helpers)
add_executable(catblaster_processor_tests
    tests/processor_tests.cpp
    source/processor.cpp
    source/engine.cpp
    source/wavetables.cpp
)
target_compile_features(catblaster_processor_tests PRIVATE cxx_std_17)
target_include_directories(catblaster_processor_tests PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/source"
    "${VST3SDK_DIR}"
)
target_link_libraries(catblaster_processor_tests PRIVATE sdk sdk_hosting)
if(SMTG_WIN)
    target_compile_definitions(catblaster_processor_tests PRIVATE NOMINMAX _USE_MATH_DEFINES)
endif()
