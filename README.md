# Zoo-Tron III

An envelope filter built from the 1975 schematic of the Musitronics **Mu-Tron III**, as
an AU / VST3 / Standalone plugin made with [JUCE](https://juce.com).

Each stage of the pedal is modelled from its component values, in volts:

- **Preamp** — Gain drives the filter and the envelope together, and clips where the
  op-amp would.
- **Envelope detector** — a half-wave rectifier and a capacitor: a near-instant rise, a
  straight-line fall, and more sensitivity in Down.
- **Opto** — a light source and two photocells that set the filter's cutoff. They
  react fast in bright light and slow down as it darkens, which gives the sweep its
  vocal, rubbery close.
- **Filter** — a state-variable filter with the pedal's own Peak range and gain, limited
  by its op-amps' supply rails, with Low Pass, Band Pass and High Pass outputs.

The circuit is redrawn and analysed in **[docs/CIRCUIT.md](docs/CIRCUIT.md)**. The
schematic leaves the opto open, so that part uses typical photocell values and was tuned
by ear.

<img src="docs/ui.png" width="540" alt="Zoo-Tron III UI">

Prebuilt AU and VST3 builds for macOS, Windows and Linux are attached to each
[release](https://github.com/anthonycoffey/zoo-tron/releases). They are not
code-signed — see [Install](#install) for the one extra step macOS needs. The
design described here starts with `v0.2.0`; `v0.1.0-rc4` and earlier are from before the
schematic rebuild and sound different.

The reasoning behind the design, the defaults and the known limitations are in
**[DESIGN-NOTES.md](DESIGN-NOTES.md)**.

## Controls

The pedal's own five:

| Control | What it does |
|---|---|
| **Gain** | Input preamp: louder, then dirtier, and a deeper sweep, all together |
| **Peak** | Resonance / Q (quack) |
| **Mode** | Low Pass / Band Pass / High Pass |
| **Range** | Low (from 181 Hz up to 3.6 kHz) or High (from 402 Hz up to 7.9 kHz) |
| **Drive** | Up (louder = brighter) or Down (louder = darker), which is also about 9 dB more sensitive |

Extras the pedal didn't have, on their own strip:

| Control | What it does |
|---|---|
| **Source** | What drives the sweep: Envelope, LFO, or Manual |
| **Shape** | LFO waveform: Sine / Triangle / Square / Random (sample & hold) |
| **Sync** | Snap the LFO to the nearest host-tempo division |
| **Rate** | LFO speed, 0.05–20 Hz; the same knob sets the Manual sweep position |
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
        APVTS["APVTS<br/>13 parameters"]
        PB["processBlock"]
        OSUP["processSamplesUp<br/>2x half-band IIR"]
        ENG["zt::MuTronEngine"]
        OSDN["processSamplesDown"]
        MIX["Mix / Output / Bypass"]
        PM["PresetManager<br/>12 factory + user"]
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
    A["processBlock entry<br/>ScopedNoDenormals"] --> B["Load 13 atomic params,<br/>push into engine setters"]
    B --> C{"LFO Sync engaged?"}
    C -->|"yes"| D["Snap rate to the nearest of<br/>11 beat divisions, 4 beats to 1/32,<br/>using playhead BPM"]
    C -->|"no"| E["Use LFO Rate in Hz"]
    D --> F["dryBuffer.makeCopyOf<br/>stash the dry signal"]
    E --> F
    F --> G["2x upsample"]
    G --> H["MuTronEngine::process<br/>in place, per sample"]
    H --> I["2x downsample"]
    I --> J["Per sample: dry/wet mix,<br/>output trim, bypass crossfade"]
    J --> K["Publish sweep source, cutoff, Q<br/>to std::atomic"]
    K --> L["Push mono output into<br/>the 2048-sample FFT FIFO"]
```

## Inside the engine

The preamp feeds two paths: a **mono control path** that decides *where* the filter
should be, and a **per-channel audio path** that does the filtering. Both run once per
sample. The labels A1 to A6 and C9 are the parts on the [schematic](docs/CIRCUIT.md).

```mermaid
flowchart TD
    IN["Input, 0 dBFS = 1 V"] --> PRE["A1 preamp, per channel<br/>Gain: -18 to +31 dB, clips at the rails"]

    subgraph ctrl["Control path — mono"]
        SUM["Average the channels"] --> RECT["A5 half-wave rectifier<br/>45x in Up, 129x in Down"]
        RECT --> CAP["C9 envelope<br/>0 to 6.9 V"]
        CAP --> SRC{"Source"}
        LFO["LFO<br/>sine, triangle, square, random"] --> SRC
        MAN["Manual position"] --> SRC
        SRC --> LAMP["A6 light source<br/>Up brightens, Down dims"]
        LAMP --> CELL["Photocells<br/>quick to brighten, slow to darken"]
        CELL --> LAW["Cutoff, set by Range<br/>1/220k + photocell, over C"]
    end

    subgraph audio["Audio path — per channel"]
        SPREAD["Width<br/>left cutoff up, right cutoff down"] --> COEF["Filter coefficients<br/>cutoff and Peak"]
        COEF --> SVF["A2, A3, A4 filter<br/>op-amp rails inside the loop"]
        SVF --> TAP{"Mode"}
    end

    PRE --> SUM
    PRE --> SVF
    LAW --> SPREAD
    TAP --> OUTX["Output, 1.1 V = 0 dBFS"]
```

Three details that matter:

- **Drive (Up/Down) acts in two places**, as on the pedal: it changes the rectifier's
  gain and it flips the light source. The photocell comes after the flip, so its slow
  side is the *close* of a sweep in both settings.
- **The detector always runs**, even in LFO and Manual mode, so switching back to
  Envelope picks up mid-note. The envelope light shows whichever source is selected.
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
    AT->>SH: store sweep source, cutoff, Q as atomics
    AT->>SH: append mono output to fftFifo
    Note over AT,SH: at 2048 samples, if fftReady is false,<br/>copy fftFifo into fftLatest and set fftReady
    UI->>SH: load sweep source, cutoff, Q
    UI->>UI: redraw LED, response curve, playhead
    UI->>SH: fftReady.exchange false
    alt a fresh block was waiting
        UI->>UI: Hann window + 2048-point FFT, draw spectrum
    else nothing new
        UI->>UI: keep the previous spectrum
    end
```

---

The arithmetic behind each stage, with charts, is in **[docs/DSP.md](docs/DSP.md)**.

## Parameter map

The circuit's five controls. $T(t)$ is the pots' audio taper, 15% at half rotation:

| Control | Part | Sets | Law |
|---|---|---|---|
| Gain | 1M pot | preamp gain $A$ | $120\text{k}/(3.3\text{k} + R_G)$, with $R_G = 1\text{M}\cdot T(1 - G/10)$ |
| Peak | 150k pot | resonance $Q$ | $(4.7\text{k} + R_P)/9.4\text{k}$, with $R_P = 12\text{k} + 150\text{k}\cdot T(P/10)$ |
| Mode | switch | filter output | A4 (low), A3 (band) or A2 (high) |
| Range | switch | integrator capacitors | 4000 pF (Low) or 1800 pF (High) |
| Drive | switch | rectifier gain, and which way the light moves | 45× and $v$ in Up, 129× and $7.2 - v$ in Down |

The extras:

| Control | Sets | Law |
|---|---|---|
| Source | what drives the light source | envelope, LFO or Manual |
| Rate | LFO frequency, or Manual position | 0.05–20 Hz, skewed; Manual uses the knob's own position |
| Shape, Sync | LFO waveform and tempo lock | nearest of 11 divisions, from 4 beats to 1/32 |
| Width | left and right cutoff | $`f_c\,(1 \pm 0.25 \times \text{Width}/100)`$ |
| Output | level | −24 to +24 dB |
| Mix | dry/wet blend | 0–100% |

---

## Live display & presets

A real-time **filter scope** draws the response curve with a playhead that
sweeps along with the envelope as you play, plus a 2048-point FFT of the output
underneath it. **12 factory presets** (Garcia, Bootsy, Higher Ground,
Cosmic Slop, …) use only the pedal's five controls and an Output trim, and there are **user presets** saved to disk. Click the readout to browse the full list or save the current tone, or use ◀ ▶ to step through the factory patches. A factory preset shows `*` the moment any value drifts from its
snapshot.

## Install

Each [release](https://github.com/anthonycoffey/zoo-tron/releases) carries
`Zoo-Tron-III-macOS.zip` (AU + VST3, universal), a `.pkg` installer for macOS,
and VST3 zips for Windows and Linux.

The builds are **not code-signed or notarized** — that needs a paid Apple
Developer account. Everything below works regardless; macOS just needs to be
told once that you trust the files.

**macOS, installer.** Double-clicking the `.pkg` will be blocked the first time. Then go to
System Settings → Privacy & Security, scroll down and click **Open Anyway**. On macOS 14
and earlier you can also right-click the file and choose Open. Or run it from Terminal:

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

## Validate

The Audio Unit, on macOS:

```sh
auval -v aufx Zt3a Ynme
```

The VST3, with [pluginval](https://github.com/Tracktion/pluginval):

```sh
pluginval --strictness-level 8 --validate "path/to/Zoo-Tron III.vst3"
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

Twelve checks run, each printing `OK` or `FAIL`:

| Check | Asserts |
|---|---|
| Filter frequency response | LP passes lows and cuts 8 kHz, HP the reverse, BP peaks at $f_c$ |
| Opto | silence rests at 402 and 181 Hz in Up, Down rests open, and the photocell reaches 100k in 35 ms |
| Full-engine sweep | a louder burst opens the filter further, and the output stays finite |
| Preamp | gain at both ends of the knob, the low cut and the rail limit match the schematic |
| Envelope detector | C9's voltage matches a fine-step simulation of the circuit, and falls in the right time |
| Gain | turning it up raises both the output level and the sweep |
| Gain moves | a jump between blocks glides instead of clicking |
| Filter gains | passband and resonant gain match the schematic's resistor values within 1% at three sample rates |
| Filter clipping | outputs stay within the op-amp rails under abuse, and clip the same at 96 and 192 kHz |
| Engine | passes the filter's output through unshaped |
| LFO source | the cutoff sweeps with no input signal at all |
| Stereo width | at 100% Width, identical mono input produces diverging L/R output |

The whole run exits nonzero if any check fails, and
[`.github/workflows/tests.yml`](.github/workflows/tests.yml) runs it on macOS,
Linux and Windows for every pull request that touches more than documentation. The
preamp, detector, opto and filter checks matter most: they tie the engine to the
[schematic](docs/CIRCUIT.md).

## Source map

| File | Role |
|---|---|
| [`Source/dsp/MuTronEngine.h`](Source/dsp/MuTronEngine.h) | connects the stages: control path and per-channel audio path |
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
| [`.github/workflows/release.yml`](.github/workflows/release.yml) | run by hand with a tag: builds each platform and attaches the files to a draft release, ready to publish |
| [`tools/verify-universal.sh`](tools/verify-universal.sh) | fails the build unless the macOS bundles carry both `arm64` and `x86_64` slices |
| [`docs/DSP.md`](docs/DSP.md) | every equation the engine implements, stage by stage |
| [`docs/CIRCUIT.md`](docs/CIRCUIT.md) | the 1975 Mu-Tron III circuit, redrawn and analysed, and how the engine was rebuilt from it |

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
