# DSP reference

Every equation the engine implements, as written in
[`Source/dsp/`](../Source/dsp). The component names (A1, C9, R23) are the ones on
the 1975 [schematic](CIRCUIT.md), which also explains where the values come from.

| Stage | Circuit | Code |
|---|---|---|
| [1. Preamp](#1-preamp--gain) | A1 | [`Preamp.h`](../Source/dsp/Preamp.h) |
| [2. Detector](#2-detector--from-audio-to-a-control-voltage) | A5, C9 | [`EnvelopeDetector.h`](../Source/dsp/EnvelopeDetector.h) |
| [3. Opto](#3-opto--why-it-sounds-like-a-mu-tron) | A6, the 0805 | [`Opto.h`](../Source/dsp/Opto.h) |
| [4. Cutoff](#4-cutoff) | the photocells, R10, R12, C4–C7 | [`Opto.h`](../Source/dsp/Opto.h) |
| [5. Filter](#5-filter) | A2, A3, A4 | [`MuTronFilter.h`](../Source/dsp/MuTronFilter.h) |
| [6. Output stage](#6-output-stage) | none | [`PluginProcessor.cpp`](../Source/PluginProcessor.cpp) |

How they connect is shown under [Architecture](../README.md#architecture), and
what each knob sets is in the [Parameter map](../README.md#parameter-map).

**Conventions**

- $f_s$ is **twice** the host sample rate, because the engine runs 2× oversampled,
  and $\Delta t = 1/f_s$.
- Stages 1 to 5 work in **volts**. An input of 0 dBFS stands for 1 V, and 1.1 V out of
  the filter becomes 0 dBFS.
- An op-amp output can reach ±7.5 V, a typical swing for a 4558 on ±9 V.
- The Gain and Peak pots are audio taper, with 15% of their resistance at half
  rotation. With $t$ from 0 to 1:

```math
T(t) = \frac{b^{\,t} - 1}{b - 1}, \qquad b = 32.1
```

## 1. Preamp — Gain

A1 feeds both the filter and the detector, so Gain sets loudness, distortion and
sweep depth together. The knob $G \in [0,10]$ turns a reverse-log 1M pot:

```math
R_G = 1\text{M}\cdot T\!\left(1 - \frac{G}{10}\right),
\qquad
A = \frac{120\text{k}}{3.3\text{k} + R_G} \in [0.12,\;36.4]
```

```mermaid
xychart-beta
    title "Preamp gain against the Gain knob"
    x-axis "Gain" [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    y-axis "gain, dB" -20 --> 35
    line [-18.4, -15.3, -12.2, -8.9, -5.6, -2.1, 1.6, 5.7, 10.6, 17.2, 31.2]
```

Unity is near $G = 5.6$. The input capacitor C1 adds a high-pass that reaches about
10 Hz at full Gain and is lower everywhere else. Changes to Gain glide over about
10 ms.

**Clipping.** The output follows a curve $\sigma$, which is straight up to 6.5 V
and then rounds off into the 7.5 V rail:

```math
\sigma(x) = \begin{cases}
x & |x| \le 6.5 \\
\mathrm{sgn}(x)\,\bigl(6.5 + \tanh(|x| - 6.5)\bigr) & |x| > 6.5
\end{cases}
```

Applied sample by sample, that would alias badly at high Gain. The code uses
**first-order antiderivative anti-aliasing** instead (Parker, Zavalishin & Le Bivic,
[*Reducing the Aliasing of Nonlinear Waveshaping Using Continuous-Time
Convolution*](https://dafx.de/paper-archive/details/vem_XXF5qBbfiWOH2RVVAA),
DAFx-16). The output is the average of $\sigma$ between consecutive samples, taken
from its integral $F$:

```math
y[n] = \frac{F(x[n]) - F(x[n-1])}{x[n] - x[n-1]}
```

```math
F(x) = \begin{cases}
\tfrac{1}{2}x^2 & |x| \le 6.5 \\
\tfrac{1}{2}\,6.5^2 + 6.5\,u + \log\cosh u, \quad u = |x| - 6.5 & |x| > 6.5
\end{cases}
```

When two samples are nearly equal the fraction becomes $0/0$, so the code uses
$\sigma$ at their midpoint. It also works in double precision, because $F$ gets large
while its differences stay small.

## 2. Detector — from audio to a control voltage

A5 and C9 turn the preamp's output into the envelope. The channels are averaged to
mono, and C8 removes DC, with a corner at 3.3 Hz in Up and 9.3 Hz in Down. A5 then
**half-wave** rectifies, so only one side of the waveform counts:

```math
r = \mathrm{clamp}(K\,x,\;0,\;6.9\text{ V}), \qquad
K = \begin{cases} 45 & \text{Up} \\ 129 & \text{Down} \end{cases}
```

The 6.9 V ceiling is A5's rail less a diode drop. Down is 9 dB more sensitive because
the Drive switch adds a second input resistor.

$r$ charges C9 through 330 Ω but can't discharge it. Only R18 does that, pulling
towards −9 V. In Down, R21 also pulls towards 3.6 V. With $v$ as the voltage on C9,
which never goes below 0:

```math
C_9 \frac{dv}{dt} = \frac{\max(r - v,\;0)}{330}
- \frac{v + 9}{47\text{k}}
- \underbrace{\frac{v - 3.6}{120\text{k}}}_{\text{Down only}}
```

| | Up | Down |
|---|---|---|
| Rise, time constant | 1.5 ms | 1.5 ms |
| Fall, time constant | 221 ms | 159 ms |
| Falls towards | −9 V | −5.5 V |
| From 6.9 V to 0 | 126 ms | 130 ms |

Because it aims so far below zero, the fall is almost a straight line. The envelope
also sags between the peaks of a low note, and that ripple reaches the filter.

Each branch is linear, so the code steps it exactly. $v_\infty$ and $\tau$ depend only
on the branch, with $v_\infty$ following $r$ while charging:

```math
v \leftarrow v_\infty + (v - v_\infty)\,e^{-\Delta t/\tau}
```

```mermaid
flowchart TB
    X["x, mono average of the preamp outputs"]
    X --> HP["C8 high-pass<br/>3.3 Hz up, 9.3 Hz down"]
    HP --> R["A5: r = K*x, held within 0 to 6.9 V<br/>K = 45 up, 129 down"]
    R --> Q{"r above v ?"}
    Q -->|"yes"| C["Charge C9 through 330 ohms<br/>1.5 ms"]
    Q -->|"no"| F["Discharge C9 through R18<br/>about 130 ms from full"]
    C --> V["v on C9"]
    F --> V
    V --> OPTO(["to A6 and the opto"])
    V --> LED(["v / 6.9 to the envelope light"])
```

## 3. Opto — why it sounds like a Mu-Tron

A6 drives a light source, and two photocells facing it set the filter's cutoff.

**The light.** A6 holds a voltage $V$ across R23, which sets the current $I$:

```math
V = \begin{cases} v & \text{Up} \\ 7.2 - v & \text{Down} \end{cases}
\quad\text{limited to } [0,\;5.8]\text{ V},
\qquad
I = \frac{V}{R_{23}}, \quad R_{23} = 1.8\text{k}
```

So Up rests dark and Down rests fully lit. The 5.8 V limit is A6's rail less the light
source's own drop, and it puts the most current at 3.2 mA.

**The photocell, given time.** Its conductance $G$ settles at a power of the current,
30k at 1 mA and less resistance with more light:

```math
G_\infty = \frac{I^{\,0.8}}{30\text{k}}, \qquad I \text{ in mA}
```

**The photocell's lag.** Light frees carriers at a steady rate, and they recombine in
proportion to the square of how many there are:

```math
\frac{dG}{dt} = k\,\bigl(G_\infty^2 - G^2\bigr), \qquad k = 2.7\ \text{M}\Omega/\text{s}
```

It reacts within a few milliseconds in bright light, and **ever more slowly as it
darkens**. With the light off, the resistance $1/G$ climbs at a steady 2.7 MΩ per second:
about 35 ms to 100k, and nearly 40 ms more to 200k. The code steps it as

```math
G \leftarrow \frac{G + k\,\Delta t\,G_\infty^2}{1 + k\,\Delta t\,G}
```

which is stable at any rate and settles exactly on $G_\infty$.

This is the cutoff after a loud note stops dead, in High range:

```mermaid
xychart-beta
    title "Cutoff after a loud note stops: Up closes, Down opens"
    x-axis "ms after the note" [0, 20, 40, 60, 80, 100, 120, 140, 160, 180, 200, 220, 240, 260, 280, 300]
    y-axis "cutoff, Hz" 0 --> 8000
    line [7917, 7522, 6215, 4960, 3757, 2611, 1601, 1107, 897, 782, 710, 661, 626, 599, 578, 561]
    line [1529, 1662, 3650, 5331, 6598, 7640, 7917, 7917, 7917, 7917, 7917, 7917, 7917, 7917, 7917, 7917]
```

In Up the envelope is gone after about 125 ms, but the darkening photocell keeps the
filter closing long after that. That tail is the vocal "owww". In Down the light is
coming up instead, so the photocell keeps pace and there is no tail.

**LFO and Manual** take the envelope's place at the light source. With $s$ as their
position from 0 to 1, or $1 - s$ in Down:

```math
V = 5.8\,s^2
```

The square spreads the sweep more evenly over their travel. They go through the
photocell too, so a square-wave LFO still gets the lag. The LFO shapes, for a phase
$\phi$ that runs from 0 to 1 at the Rate, are:

| Shape | $s$ |
|---|---|
| Sine | $\tfrac{1}{2} + \tfrac{1}{2}\sin 2\pi\phi$ |
| Triangle | $2\phi$, then $2 - 2\phi$ from the halfway point |
| Square | 1, then 0 from the halfway point |
| Random | a new random value each cycle |

**Where these numbers come from.** R23, the 30k, the 0.8 and $k$ are not on the
schematic. R23 was chosen by ear, and the rest are typical of a VTL5C3 photocell. All
four are at the top of [`Opto.h`](../Source/dsp/Opto.h).

## 4. Cutoff

Each photocell sits across a 220k resistor in one of the filter's two integrators, and
the Range switch changes their capacitors:

```math
f_c = \frac{1}{2\pi C}\left(\frac{1}{220\text{k}} + G\right)
```

| Range | $C$ | Dark | Fully lit |
|---|---|---|---|
| **Low** | 4000 pF | 181 Hz | 3.6 kHz |
| **High** | 1800 pF | 402 Hz | 7.9 kHz |

The dark figures come straight from the schematic. The lit ones depend on the opto.

This is where the filter settles for a steady envelope, in High range. Low has the same
shape at 0.45 times the frequency:

```mermaid
xychart-beta
    title "Settled cutoff against envelope voltage: Up rises, Down falls"
    x-axis "volts on C9" [0, 0.5, 1, 1.5, 2, 2.5, 3, 3.5, 4, 4.5, 5, 5.5, 6, 6.5]
    y-axis "cutoff, Hz" 0 --> 8000
    line [402, 1460, 2244, 2949, 3608, 4235, 4837, 5419, 5985, 6536, 7076, 7605, 7917, 7917]
    line [7917, 7917, 7917, 7813, 7289, 6754, 6207, 5647, 5072, 4479, 3862, 3217, 2533, 1786]
```

The flat ends are A6 running out of swing. Down never quite reaches the floor, because
the envelope stops at 6.9 V, short of the 7.2 V that would put the light out.

**Width** is not part of the circuit. It moves the two channels' cutoffs apart by up to
25%:

```math
f_c^{\,L} = f_c\,(1+w), \qquad f_c^{\,R} = f_c\,(1-w), \qquad
w = 0.25\cdot\frac{\text{Width}}{100}
```

Equal percentages are not equal intervals: at full Width the left channel is **3.9
semitones** up and the right **5.0** down, about **8.8 semitones apart**.

## 5. Filter

A2 is a summing amplifier and A3 and A4 are integrators. Together they make a
state-variable filter, with high-, band- and low-pass outputs that Mode picks from.

**Peak.** The knob $P \in [0,10]$ turns a 150k log pot in series with R9, and
$R_5 = 4.7\text{k}$:

```math
R_P = 12\text{k} + 150\text{k}\cdot T\!\left(\frac{P}{10}\right),
\qquad
Q = \frac{R_5 + R_P}{2R_5} \in [1.78,\;17.7]
```

```mermaid
xychart-beta
    title "Resonance against the Peak knob"
    x-axis "Peak" [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10]
    y-axis "Q" 0 --> 18
    line [1.8, 2.0, 2.3, 2.7, 3.3, 4.2, 5.4, 7.1, 9.5, 12.9, 17.7]
```

**Response.** With $k = 1/Q$ and the frequency scaled so that cutoff is at 1:

```math
H_{LP}(s)=\frac{2-k}{s^2+ks+1},\qquad
H_{BP}(s)=\frac{(2-k)\,s}{s^2+ks+1},\qquad
H_{HP}(s)=\frac{(2-k)\,s^2}{s^2+ks+1}
```

The $2 - k$ is A2's own gain, which depends on Peak. It makes the low- and high-pass
passband gain 1.44 to 1.94, and the band-pass gain at resonance
$`(2-k)\,Q = 2Q - 1`$, from 2.55 to 34.5.

**Discrete form.** The code uses trapezoidal (topology-preserving) integrators, after
Zavalishin's *The Art of VA Filter Design* and Andrew Simper's Cytomic papers. With
input $x$ and integrator states $s_1, s_2$:

```math
g=\tan\!\left(\frac{\pi f_c}{f_s}\right),\qquad
d=\frac{1}{1+g(g+k)}
```

```math
\begin{aligned}
h &= d\,\bigl((2-k)\,x - (k+g)\,s_1 - s_2\bigr) &&\text{(high-pass)}\\
b &= s_1 + g\,h &&\text{(band-pass)}\\
l &= s_2 + g\,b &&\text{(low-pass)}\\
s_1 &\leftarrow b + g\,h\\
s_2 &\leftarrow l + g\,b
\end{aligned}
```

$f_c$ is held within $`[20\,\text{Hz},\;0.49 f_s]`$, so a sweep can never pass Nyquist.

One sample, unrolled. The two "next" boxes at the bottom become the two states at the
top on the following sample:

```mermaid
flowchart TB
    S1["s1, state 1"]
    X["x, from the preamp"]
    S2["s2, state 2"]

    X --> H["A2, summing amp<br/>h = d * ((2 - k)*x - (k + g)*s1 - s2)"]
    S1 --> H
    S2 --> H

    H --> CL{"Any op-amp<br/>clipping?"}
    CL -->|"no"| HP(["h, high-pass"])
    CL -->|"yes"| SOLVE["Solve for h again<br/>with the limits in place"]
    SOLVE --> HP
    HP --> B["A3, integrator<br/>b = s1 + g*h"]
    B --> L["A4, integrator<br/>l = s2 + g*b"]

    HP --> MODE{"Mode"}
    B --> MODE
    L --> MODE
    MODE --> OUT(["output, divided by 1.1 V"])

    B --> N1["next s1 = b + g*h"]
    L --> N2["next s2 = l + g*b"]
```

The prewarped $\tan$ keeps the cutoff exact at any sample rate, and the filter stays
stable at high resonance. Both matter for a filter swept over several octaves per note
at Q = 17.7.

### Op-amp clipping

Once an op-amp would pass its limit, the same loop is solved with the limits inside it.
$\sigma$ is the curve from the [preamp](#1-preamp--gain), and the clamps are at ±7.5 V:

```math
h = \sigma\bigl((2-k)\,x - k\,b - l\bigr), \qquad
b = \mathrm{clamp}(s_1 + g\,h), \qquad
l = \mathrm{clamp}(s_2 + g\,b)
```

- **The integrators clamp hard.** An integrator holds its charge until its output
  hits the rail, then stops. A curve such as `tanh` here would leak charge on
  every sample, draining resonance by an amount that depends on the sample rate.
- **The summing amp has the rounded knee.** It has no memory, so a curve is safe there.

Now $h$ appears on both sides, so it is solved per sample by Newton's method with a
bisection fallback. The mismatch only ever rises with $h$, so there is always exactly
one solution. Below the limits this is exactly the linear filter above, and the solver
is skipped.

[`tools/engine_test.cpp`](../tools/engine_test.cpp) checks the gains against the
resistor values, that clipping matches between 96 and 192 kHz, and that the outputs
never pass the rails.

## 6. Output stage

Back at the host rate, per sample:

```math
y = \Bigl[(1-m)\,x_{\text{dry}} + m\,x_{\text{wet}}\Bigr]\,a\,(1-c) + x_{\text{dry}}\,c
```

where $m$ is Mix, $a$ is Output as a linear gain, and $c$ is the bypass crossfade (0
engaged, 1 bypassed). Each one ramps over 15–20 ms, so moving them never clicks.
Bypass fades to the untouched input, unlike the pedal, whose bypass still runs through
A1.

Nothing here limits the level. With the filter at its rails, the output reaches
$7.5 / 1.1 = 6.8$, or about +17 dBFS before the Output knob.
