# Design notes

How Zoo-Tron III actually got built, including the parts that don't flatter it.

This is a record rather than a retrospective. It was reconstructed from the
development transcript instead of from memory, and wherever the transcript and a
good story disagreed, the transcript won. Quoted lines are mine, tidied for
spelling and punctuation but not reworded. Everything else is checkable against
the code in [`Source/`](Source/) and the commit history.

**One thing up front, because it changes how to read the rest.** The DSP in this
plugin was built in a long session with Claude. The filter topology, the vactrol
model and the anti-aliasing scheme were proposed to me with reasoning attached,
and I approved them — I did not derive them. What I did was set the priorities,
play the thing constantly, find the one bug that mattered, and decide what got
built and what got cut. Those are different skills, and this document tries not
to blur them.

## The arc

| Stage | What happened |
|---|---|
| **1 · Faithful clone** | Mu-Tron III architecture — a vactrol driving a TPT state-variable filter, with the original five controls. |
| **2 · Voicing** | An offline render-and-analyze harness was built, then mostly abandoned — voiced by ear in LUNA instead. The behavioural test suite survived and is still the regression test. |
| **3 · The swell bug** | Found by playing, not by measuring. Produced the detector high-pass, the nonlinear resonance, and the Attack / Release / Drive controls. |
| **4 · Big-box redesign** | The enclosure grew to fit a live filter scope. Contour became a knob; 15 presets and user save arrived. |
| **5 · Past the original** | LFO and Manual sweep modes, stereo width, and a live spectrum analyzer. |

Stages 1 and 2 are the initial commit. Stages 3, 4 and 5 are one commit each.

## The brief, and the one decision that shaped everything else

It started as "faithfully recreate the Mu-Tron III," and the word doing the work
was *faithfully*. Two things moved it.

First, context I hadn't mentioned at the outset: this is built for Universal
Audio **LUNA**, alongside an LM-1 I'd already made. So it isn't a generic plugin,
it's a tool for a specific host and an existing personal suite — which, in
practice, means AU is the only format that really matters.

Then the decision that unlocked everything downstream:

> Honestly, getting the best sound is #1 priority, as the likelihood of me
> actually distributing in a professional way is slim to none.

That one sentence closed three open questions at once. Licensing, distribution
and universal builds all stopped being constraints. It also quietly retired
"faithful" as the top priority without my ever saying so — everything I asked for
afterwards (an LFO, stereo width, drive, a big visualizer) went past the original
hardware.

For completeness, the constraints I *didn't* set: I never specified a CPU budget,
never capped scope, and never said "no dependencies." That last one gets assumed
about small plugins and it wasn't my rule — I asked twice what libraries we could
pull in, and staying lean was a recommendation I accepted rather than a limit I
imposed.

## How it was validated: by playing it

Not against a spec, and not against a reference unit. The record is mostly me
reporting back from a jam — *"I was just funking and grooving,"* *"I jammed with it
and it sounds great,"* and eventually *"SOUNDS AMAZING."* For an envelope filter
that's the correct test, because the thing you're judging is how it responds to
playing dynamics, which a frequency plot won't tell you.

It did produce one honest wobble. I chose "voice it by ear," and a full offline
render-and-analyze toolchain was built for an iterative loop — six audition WAVs,
measurement, the works. Then I said I wanted to test in my DAW and voiced it live
instead. The harness got used roughly once.

I don't think that was a mistake, but part of it was waste: a tighter feedback
loop beat better tooling, and I could have known that about myself before the
tooling existed.

Not all of it was waste, though, and it would be wrong to let the story end on
"abandoned." Three of those programs are still in the repo and still build:
[`render.cpp`](tools/render.cpp) and [`analyze.cpp`](tools/analyze.cpp) are the
audition loop I stopped using, but [`engine_test.cpp`](tools/engine_test.cpp)
outlived it as a behavioural suite — seven checks covering filter response,
vactrol timing, envelope sweep, self-limiting resonance, detector high-pass, LFO
sweep and stereo divergence. It is the only reason the numbers in the next
section can be reproduced rather than just asserted.

