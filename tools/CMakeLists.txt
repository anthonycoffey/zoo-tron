# Offline tools for the Zoo-Tron DSP core. The headers in Source/dsp include
# nothing from JUCE, so everything here builds with a plain C++20 compiler.
#
#   engine_test   behavioural test suite; exits nonzero if any check fails
#   render        renders a phrase through the engine to a WAV, for listening
#   analyze       level / brightness / sweep-depth readout of WAV files
#
# Used two ways (see tools/README.md):
#   - on its own, with no JUCE download: tools/run-tests.sh
#     (which configures this directory directly: cmake -S tools -B build-tools)
#   - inside the plugin build, via add_subdirectory() in the top-level
#     CMakeLists.txt, where the targets are built only when asked for.

cmake_minimum_required(VERSION 3.22)

if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(ZooTronTools LANGUAGES CXX)
    if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
    endif()
    enable_testing()
endif()

cmake_path(GET CMAKE_CURRENT_SOURCE_DIR PARENT_PATH zt_repo_root)

add_executable(engine_test engine_test.cpp)
add_executable(render      render.cpp)
add_executable(analyze     analyze.cpp)

foreach(tool IN ITEMS engine_test render analyze)
    target_compile_features(${tool} PRIVATE cxx_std_20)
endforeach()

# engine_test and render include "dsp/MuTronEngine.h"; analyze needs only wav.h.
target_include_directories(engine_test PRIVATE "${zt_repo_root}/Source")
target_include_directories(render      PRIVATE "${zt_repo_root}/Source")

# --- Tests (ctest) -----------------------------------------------------------
add_test(NAME engine_test COMMAND engine_test)

# Smoke test for the audition tools: render the built-in riff, then read it
# back. analyze exits 0 even when it can't read a file, so match its message.
add_test(NAME render_smoke  COMMAND render  "${CMAKE_CURRENT_BINARY_DIR}/smoke.wav")
add_test(NAME analyze_smoke COMMAND analyze "${CMAKE_CURRENT_BINARY_DIR}/smoke.wav")
set_tests_properties(render_smoke  PROPERTIES FIXTURES_SETUP    smoke_wav)
set_tests_properties(analyze_smoke PROPERTIES FIXTURES_REQUIRED smoke_wav
                                              FAIL_REGULAR_EXPRESSION "cannot read")
