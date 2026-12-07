#!/usr/bin/env bash
# Build and run the Zoo-Tron offline tests with just CMake and a C++20 compiler.
# tools/ is configured as its own small project, so there's no JUCE download
# and no plugin build. Runs the seven-check DSP suite (engine_test) plus a
# render -> analyze smoke test.
#
#   tools/run-tests.sh         # one line per test
#   tools/run-tests.sh -V      # every test's full output
#
# Any arguments are passed to ctest (e.g. -R engine_test). The build tree is
# build-tools/ at the repo root; set ZT_TOOLS_BUILD_DIR to put it elsewhere.
set -euo pipefail

repo_root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build_dir="${ZT_TOOLS_BUILD_DIR:-$repo_root/build-tools}"

cmake -S "$repo_root/tools" -B "$build_dir" -DCMAKE_BUILD_TYPE=Release
cmake --build "$build_dir" --config Release --parallel
ctest --test-dir "$build_dir" --build-config Release --output-on-failure "$@"
