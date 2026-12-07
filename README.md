# Zoo-Tron III

A faithful recreation of the Musitronics **Mu-Tron III** envelope filter as an
AU / VST3 / Standalone plugin, built with [JUCE](https://juce.com) — and tuned
for use as an insert in Universal Audio **LUNA**.

It models the original's analog signal chain rather than approximating it with a
generic auto-wah:

- **Envelope follower** — full-wave rectifier + asymmetric one-pole detector,
  with a tunable **sidechain high-pass** (Contour) so fat low notes don't
  over-trigger the sweep.
- **Vactrol (opto-isolator)** — fast attack, slow *level-dependent* release
  (set by the Attack/Release knobs); the source of the Mu-Tron's vocal,
  rubbery sweep.
- **State-variable filter** — TPT/Cytomic 2-pole SVF with **nonlinear,
  self-limiting resonance** that saturates instead of "swelling" out of control,
  and simultaneous Low Pass / Band Pass / High Pass taps.
- **ADAA drive** — antiderivative anti-aliased `tanh` saturation, 2× oversampled.

<img width="540" height="585" alt="Zoo-Tron III UI" src="https://github.com/user-attachments/assets/98286a81-6df9-4e97-8846-ef956d7e0f05" />

Prebuilt AU and VST3 builds for macOS, Windows and Linux are attached to each
[release](https://github.com/anthonycoffey/zoo-tron/releases). They are not
code-signed — see [Install](#install) for the one extra step macOS needs.

## How this was built

This is a portfolio project, so the process is documented as carefully as the DSP.

The DSP here was built in a long session with Claude — the filter topology, the
vactrol model and the anti-aliasing scheme were proposed to me with reasoning
attached, and I approved them rather than deriving them. What I contributed was
priority-setting, constant playing, and the one diagnosis that drove the biggest
change in the plugin.

The priority call came early and did most of the work:

> Getting the best sound is #1 priority, as the likelihood of me actually
> distributing in a professional way is slim to none.

That closed the licensing, distribution and universal-build questions in a single
move, and freed everything downstream to chase sound instead.

The one real bug was found by playing, not by measuring: *some* notes would swell
and sound awful while the rest sounded great. That asymmetry is the whole clue —
it points at something frequency-dependent interacting with resonance, rather than
at gain staging. It produced both the sidechain high-pass now exposed as
**Contour** and the [nonlinear self-limiting resonance](#self-limiting-resonance)
described below. At Q = 16 that change took the filter's peak gain from 8.0x
input down to 0.95x — a figure you can reproduce with the [test
suite](#tests), not just take my word for.

**[Read the full design notes →](DESIGN-NOTES.md)** — the brief and the pivot, the
tooling I built and then mostly abandoned, where fidelity stopped and taste took
over, what I deliberately didn't build, and what's still not right.

## Controls

| Control | What it does |
|---|---|
| **Gain** | Envelope sensitivity — how hard your playing sweeps the filter |
| **Peak** | Resonance / Q (quack); approaches self-oscillation near max |
| **Contour** | Sidechain high-pass on the detector — tightens low-note response |
| **Attack** | How fast the filter opens on a note |
| **Release** | How slowly it closes (keeps the vactrol's level-dependent tail) |
| **Drive** | Anti-aliased analog grit into the output stage |
| **Range** | Low or High frequency sweep band |
| **Mode** | Low Pass / Band Pass / High Pass |
| **Direction** | Up (louder = brighter) or Down (louder = darker) |
| **Source** | What drives the sweep: Envelope, LFO, or Manual |
| **Rate** | LFO speed, 0.05–20 Hz; the same knob sets the Manual sweep position |
| **Shape** | LFO waveform: Sine / Triangle / Square / Random (sample & hold) |
| **Sync** | Snap the LFO to the nearest host-tempo division |
| **Width** | Stereo detune of the L/R cutoff (0–100% maps to ±25%) |
| **Output** | Master output trim (±24 dB) |
| **Mix** | Dry/wet (100% = faithful) |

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
        SUM["Sum channels, divide by N"] --> DHP["Detector high-pass<br/>SVF hp tap at Contour Hz, Q 0.707"]
        DHP --> RECT["Rectify + asymmetric one-pole<br/>3 ms rise, 35 ms fall, fixed"]
        RECT --> SENS["Times Sensitivity 0.25 to 9.25,<br/>then clamp to 0..1"]
        SENS --> VAC["Vactrol<br/>Attack, level-dependent Release"]
        VAC --> SRC{"Source"}
        LFO["LFO<br/>sine, triangle, square, sample and hold"] --> SRC
        MAN["Manual position"] --> SRC
        SRC --> DIR{"Direction"}
        DIR --> LAW["Cutoff law<br/>fc = fcMin * 2 ^ octaves * sweep"]
    end

    subgraph audio["Audio path — per sample, per channel"]
        LAW --> SPREAD["Width detune<br/>L gets fc * 1+w, R gets fc * 1-w"]
        SPREAD --> COEF["computeSVFCoeffs<br/>g = tan pi fc / fs, k = 1/Q"]
        COEF --> SVF["Nonlinear TPT SVF<br/>2 integrator states per channel"]
        SVF --> TAP{"Mode tap"}
        TAP --> DRIVE["ADAA tanh drive<br/>pre 1 to 7, matching makeup"]
        DRIVE --> OUTX["Write back in place"]
    end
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

# The math: how Zoo-Tron actually filters

Everything below is the real arithmetic in `Source/dsp/`, with
$f_s$ = **twice** the host sample rate.

## 1. Detector — turning audio into a control voltage

The input is summed to mono, passed through the **high-pass tap of a 0.707-Q
SVF** at the Contour frequency (30–200 Hz, default 90 Hz), then full-wave
rectified and smoothed by a one-pole whose coefficient switches on whether the
envelope is rising or falling:

$$
d[n] = \mathrm{HP}_{f_c=\text{Contour}}\bigl(x[n]\bigr), \qquad
e[n] = \alpha\,e[n-1] + (1-\alpha)\,\bigl|d[n]\bigr|
$$

$$
\alpha = \exp\!\left(\frac{-1}{\tau f_s}\right), \qquad
\tau = \begin{cases}
3\ \text{ms} & \bigl|d[n]\bigr| > e[n-1] \quad\text{(rising)}\\[2pt]
35\ \text{ms} & \text{otherwise} \quad\text{(falling)}
\end{cases}
$$

Those times are **deliberately fixed and fast** — this stage only needs to be a
clean envelope. All the character comes from the vactrol after it, which is what
the Attack and Release knobs actually control. Throughout this section the time
constants enter the exponent in **seconds**, so the millisecond figures above are
converted first.

Sensitivity is a shaped curve off the Gain knob $G \in [0,10]$, and the result
is clamped to a normalized 0–1 "light level":

$$
S = 0.25 + 9\left(\frac{G}{10}\right)^{1.4}, \qquad
u[n] = \mathrm{clamp}\bigl(S\,e[n],\;0,\;1\bigr)
$$

```mermaid
flowchart TB
    X["x(n), mono sum of the input channels"]
    X --> HP["d(n) = high-pass tap at the Contour frequency"]
    HP --> R["r(n) = abs d(n), full-wave rectify"]
    R --> E["e(n) = a*e(n-1) + (1-a)*r(n)<br/>a = exp of -1 / tau*fs,  tau = 3 ms up, 35 ms down"]
    E --> S["u(n) = clamp of S*e(n) into 0..1<br/>S = 0.25 + 9 * G/10 raised to 1.4"]
    S --> V["v(n) = c*v(n-1) + (1-c)*u(n)<br/>c chosen by rising vs falling, and by v(n-1) on release"]
    V --> OUT(["driver in 0..1"])
```

## 2. The vactrol — why it sounds like a Mu-Tron

A vactrol is an LED aimed at a light-dependent resistor. Resistance drops
*fast* when the LED brightens, recovers *slowly* when it dims, and **the
recovery gets slower the darker the cell already is**. That last property is the
whole trick: the tail of a note decelerates as it closes, giving the vocal
"owww" instead of a sterile auto-wah snap.

It's a one-pole smoother whose coefficient is selected per sample:

$$
v[n] = c\,v[n-1] + (1-c)\,u[n], \qquad
c = \begin{cases}
c_A & u[n] > v[n-1]\\[2pt]
c_{\text{dark}} + \bigl(c_{\text{bright}} - c_{\text{dark}}\bigr)\,v[n-1] & \text{otherwise}
\end{cases}
$$

The three time constants come straight from the knobs — Attack $A$ and
Release $R$ (both in seconds) — with the release spanning a **4:1 range**,
interpolated in *coefficient* space by the current light level:

$$
c_A = e^{-1/(A f_s)}, \qquad
c_{\text{bright}} = e^{-1/(0.5R\,f_s)}, \qquad
c_{\text{dark}} = e^{-1/(2R\,f_s)}
$$

```mermaid
stateDiagram-v2
    direction LR
    [*] --> Holding
    Holding --> Attack: u(n) > v(n-1), light rising
    Holding --> Release: u(n) <= v(n-1), light falling
    Attack --> Holding: v = cA*v + (1-cA)*u
    Release --> Holding: v = cR*v + (1-cR)*u
    note right of Attack: cA is one fixed fast pole set by the Attack knob
    note right of Release: cR slides between tau = R/2 when bright and tau = 2R when dark
```

So a loud note opens in a few milliseconds and closes over hundreds, *slowing
down as it goes*. Fully dark, the release is four times longer than fully lit.

## 3. Sweep to cutoff — an exponential law

The selected Source gives a driver $v \in [0,1]$; Direction optionally inverts
it; the result is mapped exponentially so a sweep sounds linear in pitch:

$$
s = \begin{cases} v & \text{Up} \\ 1-v & \text{Down} \end{cases}
\qquad\Longrightarrow\qquad
f_c = f_{\min}\,2^{\,N s}
$$

| Range | $f_{\min}$ | $N$ (octaves) | Span |
|---|---|---|---|
| **Low** | 80 Hz | 4.00 | 80 Hz → 1.28 kHz |
| **High** | 180 Hz | 4.25 | 180 Hz → 3.42 kHz |

```mermaid
xychart-beta
    title "Cutoff vs. sweep — Low range lower line, High range upper line"
    x-axis "sweep s, after Direction" ["0", "0.1", "0.2", "0.3", "0.4", "0.5", "0.6", "0.7", "0.8", "0.9", "1.0"]
    y-axis "cutoff / Hz" 0 --> 3500
    line [80, 106, 139, 184, 242, 320, 422, 557, 735, 970, 1280]
    line [180, 242, 324, 436, 585, 785, 1054, 1415, 1900, 2551, 3425]
```

Resonance is exponential too — the Peak knob $P \in [0,10]$ spans a little over
4.5 octaves of Q:

$$
Q = 0.7\left(\frac{18}{0.7}\right)^{P/10} \in [0.7,\;18]
$$

And Width detunes the two channels around that cutoff, by up to ±25%, which
smears the resonant peak across the stereo image:

$$
f_c^{\,L} = f_c\,(1+w), \qquad f_c^{\,R} = f_c\,(1-w), \qquad
w = 0.25\,\frac{\text{Width}}{100}
$$

Because percentage detune is symmetric but pitch is not, the two channels do not
sit an equal distance either side of $f_c$: at full Width the left channel is
**+3.9 semitones** and the right **−5.0**, about **8.8 semitones apart**.

## 4. The filter itself — a TPT state-variable filter

The analog prototype is a 2-pole multimode filter, normalized to
$\omega_c = 1$ with damping $k = 1/Q$:

$$
H_{LP}(s)=\frac{1}{s^2+ks+1},\qquad
H_{BP}(s)=\frac{s}{s^2+ks+1},\qquad
H_{HP}(s)=\frac{s^2}{s^2+ks+1}
$$

Note that these three sum to unity: $H_{LP} + k\,H_{BP} + H_{HP} = 1$. That
identity is why the high-pass tap in the code is literally
`hp = v0 - k*v1 - v2` — free, from the input and the other two taps.

Discretizing with **trapezoidal (topology-preserving) integrators** — the
bilinear transform with frequency prewarping — gives an integrator gain
$g=\tan(\pi f_c/f_s)$ and the one-sample-solvable form used by Zavalishin and
Simper's Cytomic SVF:

$$
g=\tan\!\left(\frac{\pi f_c}{f_s}\right),\quad
k=\frac{1}{Q},\quad
d=\frac{1}{1+g(g+k)},\quad
a_1=d,\quad a_2=gd,\quad a_3=g^2 d
$$

Cutoff is clamped to $[20\,\text{Hz},\;0.49 f_s]$ and $Q$ to a floor of 0.05
before these are evaluated, so a sweep can never push a pole past Nyquist.

Per sample, with integrator states $s_1, s_2$:

$$
\begin{aligned}
v_3 &= v_0 - s_2\\
v_1 &= a_1 s_1 + a_2 v_3 &&\text{(band-pass)}\\
v_2 &= s_2 + a_2 s_1 + a_3 v_3 &&\text{(low-pass)}\\
s_1 &\leftarrow 2v_1 - s_1\\
s_2 &\leftarrow 2v_2 - s_2
\end{aligned}
$$

$$
y_{LP} = v_2, \qquad y_{BP} = v_1, \qquad y_{HP} = v_0 - k\,v_1 - v_2
$$

Unrolled for one sample — the two "state out" boxes at the bottom become the
two "state in" boxes at the top on the next one. The state-update boxes already
include the `tanh` soft-clip introduced in the next subsection, because the
audio path always runs the nonlinear variant:

```mermaid
flowchart TB
    S1["s1 in<br/>state 1 from last sample"]
    V0["v0 — input sample"]
    S2["s2 in<br/>state 2 from last sample"]

    V0 --> V3["v3 = v0 - s2"]
    S2 --> V3

    V3 --> B1["v1 = a1*s1 + a2*v3"]
    V3 --> B2["v2 = s2 + a2*s1 + a3*v3"]
    S1 --> B1
    S1 --> B2
    S2 --> B2

    B1 --> BPT(["bp = v1"])
    B2 --> LPT(["lp = v2"])
    B1 --> HPT(["hp = v0 - k*v1 - v2"])
    B2 --> HPT
    V0 --> HPT

    B1 --> U1["s1 out := 2*v1 - s1<br/>then h * tanh of s1/h"]
    B2 --> U2["s2 out := 2*v2 - s2<br/>then h * tanh of s2/h"]
```

Why TPT rather than the classic Chamberlin SVF: the prewarped $\tan$ keeps the
cutoff **exact at any sample rate right up to Nyquist**, and the filter stays
stable at very high resonance. For a filter being swept several octaves per note
at Q = 18, both properties are non-negotiable.

### Self-limiting resonance

The two integrator states are soft-clipped **every sample**, after the update:

$$
s_i \leftarrow h\tanh\!\left(\frac{s_i}{h}\right), \qquad h = 3
$$

Below the headroom this is essentially the identity ($\tanh x \approx x$), so
the filter is linear at normal levels. As resonance rings energy up, the states
saturate instead of growing — exactly how an analog filter self-limits, and
what stops a parked resonant peak from swelling ugly on a sustained note.

Note which variant runs where. The audio path calls `processNL` on every sample
and every channel; the linear `process` is used only by the detector's
high-pass, where there is nothing to run away. The outputs for the current
sample are read *before* the clip is applied, so the saturation shapes the next
sample rather than the one it is computed from.

This is check #4 in [`tools/engine_test.cpp`](tools/engine_test.cpp), which
drives both variants at resonance and compares their peaks — see
[Tests](#tests) below.

```mermaid
flowchart LR
    A["Resonant peak rings up"] --> B{"abs state vs h = 3"}
    B -->|"well below"| C["tanh is near-linear:<br/>textbook SVF response"]
    B -->|"approaching"| D["states compress,<br/>peak gain folds over"]
    D --> E["Bounded output,<br/>no runaway swell"]
```

## 5. ADAA drive

The selected tap is pushed into a `tanh` waveshaper. Naive `tanh` per sample
aliases badly on a fast-moving resonant peak, so Zoo-Tron uses **first-order
antiderivative anti-aliasing**: instead of sampling the nonlinearity, it takes
the average of the nonlinearity over the interval between consecutive samples,
via its antiderivative $F(x) = \int\tanh x\,dx = \log\cosh x$:

$$
y[n] = \frac{F\bigl(x[n]\bigr) - F\bigl(x[n-1]\bigr)}{x[n]-x[n-1]}
$$

Two implementation points. `log cosh` overflows for large $x$, so it's
evaluated in a numerically stable form; and the difference quotient is $0/0$ for
a stationary input, so it falls back to the midpoint:

$$
\log\cosh x = |x| + \log\!\left(1+e^{-2|x|}\right) - \log 2
$$

```mermaid
flowchart TD
    IN["w = tap * pre<br/>pre = 1 + 6*drive, so 1 to 7"] --> D{"abs w - w_prev < 1e-4 ?"}
    D -->|"yes, near-stationary"| T["y = tanh 0.5 * w + w_prev<br/>avoids 0/0"]
    D -->|"no"| A["y = F w - F w_prev / w - w_prev<br/>F x = log cosh x"]
    T --> M["out = y * makeup<br/>makeup = 1 / 1 + 1.2*drive"]
    A --> M
    M --> ST["w_prev := w, per channel"]
```

Combined with 2× oversampling, this pushes most of what the drive and the
resonant filter generate above the audible band rather than folding it back in.

## 6. Output stage

Back at the host rate, per sample. Output, Mix and Bypass each get a 15–20 ms
linear ramp, so moving them never clicks:

$$
y = \Bigl[(1-m)\,x_{\text{dry}} + m\,x_{\text{wet}}\Bigr]\,g\,(1-b) \;+\; x_{\text{dry}}\,b
$$

where $m$ = Mix, $g$ = Output trim in linear gain, and $b$ = the bypass
crossfade (0 engaged, 1 bypassed). Bypass is a true crossfade against the
stashed dry buffer, not a hard switch.

## Parameter map

| Knob | Symbol | Maps to | Law |
|---|---|---|---|
| Gain | $S$ | detector sensitivity | $0.25 + 9(G/10)^{1.4}$ |
| Peak | $Q$ | SVF damping $k = 1/Q$ | $0.7\,(18/0.7)^{P/10}$ |
| Contour | $f_c^{\,\text{det}}$ | detector high-pass | 30–200 Hz, skewed |
| Attack | $c_A$ | vactrol rise pole | $e^{-1/(Af_s)}$, 1–50 ms |
| Release | $c_{\text{bright}}, c_{\text{dark}}$ | vactrol fall poles | $R/2$ and $2R$, $R$ = 20–600 ms |
| Range | $f_{\min}, N$ | sweep band | 80 Hz/4.00 oct or 180 Hz/4.25 oct |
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

Seven checks run, each printing `OK` or `FAIL`:

| Check | Asserts |
|---|---|
| SVF frequency response | LP passes lows and cuts 8 kHz, HP the reverse, BP peaks at $f_c$ |
| Vactrol dynamics | release is measurably slower than attack |
| Full-engine sweep | a louder burst opens the filter further, and the output stays finite |
| Nonlinear resonance | at Q = 16 the saturating path peaks well below the linear one, and stays bounded |
| Detector high-pass | a 50 Hz note triggers the sweep less than a 300 Hz note at identical level |
| LFO source | the cutoff sweeps with no input signal at all |
| Stereo width | at 100% Width, identical mono input produces diverging L/R output |

The whole run exits nonzero if any check fails, and
[`.github/workflows/tests.yml`](.github/workflows/tests.yml) runs it on macOS,
Linux and Windows for every pull request. The
fourth check is the one that matters most — it is the regression test for the
swelling problem described in the [design notes](DESIGN-NOTES.md), and the
source of the before/after figures quoted there.

## Source map

| File | Role |
|---|---|
| [`Source/dsp/MuTronEngine.h`](Source/dsp/MuTronEngine.h) | control path, cutoff law, per-channel audio path, ADAA drive |
| [`Source/dsp/StateVariableFilter.h`](Source/dsp/StateVariableFilter.h) | TPT/Cytomic SVF coefficients, linear and nonlinear per-sample update |
| [`Source/dsp/EnvelopeFollower.h`](Source/dsp/EnvelopeFollower.h) | rectifier + asymmetric one-pole detector |
| [`Source/dsp/Vactrol.h`](Source/dsp/Vactrol.h) | opto-isolator model, level-dependent release |
| [`Source/dsp/Lfo.h`](Source/dsp/Lfo.h) | unipolar sine / triangle / square / sample-and-hold |
| [`Source/PluginProcessor.cpp`](Source/PluginProcessor.cpp) | parameter layout, oversampling, mix/trim/bypass, UI telemetry |
| [`Source/PluginEditor.cpp`](Source/PluginEditor.cpp) | big-box UI, filter scope, spectrum, preset bar |
| [`Source/PresetManager.h`](Source/PresetManager.h) | factory snapshots, user XML presets, dirty tracking |
| [`tools/engine_test.cpp`](tools/engine_test.cpp) | the behavioural suite above — no JUCE, no framework |
| [`tools/render.cpp`](tools/render.cpp) | offline renderer: drives the engine over a WAV and writes the result |
| [`tools/analyze.cpp`](tools/analyze.cpp) | peak / RMS / spectral report on a rendered WAV |
| [`tools/run-tests.sh`](tools/run-tests.sh) | builds the three tools without JUCE and runs them under CTest |
| [`.github/workflows/tests.yml`](.github/workflows/tests.yml) | runs that suite on macOS, Linux and Windows for every pull request |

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
