cmake_minimum_required(VERSION 3.22)

# --- Apple build settings -----------------------------------------------------
# These have to come BEFORE project(), and the order is not cosmetic.
#
# During project(), CMake includes Platform/Darwin-Initialize.cmake, which
# declares both of these as cache entries itself: CMAKE_OSX_ARCHITECTURES from
# $ENV{CMAKE_OSX_ARCHITECTURES} (usually empty), and CMAKE_OSX_DEPLOYMENT_TARGET
# under a "NOT DEFINED" guard. A set(... CACHE ...) without FORCE is a no-op once
# the entry exists, so setting these after project() is silently ignored: the
# build falls back to the host architecture alone and the toolchain's default
# deployment target.
#
# That is what shipped in v0.1.0-rc1 and rc2 - arm64-only bundles described as
# universal, and no 11.0 floor. Setting them here inverts the order, so
# Darwin-Initialize's own non-FORCE set is the one that no-ops.
#
# Guard on CMAKE_HOST_APPLE, not APPLE: APPLE is only defined by project().
# Leaving these non-FORCE is deliberate, so -DCMAKE_OSX_ARCHITECTURES=arm64 on
# the command line still wins for a faster local build.
if(CMAKE_HOST_APPLE)
    set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "Minimum macOS version")
    # Universal (Apple Silicon + Intel) by default, matching the LM-1 build.
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "Build architectures")
endif()

# Hosts cache plugins by this version, so bump it whenever the parameters or the
# panel change. Otherwise a DAW can keep showing what it scanned last time.
project(ZooTron VERSION 0.2.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Moving the block above below project() looks tidier and silently breaks the
# build, so fail at configure time instead of shipping a mislabelled binary.
# The lipo check in release.yml is the end-to-end proof; this is the tripwire.
if(APPLE)
    foreach(_zt_var CMAKE_OSX_ARCHITECTURES CMAKE_OSX_DEPLOYMENT_TARGET)
        if(NOT ${_zt_var})
            message(FATAL_ERROR
                "${_zt_var} is empty. If this build folder is from an older "
                "checkout, its saved settings are stale: re-run with "
                "cmake --fresh (3.24+), or delete the folder. Otherwise, the "
                "Apple settings block has moved below project() - see the "
                "comment at the top of this file.")
        endif()
    endforeach()
    unset(_zt_var)
    message(STATUS "macOS: arch=${CMAKE_OSX_ARCHITECTURES} "
                   "min=${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

# --- Pull JUCE in a reproducible, self-contained way --------------------------
include(FetchContent)
FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.14
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(JUCE)

# --- The plugin ---------------------------------------------------------------
juce_add_plugin(ZooTron
    PLUGIN_MANUFACTURER_CODE  Ynme               # same vendor code as LM-1
    PLUGIN_CODE               Zt3a               # unique per-plugin subtype
    FORMATS                   AU VST3 Standalone
    PRODUCT_NAME              "Zoo-Tron III"
    COMPANY_NAME              "Anthony Coffey"
    BUNDLE_ID                 com.anthonycoffey.zootron
    IS_SYNTH                  FALSE
    NEEDS_MIDI_INPUT          FALSE
    NEEDS_MIDI_OUTPUT         FALSE
    IS_MIDI_EFFECT            FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    COPY_PLUGIN_AFTER_BUILD   TRUE
    VST3_CATEGORIES           Fx Filter
    AU_MAIN_TYPE              kAudioUnitType_Effect)

juce_generate_juce_header(ZooTron)

target_sources(ZooTron PRIVATE
    Source/PluginProcessor.cpp
    Source/PluginEditor.cpp)

target_compile_definitions(ZooTron PUBLIC
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
    JUCE_DISPLAY_SPLASH_SCREEN=0
    JUCE_REPORT_APP_USAGE=0)

target_link_libraries(ZooTron
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# --- Offline tools -----------------------------------------------------------
# The DSP in Source/dsp is header-only and pulls in nothing from JUCE, so the
# test suite and audition tools in tools/ build and run on their own. Their
# targets live in tools/CMakeLists.txt; EXCLUDE_FROM_ALL keeps them out of the
# plugin build, so ask for them by name and run the tests with ctest:
#     cmake --build build --target engine_test render analyze
#     ctest --test-dir build --output-on-failure
# Or skip the JUCE download entirely with tools/run-tests.sh (tools/README.md).
enable_testing()
add_subdirectory(tools EXCLUDE_FROM_ALL)
