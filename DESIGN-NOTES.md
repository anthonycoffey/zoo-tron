# Design notes

The [README](README.md) documents the signal path, the math and the parameter
map. This document covers the reasoning behind them.

## Scope

Zoo-Tron III's signal path is **a model of the 1975 circuit**: the preamp,
filter, envelope detector and opto driver all follow the schematic in
[docs/CIRCUIT.md](docs/CIRCUIT.md). The photocell is the exception. The schematic
doesn't describe it, so its values are typical ones. Nothing has been measured
against hardware.

The original has five controls: Gain, Peak, Range, Mode and Drive (Up or Down).
They have the front of the panel to themselves. Source, Shape, Sync, Rate, Width,
Output and Mix are extras on a separate strip, and at their defaults they leave the
circuit alone.

Earlier versions also had Attack, Release, Contour and a saturation Drive. The
pedal has none of them, and the circuit fixes what they adjusted, so they are gone.

## Provenance

### Architecture — from documented Mu-Tron behavior

Front-panel-level, widely documented facts about the pedal: that it is an
envelope-controlled filter whose character comes from an opto-isolator rather
than from the rectifier; that it has sensitivity and resonance controls, a
two-position range switch, LP/BP/HP modes, and an up/down sweep direction.

This determined the shape of the implementation. The two-stage control path —
detector, then opto, then filter — exists because the opto is the
component responsible for the Mu-Tron's characteristic sweep.

### Implementation — from the virtual-analog literature

| Component | Source |
|---|---|
| Topology-preserving state-variable filter | Zavalishin, *The Art of VA Filter Design*; Andrew Simper (Cytomic) papers |
| Antiderivative anti-aliasing for the preamp's clipping | Parker, Zavalishin & Bilbao, DAFx-16 |

Both are cited in the source at the point of use.

### Constants — chosen, not measured

Every voicing constant is an educated value selected to behave correctly and
feel right:

- the opto: R23 at 1.8k, chosen by ear, and photocell figures typical of a VTL5C3, all at the top
  of [`Opto.h`](Source/dsp/Opto.h)
- the ±7.5 V op-amp rails, the 15% taper of the Gain and Peak pots, and the levels at
  0 dBFS (1 V in, 1.1 V out):
  typical values, because the schematic doesn't give them

None were matched against a hardware unit. See
[Known limitations](#known-limitations).

## Design decisions

Two decisions shape how the circuit model behaves on real recordings.

### One volt at full scale

The pedal's detector is sensitive: 0.15 V out of the preamp nearly fills it. With
0 dBFS standing for a realistic interface level of around 4 V, a normally
recorded track pinned the sweep open almost anywhere on the Gain knob. Treating
0 dBFS as 1 V, a hot guitar, spreads the sweep across the knob. The output is
scaled separately, by 1.1 V, so that the default patch comes out near the level it
went in.

### Resonance limited by the op-amp rails

The filter is built from the [schematic](docs/CIRCUIT.md), and its outputs stop
where the pedal's op-amps would, at about ±7.5 V. Until something reaches a rail
the filter is exactly linear.

It replaced a `tanh` on the two integrator states, applied every sample, which was
there to stop some notes swelling at high Peak. But a curve inside an integrator
leaks charge on every sample, so it drained resonance well below its nominal
headroom, and by more at higher sample rates. Band-pass gain at resonance, 800 Hz, Peak at maximum:

| Input | Old filter, 96 / 192 kHz | Now, either rate |
|---|---|---|
| 0.01 | 13.3 / 11.7 | 34.5 |
| 0.1 | 4.2 / 3.4 | 34.5 |

Clipping starts at about 0.2 V into the filter at this setting. The new figures
are higher partly because the circuit has gain of its own: 34.5
is R9 plus the Peak pot over R5. The mechanism is in
[Op-amp clipping](docs/DSP.md#op-amp-clipping).

## Defaults

The defaults are a voiced starting point, not a neutral one:

| Parameter | Default | Rationale |
|---|---|---|
| Output | 0 dB | unity |
| Mix | 100% wet | original signal path |
| Width | 0% | mono-compatible |
| Source | Envelope | original behavior |

## Deliberate omissions

| Not built | Reason |
|---|---|
| chowdsp_utils, sst-filters, Airwindows | Dependency weight disproportionate to the portion that would be used. `chowdsp_wdf` is the right starting point if true circuit modelling becomes a goal. |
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

- **Voicing constants are educated, not matched.** Fidelity to a specific
  hardware unit would require tuning these by ear against Mu-Tron recordings.
  That has not been done.
- **The `x86_64` plugin bundle has not been loaded in a host.** CI runs the
  DSP suite natively on an Intel runner, so the engine's x86_64 code path is
  executed and its results agree with arm64. What is still unverified is the
  packaged AU and VST3 opening in an Intel host, which needs hardware or
  Rosetta and a DAW.

### Behavior

- **Presets do not store Source, LFO or Width.** A patch saved in LFO mode will
  not restore that mode.
- **Host coverage is limited.** The plugin has been validated in a small
  number of hosts.
- **Sync assumes 120 BPM** when no host tempo is available.
- **Width requires a stereo track** to be audible at all.
- **The standalone build parks the scope playhead low** when there is no audio
  input.

### Implementation

- **The scope draws an analog-prototype approximation** of the filter response,
  not the exact digital transfer function the SVF realizes. Close, not
  identical.
- **The FFT handoff has a benign race** — a fixed-size buffer plus a flag
  between the audio and GUI threads. Standard practice for a visualizer, and
  documented here because it is a deliberate choice rather than an oversight.
