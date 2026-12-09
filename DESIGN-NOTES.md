# Design notes

Design rationale for Zoo-Tron III: where the architecture came from, why the
non-obvious decisions were made, and what is deliberately absent.

The [README](README.md) documents the signal path, the math and the parameter
map. This document covers the reasoning behind them. Every claim here is
checkable against [`Source/`](Source/) or the test suite.

## Scope

Zoo-Tron III is a **behavioral model, not a circuit model.** It reproduces what
the Mu-Tron III does, by construction, rather than simulating what it is made
of. No schematic was used, and no constant was measured against hardware.

The original has five controls — Gain, Peak, Range, Mode, Direction. This has
seventeen parameters. The additions (Attack, Release, Drive, Contour, Output,
Mix, Width, Source, Rate) are extensions rather than restorations, and the
defaults are chosen so the original five operate on the original signal path
out of the box.

The primary target is **AU for Universal Audio LUNA**, where the plugin is used
as an insert alongside an LM-1 from the same suite. That is why the plugin code
is `Zt3a` and the manufacturer code is `Ynme` — they match the existing suite's
identity, and it is the pair `auval` validates. VST3 and Standalone are built
and tested, but AU is the format the design targets.

## Provenance

Worth stating precisely, because "recreation of a 1970s pedal" invites the
assumption that circuit analysis was involved.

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
- `satHeadroom = 3.0`
- the `0.25 + 9t^1.4` sensitivity curve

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

Low-frequency content carries disproportionate energy into a full-wave
rectifier, so fat low notes over-trigger the envelope follower. A tunable
high-pass on the detector's input (30–200 Hz, default 90 Hz) removes that bias
without altering the audio path.

Contour was a fixed internal constant at 90 Hz before it became a control,
which is why that is its default.

### Nonlinear, self-limiting resonance

Rather than clamping Q to a safe maximum, the filter's two integrator states
are soft-clipped every sample. Below the headroom the behavior is essentially
linear; as resonance rings energy up, the states saturate instead of growing.
This is how an analog filter self-limits, and it allows high resonance settings
to remain usable.

The effect is measured rather than asserted. Driven at Q = 16:

| Filter variant | Peak gain |
|---|---|
| Linear | 8.0x input |
| Nonlinear (shipped) | 0.95x input |

This is check #4 of [`tools/engine_test.cpp`](tools/engine_test.cpp), which
drives both variants at resonance and exits nonzero unless the saturating path
stays below the linear one:

```sh
mkdir -p build
c++ -std=c++20 -O2 -I Source tools/engine_test.cpp -o build/engine_test
./build/engine_test
```

The mechanism and the reason the linear variant is retained for the detector
are documented in the README under
[Self-limiting resonance](docs/DSP.md#self-limiting-resonance).

## Defaults

The defaults are a voiced starting point, not a neutral one, and the
distinction matters:

| Parameter | Default | Rationale |
|---|---|---|
| Output | 0 dB | unity |
| Mix | 100% wet | original signal path |
| Width | 0% | mono-compatible |
| Source | Envelope | original behavior |
| Contour | 90 Hz | the value it held as an internal constant |
| **Drive** | **2 / 10** | **deliberately saturated** |

Drive at 2 means the default patch is already slightly driven. For the clean
filter, set it to zero.

## Validation approach

The plugin was voiced by ear in LUNA rather than against a reference unit or a
frequency-response target. For an envelope filter this is the appropriate
method: the property being judged is how the sweep responds to playing
dynamics, which a static frequency plot does not capture.

Regression testing is separate from voicing and is automated.
[`tools/engine_test.cpp`](tools/engine_test.cpp) is a behavioral suite of seven
checks — filter response, vactrol timing, envelope sweep, self-limiting
resonance, detector high-pass, LFO sweep, and stereo divergence. It requires no
JUCE and runs on macOS, Linux and Windows in CI. It is the reason the figures in
this document and the README can be reproduced rather than taken on trust.

An offline render-and-analyze harness also exists —
[`render.cpp`](tools/render.cpp) synthesizes or processes a phrase and
[`analyze.cpp`](tools/analyze.cpp) reports level, brightness and sweep depth.
It saw little use once voicing moved into the DAW, but both still build and are
documented in [`tools/README.md`](tools/README.md).

**Practical note:** normalize test material before using it to judge an
envelope detector. The first batch of audition renders clipped, with the dry
signal pinned at full scale, which misleads the follower before anything
downstream is at fault.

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
- **The `x86_64` slice is built but has never been executed.** Development and
  CI both run on Apple Silicon, so the Intel path is verified present, not
  verified working.

### Behavior

- **Presets do not store Source, LFO or Width.** A patch saved in LFO mode will
  not restore that mode.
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