One useful artifact came out of the part I did drop. The first batch of auditions
was clipping — the dry signal pinned at full scale, peak 1.000 — which got caught
and re-rendered. If you ever build one of these: normalize your test material
before you judge an envelope detector with it, because the detector is the first
thing a hot signal lies to.

## The bug that drove the biggest DSP change

This is the part I'm most pleased with, because the diagnosis started from
playing:

> Once I locked into a sweet spot, eventually certain notes would swell and sound
> like shit, but the notes that didn't do that sounded great.

The second clause is the useful half. If *every* note swelled, that's a
gain-staging problem. Some notes swelling while the rest sound great points at
something frequency-dependent interacting with resonance. Two fixes came out of
it:

1. **A sidechain high-pass on the detector**, so fat low notes stop slamming the
   envelope follower. This is the knob now labelled **Contour**.
2. **Nonlinear, self-limiting resonance** — soft-clipping the filter's integrator
   states rather than clamping Q to something safe, so it can still scream
   without running away.

The second one was measured rather than eyeballed: at Q = 16 the linear filter
peaked at **8.0×** input, the nonlinear one at **0.95×**.

That measurement is still in the repo and still runs. It is check #4 of
[`tools/engine_test.cpp`](tools/engine_test.cpp), which drives both filter
variants at resonance and exits nonzero unless the saturating path stays
comfortably below the linear one:

```sh
mkdir -p build
c++ -std=c++20 -O2 -I Source tools/engine_test.cpp -o build/engine_test
./build/engine_test
```

Honest footnote: there was no failed first attempt. The fix set was proposed as a
single menu of options, I said *"let's go for all,"* and it worked immediately. If
this section implied I'd chased three wrong theories first, that would be a
better story and a false one.

## How the box got big

The UI went through three shapes, and each change had a reason.

It began as a functional panel. I asked for it to look like actual hardware —
*"stayed true to guitar pedal shape / aesthetic and have the stomp trigger"* — so
it became a stompbox with a footswitch. Then the scope idea arrived and the
enclosure had to grow to hold it:

> Live filter visualizer would be insane... let's make it kind of big, we can maybe
> change the shape of the pedal to be like one of those bigger stomp boxes.

So the big-box format exists for one reason: to house the live filter display.
The form followed a feature, not an aesthetic.

Presets have a similarly plain origin — I'm not good at dialing in an envelope
filter from scratch:

> I'm not very good at picking the right values — it would help if there were
> nice presets.

Which is also why there's an LED readout showing the patch name, and why loading
a preset leaves everything fully adjustable instead of locking it.

## What I corrected

There was exactly one outright rejection in the whole project, and it was about
the footswitch:

> I love everything except the current engage design, it could be much simpler
> than that, don't overthink it... the engage knob should be smaller so it doesn't
> overlap the LED indicator — there needs to be some space under the LED indicator.

I'm including the full quote because it's the clearest example of the kind of
direction I was actually giving: specific, spatial, functional, and biased toward
simpler.

The other correction was identity. It shipped first under an invented vendor
name — "Coffey Audio," manufacturer code `Coff` — and I changed it to match the
LM-1's identity once the LUNA context came up. That's why the `auval` command in
the README validates `Zt3a Ynme`.

Two build stumbles, both fixed on the next attempt:

- A stray `cd` into `tools/` left a later build running from the wrong
  directory, so `auval` kept happily validating the *previously installed*
  binary rather than the one I'd just changed.
- The expanded editor failed to compile because the new rate and width sliders
  were used without ever being declared in the header.

## Where fidelity stopped and taste took over

The original has five controls — Gain, Peak, Range, Mode, Direction. This has
seventeen parameters.

