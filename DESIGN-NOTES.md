# Design notes

The [README](README.md) documents the signal path, the math and the parameter
map. This document covers the reasoning behind them.

## Scope

Zoo-Tron III is **a model of the 1975 circuit**. The preamp, envelope detector, opto
driver and filter are computed from the component values on the
[schematic](docs/CIRCUIT.md). It began as a behavioural clone, voiced to act like the
pedal, and was rebuilt stage by stage; the
[migration plan](docs/CIRCUIT.md#migration-plan) has the history.

The photocells are the exception. The schematic doesn't describe them, so they use
typical values. Nothing has been measured against hardware.

The original has five controls: Gain, Peak, Range, Mode and Drive (Up or Down).
They have the front of the panel to themselves. Source, Shape, Sync, Rate, Width,
Output and Mix are extras on a separate strip, and at their defaults they leave the
circuit alone.

Earlier versions also had Attack, Release, Contour and a saturation Drive. The
pedal has none of them, and the circuit fixes what they adjusted, so they are gone.

## Where each part comes from

| Part | Source |
|---|---|
| Gains, resonance, cutoff floors, envelope timing | component values on the 1975 [schematic](docs/CIRCUIT.md) |
| Trapezoidal state-variable filter | Zavalishin, *The Art of VA Filter Design*; Andrew Simper (Cytomic) papers |
| Anti-aliasing of the preamp's clipping | Parker, Zavalishin & Le Bivic, DAFx-16 ([paper](https://dafx.de/paper-archive/details/vem_XXF5qBbfiWOH2RVVAA)) |
| Photocell curve and lag | typical VTL5C3 figures |

### Values the schematic doesn't give

| Value | Setting | Basis |
|---|---|---|
| R23, which sets how far the filter opens | 1.8k | chosen by ear, against 3.9k and 9k |
| Photocell resistance | 30k at 1 mA, falling as current to the 0.8 | typical |
| Photocell speed | dark to 100k in 35 ms | typical |
| Op-amp swing | ±7.5 V, rounding off from 6.5 V | typical for a 4558 on ±9 V |
| Pot taper | 15% at half rotation | typical audio taper |
| Level at 0 dBFS | 1 V in, 1.1 V out | [see below](#one-volt-at-full-scale) |

The first three are at the top of [`Opto.h`](Source/dsp/Opto.h), and the rest are in
[`OpAmp.h`](Source/dsp/OpAmp.h).

## Design decisions

### Stages, not a circuit solver

The pedal's stages meet at op-amp outputs, which aren't affected by what they drive, or
at the opto, which passes only light. So each one can be modelled by itself and simply
connected to the next. The only
loop is inside the filter, and it is solved there. A general circuit solver would add a
dependency and cost, and give the same answer.

### The photocell comes after the Up/Down switch

On the pedal, Down flips the light source, not the finished sweep. The order matters
because photocells are quick to brighten and slow to darken. In Up the filter snaps open
and closes slowly. In Down it closes with some lag and springs back open. Flipping the
sweep afterwards would get Down backwards.

### One volt at full scale

The pedal's detector is sensitive: 0.15 V out of the preamp nearly fills it. With
0 dBFS standing for a realistic interface level of around 4 V, a normally
recorded track pinned the sweep open almost anywhere on the Gain knob. Treating
0 dBFS as 1 V, a hot guitar, spreads the sweep across the knob. The output is
scaled separately, with 1.1 V as 0 dBFS, so that the default patch comes out near the
level it went in.

### Resonance limited by the op-amp rails

The filter is built from the [schematic](docs/CIRCUIT.md), and its outputs stop
where the pedal's op-amps would, at about ±7.5 V. Until something reaches a rail
the filter is exactly linear.

It replaced a `tanh` on the two integrator states, applied every sample, which was
there to stop some notes swelling at high Peak. But a curve inside an integrator
leaks charge on every sample, so it drained resonance well below its nominal
headroom, and by more at higher sample rates. Band-pass gain at resonance, at 800 Hz
with Peak at maximum:

| Input, V | Old filter, 96 / 192 kHz | Now, either rate |
|---|---|---|
| 0.01 | 13.3 / 11.7 | 34.5 |
| 0.1 | 4.2 / 3.4 | 34.5 |

Clipping starts at about 0.2 V into the filter at this setting. The new figures
are higher partly because the circuit has gain of its own: 34.5 is R9 plus the Peak pot,
over R5. The mechanism is in
[Op-amp clipping](docs/DSP.md#op-amp-clipping).

## Defaults

The defaults are a voiced starting point, the same as the Classic Funk preset:

| Parameter | Default | Rationale |
|---|---|---|
| Gain | 4 | soft and hard notes both move the sweep, without pinning it open |
| Peak | 6 | a clear quack, well short of ringing |
| Mode, Range, Drive | Band Pass, High, Up | the classic envelope-filter sound |
| Output | 0 dB | unity |
| Mix | 100% wet | original signal path |
| Width | 0% | mono-compatible |
| Source | Envelope | original behavior |

## Deliberate omissions

| Not built | Reason |
|---|---|
| chowdsp_utils, sst-filters, Airwindows | Dependency weight disproportionate to the portion that would be used. The circuit model doesn't need them either: [its stages separate](#stages-not-a-circuit-solver). |
| The pedal's own bypass | Its footswitch still passes the signal through the preamp. Zoo-Tron's bypass is clean instead. |
| UAD Record-FX compatibility | Not achievable. Record FX slots are UAD-DSP-only, Apple Silicon auto-bypasses third-party AU in them, and no public UAD/UADx SDK exists. The plugin works as a regular insert; commit or bounce to print it. |
| Transient enhancer | A separate effect, not part of an envelope filter. |
| LFO-mode factory presets | All 12 factory presets are envelope-mode. Auto-wah and wobble patches remain possible additions. |
| Dedicated Manual knob | The Rate knob doubles as the manual sweep position. |
| Code signing and notarization | Requires an Apple Developer account. Released builds are unsigned; the README documents the Gatekeeper steps this requires. |

Universal macOS builds *are* produced and verified as of `v0.1.0-rc3` — see
[`tools/verify-universal.sh`](tools/verify-universal.sh), which fails the build
unless both `arm64` and `x86_64` slices are present.

## Known limitations

### Design

- **Not matched to a real pedal.** The circuit fixes most of the behaviour, but how far
  and how fast the photocells move was set from typical values and by ear. Matching a
  specific unit would need recordings or measurements of it.
- **The `x86_64` plugin bundle has not been loaded in a host.** CI runs the
  DSP suite natively on an Intel runner, so the engine's x86_64 code path is
  executed and its results agree with arm64. What is still unverified is the
  packaged AU and VST3 opening in an Intel host, which needs hardware or
  Rosetta and a DAW.

### Behavior

- **High settings are loud.** Nothing limits the output, so Gain and Peak turned up
  together can reach about +17 dBFS. Turn Output down.
- **Factory presets leave Source, the LFO and Width alone.** Loading one in LFO mode
  stays in LFO mode. User presets store everything.
- **Old sessions and user presets load, but sound different.** They were saved against
  the earlier engine, and settings for the removed knobs are ignored.
- **Host coverage is limited.** Since the rebuild, the plugin has been used in LUNA
  on macOS, and the VST3 passes pluginval on Linux. Other DAWs have not been tried.
- **Sync assumes 120 BPM** when no host tempo is available.
- **Width requires a stereo track** to be audible at all.

### Implementation

- **The scope draws the ideal filter response**, from the current cutoff, Peak and Mode.
  It doesn't show op-amp clipping, the preamp's gain, or the split between channels
  that Width makes.
- **The FFT handoff has a benign race** — a fixed-size buffer plus a flag
  between the audio and GUI threads. Standard practice for a visualizer, and
  documented here because it is a deliberate choice rather than an oversight.
