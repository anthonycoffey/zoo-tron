# tools

Offline programs for the Zoo-Tron DSP core. The engine in
[`Source/dsp/`](../Source/dsp) is header-only and includes nothing from JUCE, so
everything here builds with CMake and any C++20 compiler — no plugin build and
no JUCE download.

| File | What it is |
|---|---|
| [`engine_test.cpp`](engine_test.cpp) | behavioural test suite: seven checks, exits nonzero if any fails |
| [`render.cpp`](render.cpp) | renders a phrase through the engine to a WAV, for voicing by ear |
| [`analyze.cpp`](analyze.cpp) | level, brightness and sweep-depth readout of WAV files |
| [`wav.h`](wav.h) | minimal WAV reader/writer shared by `render` and `analyze` |
| [`run-tests.sh`](run-tests.sh) | builds everything here and runs the tests, in one command |
| [`CMakeLists.txt`](CMakeLists.txt) | the three targets and their CTest registrations |

## Run the tests

From the repo root:

```sh
tools/run-tests.sh
```

This configures `tools/` as a standalone CMake project in `build-tools/`
(git-ignored), builds all three programs, and runs three tests under CTest:

| Test | Passes when |
|---|---|
| `engine_test` | all thirteen DSP checks pass — they're listed in the [main README](../README.md#tests) |
| `render_smoke` | `render` synthesizes its built-in riff and writes it to a WAV |
| `analyze_smoke` | `analyze` reads that WAV back |

CTest reports one line per test. Add `-V` to see each test's full output — for
`engine_test`, the measured values behind every check, such as the
filter's gain at each sample rate:

```sh
tools/run-tests.sh -V
```

Other arguments go straight to `ctest` — `tools/run-tests.sh -R engine_test`
runs only the suite. Set `ZT_TOOLS_BUILD_DIR` to build somewhere other than
`build-tools/`.

## Other ways to build

**Inside the plugin build tree.** The top-level `CMakeLists.txt` adds this
directory with `EXCLUDE_FROM_ALL`, so the targets exist there but a plain
`cmake --build build` skips them. Ask for them by name, then run CTest. The
binaries land in `build/tools/`.

```sh
cmake --build build --target engine_test render analyze
ctest --test-dir build --output-on-failure
```

**With just a compiler**, from the repo root:

```sh
mkdir -p build
c++ -std=c++20 -O2 -I Source tools/engine_test.cpp -o build/engine_test
c++ -std=c++20 -O2 -I Source tools/render.cpp      -o build/render
c++ -std=c++20 -O2           tools/analyze.cpp     -o build/analyze
```

## Auditioning with render and analyze

`render` runs a mono phrase through the engine and writes a 32-bit float WAV at
48 kHz. With no `--in` it synthesizes a seven-second funk riff — Karplus-Strong
plucks with accents and ghost notes. `analyze` then puts numbers on what you
hear:

```sh
mkdir -p auditions
build-tools/render auditions/funk.wav --range hi --mode bp --dir up --gain 5.5 --peak 6
build-tools/render auditions/bass.wav --range lo --in my-bass-di.wav
build-tools/analyze auditions/*.wav
```

| `render` flag | Values | Default |
|---|---|---|
| `--range` | `lo`, `hi` | `hi` |
| `--mode` | `lp`, `bp`, `hp` | `bp` |
| `--dir` | `up`, `down` | `up` |
| `--gain` | input preamp gain, 0–10 | `4.0` |
| `--peak` | resonance, 0–10 | `6` |
| `--out` | output trim, dB | `0` |
| `--mix` | wet signal, 0–100 % | `100` |
| `--in` | WAV to process — 16/24/32-bit PCM or 32-bit float, downmixed to mono | built-in riff |

`render` drives the bare engine. Attack, Release, Drive and Contour stay at the
engine's defaults, and there's no oversampling, LFO or Width. It doesn't
resample either, so give `--in` a 48 kHz file.

| `analyze` column | Meaning |
|---|---|
| `peak`, `rms` | level |
| `bright_dB` | high/low energy balance around an 800 Hz split — higher is brighter |
| `sweep_dB` | how far that balance moves across 50 ms windows — the sweep depth |

`auditions/` is git-ignored, so renders stay local.