I'd like to claim there was a rule governing what got added. There wasn't. Some
things I asked for outright (attack and release times were *"classic, must
have"*), most I picked from menus of options, and the only real guiding principle
was the priority quote above: best sound wins. Anything more systematic than that
would be invented after the fact.

What I *can* claim is where the defaults sit. Output lands at 0 dB, Mix at 100%
wet, Width at 0% and Source on Envelope — so the original five controls are
operating on the original signal path out of the box. Contour defaults to 90 Hz,
which is exactly the value it had while it was still a fixed internal constant,
before it became a knob.

**Drive, though, ships at 2 out of 10.** That's deliberate but it means the
default patch is already slightly saturated — this is a voiced default, not a
neutral one. If you want the clean version, that knob goes to zero.

## Where the design actually came from

Worth being precise, because "recreation of a 1970s pedal" invites the assumption
that schematics were involved. They weren't.

**From Mu-Tron knowledge — the architecture.** That it's an envelope-controlled
filter whose character comes from an opto-isolator rather than from the rectifier;
that it has sensitivity and resonance controls, a two-position range switch,
LP/BP/HP modes, and an up/down sweep direction. This is widely documented,
front-panel-level knowledge about the pedal, and it's what determined the shape of
the thing — the two-stage control path exists because the vactrol is the component
everyone agrees makes a Mu-Tron sound like a Mu-Tron.

**From the virtual-analog literature — the implementation.** Zavalishin's *The Art
of VA Filter Design* and Andrew Simper's Cytomic papers for the topology-preserving
state-variable filter; the antiderivative anti-aliasing method (Parker, Zavalishin
& Bilbao, DAFx-16) for the `tanh` stage. Both are cited in the source where
they're used.

**From nobody — every constant.** The 80/180 Hz sweep floors, the 4.00/4.25 octave
spans, the 0.5x/2x vactrol release spread, `satHeadroom = 3.0`, the
`0.25 + 9t^1.4` sensitivity curve. These are educated values that behave correctly
and feel right. They were not measured against hardware.

So: this is a **behavioral model, not a circuit model.** It reproduces what the
pedal does, by construction, not by simulating what it's made of. That distinction
is the honest description of the whole project.

## What we didn't build, and why

- **Heavy DSP libraries.** chowdsp_utils, Surge's sst-filters and Airwindows were
  all on the table and all deferred — not worth a large dependency for the small
  slice we'd actually use. `chowdsp_wdf` is noted as deserving its own focused
  effort if true circuit modelling ever becomes the goal.
- **UAD Record-FX compatibility.** I asked whether there was a way to become
  compatible. The answer, after research, is no: Record FX slots are UAD-DSP-only,
  Apple Silicon auto-bypasses third-party AU there, and no public UAD/UADx SDK
  exists. The workaround is to use it as a regular insert and commit or bounce.
  A researched *no* is still a result.
- **A transient enhancer.** I raised it — *"transient enhancers (I barely
  understand what I mean by that lol)"* — got an explanation, and agreed it's a
  semi-separate effect rather than part of this one.
- **LFO-mode presets.** All 15 factory presets are envelope-mode. Dedicated
  auto-wah / wobble / random-step patches were offered and left for later.
- **Codesign, notarization and a universal binary.** Development builds are
  arm64-only for speed. Universal remains the default build setting for someday.
- **A dedicated Manual knob.** The Rate knob doubles as the manual sweep position.
  I was asked whether I wanted a separate control and didn't pick one, so the
  double duty stayed by default.

## What's still not right

Known and shipped anyway:

- **The voicing constants are educated, not matched.** This was stated plainly
  early on and never resolved: genuine fidelity to a real unit means tuning these
  by ear against Mu-Tron recordings, and that hasn't been done.
- **Presets don't store Source, LFO or Width.** Save a patch in LFO mode and the
  mode won't come back with it.
- **Testing has rough edges.** The standalone build parks the scope playhead low
  with no audio, Width needs a stereo track to hear at all, and Sync assumes
  120 BPM when there's no host tempo.

Found afterwards rather than known at the time, so listed separately:

- **The scope draws an analog-prototype approximation** of the filter response,
  not the exact digital transfer function the SVF realizes. Close, not identical.
- **The FFT handoff has a benign race.** A fixed-size buffer plus a flag between
  the audio thread and the GUI thread; standard practice for a visualizer, and
  worth knowing it's there.
