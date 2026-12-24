# Design notes

The [README](README.md) documents the signal path, the math and the parameter
map. This document covers the reasoning behind them.

## Scope

Zoo-Tron III is mostly a **behavioral model, not a circuit model.** It reproduces what
the Mu-Tron III does, by construction, rather than simulating what it is made
of. The exceptions are the input preamp, the envelope detector and the filter, which are built from the
1975 schematic; the rest is following, in the order set out in
[docs/CIRCUIT.md](docs/CIRCUIT.md#migration-plan). No constant was measured
against hardware.

The original has five controls — Gain, Peak, Range, Mode, Direction. This has
seventeen parameters. The additions (Attack, Release, Drive, Contour, Output,
Mix, Width, Source, Rate) are extensions rather than restorations, and the
defaults are chosen so the original five operate on the original signal path
out of the box.

## Provenance

### Architecture — from documented Mu-Tron behavior

Front-panel-level, widely documented facts about the pedal: that it is an
envelope-controlled filter whose character comes from an opto-isolator rather
than from the rectifier; that it has sensitivity and resonance controls, a
two-position range switch, LP/BP/HP modes, and an up/down sweep direction.

This determined the shape of the implementation. The two-stage control path —
detector, then vactrol, then filter — exists because the vactrol is the
component responsible for the Mu-Tron's characteristic sweep.

### Implementation — from the virtual-analog literature

| Component | Source |
|---|---|
| Topology-preserving state-variable filter | Zavalishin, *The Art of VA Filter Design*; Andrew Simper (Cytomic) papers |
| Antiderivative anti-aliasing for the `tanh` stage | Parker, Zavalishin & Bilbao, DAFx-16 |

Both are cited in the source at the point of use.

### Constants — chosen, not measured

Every voicing constant is an educated value selected to behave correctly and
feel right:

- 80 Hz / 180 Hz sweep floors
- 4.00 / 4.25 octave sweep spans
- 0.5x / 2x vactrol release spread
- the ±7.5 V op-amp rails, the 15% taper of the Gain and Peak pots, and the levels at
  0 dBFS (1 V in, 2 V out):
  typical values, because the schematic doesn't give them

None were matched against a hardware unit. See
[Known limitations](#known-limitations).

## Design decisions

Two decisions account for most of the difference between this and a generic
auto-wah. Both came from a single observed defect: on a sustained resonant
setting, *some* notes would swell and distort while others sounded correct.

That asymmetry is the diagnostic. Uniform swelling would indicate a
gain-staging fault; selective swelling indicates something frequency-dependent
interacting with resonance.

### Detector sidechain high-pass — exposed as Contour

Fat low notes can over-trigger the envelope detector. A tunable high-pass on its
input (30–200 Hz) removes that bias without altering the audio path.

The pedal has nothing like it, so Contour is off by default, at the bottom of its
range.

### One volt at full scale

The pedal's detector is sensitive: 0.15 V out of the preamp nearly fills it. With
0 dBFS standing for a realistic interface level of around 4 V, a normally
recorded track pinned the sweep open almost anywhere on the Gain knob. Treating
0 dBFS as 1 V, a hot guitar, spreads the sweep across the knob. The output is
scaled separately, by 2 V, so that the default patch comes out near the level it
went in.

### Resonance limited by the op-amp rails

The filter is built from the [schematic](docs/CIRCUIT.md), and its outputs stop
where the pedal's op-amps would, at about ±7.5 V. Until something reaches a rail
the filter is exactly linear.

It replaced a `tanh` on the two integrator states, applied every sample. That
tamed the swelling, but a curve inside an integrator leaks charge on every
sample, so it drained resonance well below its nominal headroom, and by more at
higher sample rates. Band-pass gain at resonance, 800 Hz, Peak at maximum:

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
| Contour | Off | not on the pedal |
| **Drive** | **2 / 10** | **deliberately saturated** |

Drive at 2 means the default patch is already slightly driven. For the clean
filter, set it to zero.

## Deliberate omissions

| Not built | Reason |
|---|---|
| chowdsp_utils, sst-filters, Airwindows | Dependency weight disproportionate to the portion that would be used. `chowdsp_wdf` is the right starting point if true circuit modelling becomes a goal. |
| UAD Record-FX compatibility | Not achievable. Record FX slots are UAD-DSP-only, Apple Silicon auto-bypasses third-party AU in them, and no public UAD/UADx SDK exists. The plugin works as a regular insert; commit or bounce to print it. |
| Transient enhancer | A separate effect, not part of an envelope filter. |
| LFO-mode factory presets | All 15 factory presets are envelope-mode. Auto-wah and wobble patches remain possible additions. |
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
