# Zoo-Tron III

An envelope filter modelled on the Musitronics **Mu-Tron III**, as an
AU / VST3 / Standalone plugin built with [JUCE](https://juce.com).

It models the original's analog signal chain rather than approximating it with a
generic auto-wah:

- **Input preamp** — the pedal's own Gain stage, from the 1975
  [schematic](docs/CIRCUIT.md): it drives the filter and the envelope together,
  and clips where the op-amp would.
- **Envelope detector** — the pedal's half-wave rectifier and capacitor: a
  near-instant rise, a straight-line fall, and more sensitivity in Down. An
  optional **sidechain high-pass** (Contour) stops fat low notes over-triggering.
- **Opto-isolator** — a light source and photocells that set the filter's cutoff.
  The photocell reacts fast in the light and slows down as it darkens; the source
  of the Mu-Tron's vocal, rubbery sweep.
- **State-variable filter** — from the same schematic: the pedal's own Peak range and gain, limited by
  its op-amps' supply rails, with Low Pass / Band Pass / High Pass taps.
- **ADAA drive** — antiderivative anti-aliased `tanh` saturation, 2× oversampled.

<img width="540" height="585" alt="Zoo-Tron III UI" src="https://github.com/user-attachments/assets/98286a81-6df9-4e97-8846-ef956d7e0f05" />

Prebuilt AU and VST3 builds for macOS, Windows and Linux are attached to each
[release](https://github.com/anthonycoffey/zoo-tron/releases). They are not
code-signed — see [Install](#install) for the one extra step macOS needs.

Design rationale — provenance of the architecture, the two decisions that
distinguish it from a generic auto-wah, the defaults, and the known
limitations — is in **[DESIGN-NOTES.md](DESIGN-NOTES.md)**.

## Controls

| Control | What it does |
|---|---|
| **Gain** | Input preamp, as on the pedal — louder, then dirtier, and a deeper sweep, all together |
| **Peak** | Resonance / Q (quack); approaches self-oscillation near max |
| **Contour** | Sidechain high-pass on the detector — tightens low-note response. Off at minimum, as on the pedal |
| **Attack** | How fast the photocell brightens; 8 ms is the real one |
| **Release** | How slowly the photocell darkens; 180 ms is the real one |
| **Drive** | Anti-aliased analog grit into the output stage |
| **Range** | Low or High frequency sweep band |
| **Mode** | Low Pass / Band Pass / High Pass |
| **Direction** | Up (louder = brighter) or Down (louder = darker), which is also about 9 dB more sensitive, as on the pedal |
| **Source** | What drives the sweep: Envelope, LFO, or Manual |
| **Rate** | LFO speed, 0.05–20 Hz; the same knob sets the Manual sweep position |
| **Shape** | LFO waveform: Sine / Triangle / Square / Random (sample & hold) |
| **Sync** | Snap the LFO to the nearest host-tempo division |
| **Width** | Stereo detune of the L/R cutoff (0–100% maps to ±25%) |
| **Output** | Master output trim (±24 dB) |
| **Mix** | Dry/wet blend; 100% = fully wet, as the original |

---

# Architecture

## Plugin topology

Three cooperating pieces: a real-time processor, a 60 Hz editor that only ever
*reads* lock-free snapshots, and a preset manager that keeps its selection
inside the parameter tree so it survives session save/restore.

```mermaid
flowchart TB
    HIN["Host audio in<br/>mono or stereo"]
    HAUT["Host automation<br/>+ playhead BPM"]

    subgraph proc["ZooTronAudioProcessor — audio thread"]
        direction TB
        APVTS["APVTS<br/>17 parameters"]
        PB["processBlock"]
        OSUP["processSamplesUp<br/>2x half-band IIR"]
        ENG["zt::MuTronEngine"]
        OSDN["processSamplesDown"]
        MIX["Mix / Output / Bypass"]
        PM["PresetManager<br/>15 factory + user"]
    end

    HOUT["Host audio out"]
    TEL["Lock-free telemetry<br/>3 atomics + FFT FIFO"]

    subgraph ui["Editor — 60 Hz timer"]
        direction TB
        SCOPE["FilterScope<br/>curve + playhead + spectrum"]
        LED["EnvLED"]
        KNOBS["Knobs and switches"]
        BAR["PresetBar"]
    end

    DISK[("User presets<br/>on disk")]

    HAUT --> APVTS
    HIN --> PB
    APVTS --> PB
    PB --> OSUP --> ENG --> OSDN --> MIX
    MIX --> HOUT
    MIX --> TEL
    TEL --> SCOPE
    TEL --> LED
    KNOBS --> APVTS
    BAR --> PM
    PM --> APVTS
    PM <--> DISK
```

The APVTS doubles as the session-state chunk: `getStateInformation` serializes
the whole tree, preset selection included, so a reopened session comes back
exactly as you left it.

The engine is prepared with `sampleRate * 2.0`, so **every** time constant,
LFO increment and filter prewarp inside it is computed against the oversampled
rate. Oversampler latency is reported with `setLatencySamples`, so the host's
delay compensation keeps the plugin phase-aligned.

## Inside `processBlock`

Parameters are pulled once per block; the filter itself is swept per sample.

```mermaid
flowchart TD
    A["processBlock entry<br/>ScopedNoDenormals"] --> B["Load 17 atomic params,<br/>push into engine setters"]
    B --> C{"LFO Sync engaged?"}
    C -->|"yes"| D["Snap rate to the nearest of<br/>11 beat divisions, 4 beats to 1/32,<br/>using playhead BPM"]
    C -->|"no"| E["Use LFO Rate in Hz"]
    D --> F["dryBuffer.makeCopyOf<br/>stash the dry signal"]
    E --> F
    F --> G["2x upsample"]
    G --> H["MuTronEngine::process<br/>in place, per sample"]
    H --> I["2x downsample"]
    I --> J["Per sample: dry/wet mix,<br/>output trim, bypass crossfade"]
    J --> K["Publish driver, cutoff, Q<br/>to std::atomic"]
    K --> L["Push mono output into<br/>the 2048-sample FFT FIFO"]
```

## Inside the engine

The engine splits cleanly in two: a **mono control path** that runs once per
sample and decides *where* the filter should be, and a **per-channel audio
path** that actually filters.

```mermaid
flowchart TD
    subgraph ctrl["Control path — once per sample, mono"]
        SUM["Sum the preamp outputs, divide by N"] --> DHP["Contour high-pass<br/>skipped when Off"]
        DHP --> RECT["A5 half-wave rectifier<br/>45x in Up, 129x in Down"]
        RECT --> SENS["C9 capacitor voltage<br/>0 to 6.9 V, scaled to 0..1"]
        SENS --> SRC{"Source"}
        LFO["LFO<br/>sine, triangle, square, sample and hold"] --> SRC
        MAN["Manual position"] --> SRC
        SRC --> DIR{"Direction"}
        DIR --> VAC["A6 and the opto<br/>light, then photocell lag"]
        VAC --> LAW["Cutoff<br/>1/220k + photocell, over C"]
    end

    subgraph audio["Audio path — per sample, per channel"]
        PRE["A1 preamp: Gain<br/>volts, clips at the op-amp rails"] --> SVF
        LAW --> SPREAD["Width detune<br/>L gets fc * 1+w, R gets fc * 1-w"]
        SPREAD --> COEF["computeMuTronCoeffs<br/>g = tan pi fc / fs, k = 1/Q"]
        COEF --> SVF["A2-A4 filter, in volts<br/>TPT, op-amp rails inside the loop"]
        SVF --> TAP{"Mode tap"}
        TAP --> DRIVE["ADAA tanh drive<br/>pre 1 to 7, matching makeup"]
        DRIVE --> OUTX["Write back in place"]
    end
    PRE --> SUM
```

Two details that matter:

- **The detector always runs**, even in LFO and Manual mode, so the LED and the
  scope playhead keep tracking your playing whatever is driving the sweep.
- **Coefficients are computed once per sample and shared** across channels
  unless Width is engaged — `tan()` is the expensive part, so it's hoisted out
  of the channel loop whenever the two channels agree.

## Audio thread to UI handshake

No locks, no allocation on the audio thread. Scalars go through `std::atomic`;
the spectrum goes through a single-buffer flag handshake, so the audio thread
never blocks and simply skips a frame the UI hasn't consumed yet.

```mermaid
sequenceDiagram
    autonumber
    participant AT as Audio thread
    participant SH as Shared state
    participant UI as UI thread, 60 Hz timer

    AT->>AT: filter one block
    AT->>SH: store driver, cutoff, Q as atomics
    AT->>SH: append mono output to fftFifo
    Note over AT,SH: at 2048 samples, if fftReady is false,<br/>copy fftFifo into fftLatest and set fftReady
    UI->>SH: load driver, cutoff, Q
    UI->>UI: redraw LED, response curve, playhead
    UI->>SH: fftReady.exchange false
    alt a fresh block was waiting
        UI->>UI: Hann window + 2048-point FFT, draw spectrum
    else nothing new
        UI->>UI: keep the previous spectrum
    end
```

---

The arithmetic behind each stage — preamp, detector, opto, cutoff, the
state-variable filter, op-amp clipping, ADAA drive and the output
stage — is in **[docs/DSP.md](docs/DSP.md)**.

## Parameter map

| Knob | Symbol | Maps to | Law |
|---|---|---|---|
| Gain | $A$ | preamp gain | $120\text{k}/(3.3\text{k} + R_G)$, $R_G$ = 1M to 0, reverse-log taper |
| Peak | $Q$ | SVF damping $k = 1/Q$ | $(4.7\text{k} + R_P)/9.4\text{k}$, $R_P$ = 12k to 162k, log taper |
| Contour | $f_c^{\,\text{det}}$ | detector high-pass | Off, then 30–200 Hz, skewed |
| Attack | $k_{\text{rise}}$ | photocell speed, brightening | 8 ms ÷ $A$, $A$ = 1–50 ms |
| Release | $k_{\text{fall}}$ | photocell speed, dimming | 180 ms ÷ $R$, $R$ = 20–600 ms |
| Range | $C$ | filter capacitors | 4000 pF or 1800 pF: up from 181 Hz or 402 Hz |
| Drive | pre, makeup | ADAA gain staging | $1+6d$ in, $1/(1+1.2d)$ out |
| Width | $w$ | L/R cutoff detune | $0.25 \times \text{Width}/100$ |
| Rate | — | LFO increment, or Manual position | $0.05$–20 Hz, skewed |

---

## Live display & presets

A real-time **filter scope** draws the response curve with a playhead that
sweeps along with the envelope as you play, plus a 2048-point FFT of the output
underneath it. **15 factory presets** (Bootsy, Garcia, Cosmic Slop, Higher
Ground, …) plus **user presets** saved to disk — click the readout to browse the
full list or save the current tone, or use ◀ ▶ to step through the factory
patches. A factory preset shows `*` the moment any value drifts from its
snapshot.

## Install

Each [release](https://github.com/anthonycoffey/zoo-tron/releases) carries
`Zoo-Tron-III-macOS.zip` (AU + VST3, universal), a `.pkg` installer for macOS,
and VST3 zips for Windows and Linux.

The builds are **not code-signed or notarized** — that needs a paid Apple
Developer account. Everything below works regardless; macOS just needs to be
told once that you trust the files.

**macOS, installer.** Double-clicking the `.pkg` will be blocked, so right-click
it and choose Open, or run it directly:

```sh
sudo installer -pkg Zoo-Tron-III-macOS-Installer.pkg -target /
```

It installs system-wide to `/Library/Audio/Plug-Ins/Components` and
`/Library/Audio/Plug-Ins/VST3`.

**macOS, by hand.** Unzip and copy the bundles into either the system paths
above or your own `~/Library/Audio/Plug-Ins/`, then clear the quarantine flag
the download attached, or hosts will refuse to load them:

```sh
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/Components/"Zoo-Tron III.component"
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/"Zoo-Tron III.vst3"
```

**Windows.** Copy `Zoo-Tron III.vst3` into
`C:\Program Files\Common Files\VST3\`. SmartScreen may warn the first time.

**Linux.** Copy `Zoo-Tron III.vst3` into `~/.vst3/`.

## Build

Requires CMake ≥ 3.22 and a C++20 toolchain (Xcode on macOS). JUCE is fetched
automatically.

```sh
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

Artifacts land in `build/ZooTron_artefacts/`. With `COPY_PLUGIN_AFTER_BUILD`,
the AU and VST3 are also installed to your user plugin folders.

## Validate (macOS)

```sh
auval -v aufx Zt3a Ynme      # Audio Unit validation
```

## Tests

The DSP is plain headers with no JUCE dependency, so the behavioural suite in
[`tools/engine_test.cpp`](tools/engine_test.cpp) builds and runs on its own —
no plugin build, no JUCE download:

```sh
tools/run-tests.sh
```

That configures [`tools/`](tools/) as a small standalone CMake project in
`build-tools/`, builds the suite and the two audition tools, and runs them under
CTest. Add `-V` to print every check's measured values. A configured plugin
build tree has the same targets, kept out of the default build:

```sh
cmake --build build --target engine_test render analyze
ctest --test-dir build --output-on-failure
```

Or skip the build system entirely:

```sh
mkdir -p build
c++ -std=c++20 -O2 -I Source tools/engine_test.cpp -o build/engine_test
./build/engine_test
```

[`tools/README.md`](tools/README.md) covers all three tools, including how to use
`render` and `analyze`.

Thirteen checks run, each printing `OK` or `FAIL`:

| Check | Asserts |
|---|---|
| SVF frequency response | LP passes lows and cuts 8 kHz, HP the reverse, BP peaks at $f_c$ |
| Opto | silence rests at 402 and 181 Hz, Down rests open, and the photocell reaches 100k in 35 ms |
| Full-engine sweep | a louder burst opens the filter further, and the output stays finite |
| Preamp | gain at both ends of the knob, the low cut and the rail limit match the schematic |
| Envelope detector | C9's voltage matches a fine-step simulation of the circuit, and falls in the right time |
| Gain | turning it up raises both the output level and the sweep |
| Gain moves | a jump between blocks glides instead of clicking |
| Filter gains | passband and resonant gain match the schematic's resistor values within 1% at three sample rates |
| Filter clipping | outputs stay within the op-amp rails under abuse, and clip the same at 96 and 192 kHz |
| Drive at 0 | the engine passes the filter through unshaped |
| Contour | at 90 Hz, a 50 Hz note triggers the sweep less than a 300 Hz note at identical level |
| LFO source | the cutoff sweeps with no input signal at all |
| Stereo width | at 100% Width, identical mono input produces diverging L/R output |

The whole run exits nonzero if any check fails, and
[`.github/workflows/tests.yml`](.github/workflows/tests.yml) runs it on macOS,
Linux and Windows for every pull request. The
preamp, detector and filter checks matter most: they tie the engine to the
[schematic](docs/CIRCUIT.md).

## Source map

| File | Role |
|---|---|
| [`Source/dsp/MuTronEngine.h`](Source/dsp/MuTronEngine.h) | control path, cutoff law, per-channel audio path, ADAA drive |
| [`Source/dsp/StateVariableFilter.h`](Source/dsp/StateVariableFilter.h) | linear TPT/Cytomic SVF, used by the detector's high-pass |
| [`Source/dsp/Preamp.h`](Source/dsp/Preamp.h) | the Gain stage: A1 of the schematic |
| [`Source/dsp/OpAmp.h`](Source/dsp/OpAmp.h) | volts at full scale, op-amp rails and pot taper, shared by the circuit stages |
| [`Source/dsp/MuTronFilter.h`](Source/dsp/MuTronFilter.h) | the audio filter: A2–A4 of the schematic, with op-amp clipping |
| [`Source/dsp/EnvelopeDetector.h`](Source/dsp/EnvelopeDetector.h) | the envelope: A5 and C9 of the schematic |
| [`Source/dsp/Opto.h`](Source/dsp/Opto.h) | A6 and the photocells, with the values to tune by ear at the top |
| [`Source/dsp/Lfo.h`](Source/dsp/Lfo.h) | unipolar sine / triangle / square / sample-and-hold |
| [`Source/PluginProcessor.cpp`](Source/PluginProcessor.cpp) | parameter layout, oversampling, mix/trim/bypass, UI telemetry |
| [`Source/PluginEditor.cpp`](Source/PluginEditor.cpp) | big-box UI, filter scope, spectrum, preset bar |
| [`Source/PresetManager.h`](Source/PresetManager.h) | factory snapshots, user XML presets, dirty tracking |
| [`tools/engine_test.cpp`](tools/engine_test.cpp) | the behavioural suite above — no JUCE, no framework |
| [`tools/render.cpp`](tools/render.cpp) | offline renderer: drives the engine over a WAV and writes the result |
| [`tools/analyze.cpp`](tools/analyze.cpp) | peak / RMS / spectral report on a rendered WAV |
| [`tools/run-tests.sh`](tools/run-tests.sh) | builds the three tools without JUCE and runs them under CTest |
| [`.github/workflows/tests.yml`](.github/workflows/tests.yml) | runs that suite on arm64 and Intel macOS, Linux and Windows, and checks the universal build |
| [`.github/workflows/release.yml`](.github/workflows/release.yml) | builds each platform on a published release and attaches whatever built |
| [`tools/verify-universal.sh`](tools/verify-universal.sh) | fails the build unless the macOS bundles carry both `arm64` and `x86_64` slices |
| [`docs/DSP.md`](docs/DSP.md) | the filter math: every equation the engine implements |
| [`docs/CIRCUIT.md`](docs/CIRCUIT.md) | the 1975 Mu-Tron III circuit, redrawn and analysed, and the plan for rebuilding the engine from it |

## License

Zoo-Tron III is licensed under the GNU Affero General Public License v3 — see
[LICENSE](LICENSE).

It links [JUCE](https://juce.com) 8.0.14, which is itself offered under either
the AGPL v3 or a paid commercial licence. This project takes the AGPL route,
which is why `JUCE_DISPLAY_SPLASH_SCREEN=0` is set in
[CMakeLists.txt](CMakeLists.txt): JUCE's splash-screen requirement attaches to
its royalty-free non-AGPL tier rather than to AGPL use. Fork it and ship under
other terms, and you will need a commercial JUCE licence of your own.

Copyright © 2026 Anthony Coffey.

"Mu-Tron" and "Musitronics" belong to their respective owners. This is an
independent recreation, not affiliated with or endorsed by them.
