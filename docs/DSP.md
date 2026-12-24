# DSP reference

Every equation the engine implements, as written in
[`Source/dsp/`](../Source/dsp). Throughout, $f_s$ is **twice** the host
sample rate, because the engine runs 2x oversampled.

The signal path these stages sit inside is documented under
[Architecture](../README.md#architecture); the knob-to-symbol mapping is in
[Parameter map](../README.md#parameter-map).

## The preamp — Gain

[`Preamp.h`](../Source/dsp/Preamp.h) is A1 of the
[schematic](CIRCUIT.md). It works in volts, with 0 dBFS standing for 4.36 V
(+12 dBu), and its output feeds both the filter and the detector. The Gain knob
$G \in [0,10]$ turns a reverse-log 1M pot:

$$
R_G = 1\text{M}\cdot\frac{b^{\,1 - G/10} - 1}{b - 1},\quad b = 32.1,
\qquad
A = \frac{120\text{k}}{3.3\text{k} + R_G} \in [0.12,\;36.4]
$$

That is −18 to +31 dB, with unity near $G = 5.6$. The input capacitor adds a
high-pass that never rises above 10 Hz. The output rounds off from 6.5 V and
stops at 7.5 V. That clipping uses the same antiderivative anti-aliasing as
[the drive stage](#5-adaa-drive). Changes to Gain glide over about 10 ms.

## 1. Detector — turning audio into a control voltage

The preamp outputs are summed to mono, passed through the **high-pass tap of a 0.707-Q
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

The result is scaled and clamped to a normalized 0–1 "light level". With $e$ in
volts, $S$ is a fixed stand-in until the detector is built from the schematic;
the Gain knob already acts on the preamp before it:

$$
S = 0.95\ \text{V}^{-1}, \qquad
u[n] = \mathrm{clamp}\bigl(S\,e[n],\;0,\;1\bigr)
$$

```mermaid
flowchart TB
    X["x(n), mono sum of the preamp outputs"]
    X --> HP["d(n) = high-pass tap at the Contour frequency"]
    HP --> R["r(n) = abs d(n), full-wave rectify"]
    R --> E["e(n) = a*e(n-1) + (1-a)*r(n)<br/>a = exp of -1 / tau*fs,  tau = 3 ms up, 35 ms down"]
    E --> S["u(n) = clamp of S*e(n) into 0..1<br/>S = 0.95 per volt"]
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

The Peak knob $P \in [0,10]$ turns the pedal's 150k log pot, in series with R9.
With $R_5 = 4.7\text{k}$:

$$
R_P = 12\text{k} + 150\text{k}\cdot\frac{b^{P/10} - 1}{b - 1},\quad b = 32.1,
\qquad
Q = \frac{R_5 + R_P}{2R_5} \in [1.78,\;17.7]
$$

That $b$ gives the pot 15% of its resistance at half rotation, a typical audio
taper.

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

The audio filter also has the input gain of the circuit's summing amp, $2 - k$,
so band-pass gain at resonance is $2Q - 1$: from 2.55 to 34.5.

Unrolled for one sample — the two "state out" boxes at the bottom become the
two "state in" boxes at the top on the next one. This is the linear
case; the next subsection covers what happens when an op-amp clips:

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

    B1 --> U1["s1 out := 2*v1 - s1"]
    B2 --> U2["s2 out := 2*v2 - s2"]
```

Why TPT rather than the classic Chamberlin SVF: the prewarped $\tan$ keeps the
cutoff **exact at any sample rate right up to Nyquist**, and the filter stays
stable at very high resonance. For a filter being swept several octaves per note
at Q = 17.7, both properties are non-negotiable.

### Op-amp clipping

[`MuTronFilter.h`](../Source/dsp/MuTronFilter.h) works on the preamp's output, in
volts. Each op-amp output is limited to
$V_r = \pm 7.5\text{ V}$, what a 4558 can typically swing on ±9 V. With
$h, b, l$ for the high-, band- and low-pass outputs:

$$
h = \sigma\bigl((2-k)\,v_0 - k\,b - l\bigr), \qquad
b = \mathrm{clamp}(s_1 + g\,h), \qquad
l = \mathrm{clamp}(s_2 + g\,b)
$$

$$
s_1 \leftarrow b + g\,h, \qquad s_2 \leftarrow l + g\,b
$$

- **The integrators clamp hard.** An integrator holds its charge until its output
  hits the rail, then stops. A curve such as `tanh` here would leak charge on
  every sample, draining resonance by an amount that depends on the sample rate.
- **The summing amp has a rounded knee**, $\sigma$, from 6.5 V to the rail. It has
  no memory, so a curve is safe there.

Below the limits this is exactly the linear filter, and the code takes that
path directly. Otherwise $h$ appears on both sides, so it is solved per sample by
Newton's method with a bisection fallback. The mismatch only ever rises with $h$,
so there is always exactly one solution.

[`tools/engine_test.cpp`](../tools/engine_test.cpp) checks the gains against the
resistor values, that clipping matches between 96 and 192 kHz, and that the
outputs never pass the rails. The detector's high-pass still uses the plain
linear filter in [`StateVariableFilter.h`](../Source/dsp/StateVariableFilter.h).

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

Below Drive 1 the shaper is crossfaded with the bare filter, so Drive at 0 is
clean.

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
