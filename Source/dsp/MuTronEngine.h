#pragma once

#include "Preamp.h"
#include "MuTronFilter.h"
#include "EnvelopeDetector.h"
#include "Opto.h"
#include "Lfo.h"

#include <vector>
#include <cmath>
#include <algorithm>

namespace zt
{
enum class Mode      { LowPass = 0, BandPass, HighPass };
enum class Range     { Low = 0, High };
enum class Direction { Up = 0, Down };
enum class Source    { Envelope = 0, Lfo, Manual };

/*  The full Mu-Tron III control chain:

        input -> A1 preamp [Gain] ─┬─> A2-A4 filter -> out
                                   └─> detector (below) sets the cutoff

        A5 / C9 envelope ─┐
                     LFO ─┤ Source -> A6 and opto -> cutoff (+stereo spread)
                  Manual ─┘

    The sweep "driver" (0..1) is whichever Source is selected. Width detunes the
    per-channel cutoff so the filter image widens / moves across the stereo field. */

class MuTronEngine
{
public:
    void prepare (double sampleRate, int numChannels)
    {
        fs = sampleRate;
        detector.prepare (sampleRate);
        cell.prepare (sampleRate);
        lfo.prepare (sampleRate);

        states.assign ((size_t) std::max (1, numChannels), MuTronFilterState{});
        preamps.assign (states.size(), PreampState{});
        gainGlide = (float) std::exp (-1.0 / (0.01 * fs));
        setGain (gainKnob);
        reset();
    }

    void reset()
    {
        detector.reset();
        cell.reset();
        lfo.reset();
        for (auto& s : states) s.reset();
        for (auto& p : preamps) p.reset();
        snapGain = true;
    }

    // ---- per-block parameter setters ----------------------------------------
    void setGain (float gainKnob0to10) noexcept
    {
        gainKnob = gainKnob0to10;
        preamp   = computePreampCoeffs (gainKnob * 0.1f, fs);
    }

    void setPeak (float peakKnob0to10) noexcept
    {
        q = circuit::peakToQ (peakKnob0to10 / 10.0f);
    }

    void setSource (Source s) noexcept   { source = s; }
    void setLfoRate (float hz) noexcept  { lfo.setRate (hz); }
    void setLfoShape (int s) noexcept    { lfo.setShape (s); }
    void setManual (float pos0to1) noexcept { manualPos = std::clamp (pos0to1, 0.0f, 1.0f); }
    void setWidth (float w0to1) noexcept { spread = std::clamp (w0to1, 0.0f, 1.0f) * 0.25f; }

    void setRange (Range r) noexcept     { range = r; }
    void setMode (Mode m) noexcept       { mode = m; }
    void setDirection (Direction d) noexcept
    {
        direction = d;
        detector.setDown (d == Direction::Down);
    }

    float lastEnvelope() const noexcept { return lastDriver; } // drives the LED + scope motion
    float lastCutoff()   const noexcept { return lastFc; }
    float lastQ()        const noexcept { return q; }

    // ---- audio --------------------------------------------------------------
    void process (float* const* data, int numCh, int numSamples) noexcept
    {
        const int chans = std::min (numCh, (int) states.size());
        const bool  perCh  = (chans == 2 && spread > 1.0e-4f);

        if (chans < 1) return;

        // Gain is audible, so glide to new settings instead of stepping per block.
        PreampCoeffs pc = preamp;
        if (snapGain) { gainNow = preamp.gain; snapGain = false; }

        for (int n = 0; n < numSamples; ++n)
        {
            gainNow = preamp.gain + gainGlide * (gainNow - preamp.gain);
            pc.gain = gainNow;

            // A1 feeds the filter and the detector. Detection always runs, so
            // switching back to Envelope picks up mid-note.
            float mono = 0.0f;
            for (int ch = 0; ch < chans; ++ch)
            {
                data[ch][n] = preamps[(size_t) ch].process (pc, data[ch][n] * circuit::kInputVolts);
                mono += data[ch][n];
            }
            mono /= (float) chans;
            const float envelope = detector.process (mono);
            const float lfoVal   = lfo.process();
            const bool  down     = direction == Direction::Down;

            float lamp;
            if (source == Source::Envelope)
            {
                lastDriver = envelope / circuit::kEnvelopeMax;
                lamp = circuit::lampVolts (envelope, down);
            }
            else
            {
                // LFO and Manual take the envelope's place at the light source.
                // Squared, so that they sweep about evenly in pitch.
                lastDriver = (source == Source::Lfo) ? lfoVal : manualPos;
                const float s = down ? 1.0f - lastDriver : lastDriver;
                lamp = circuit::kLampMax * s * s;
            }

            const float fcBase = circuit::cutoffHz (cell.process (circuit::cellConductance (lamp)),
                                                    range == Range::Low);
            lastFc = fcBase;

            MuTronFilterCoeffs cShared;
            if (! perCh)
                cShared = computeMuTronCoeffs (fcBase, q, fs);

            for (int ch = 0; ch < chans; ++ch)
            {
                const MuTronFilterCoeffs c = perCh
                    ? computeMuTronCoeffs (fcBase * (ch == 0 ? (1.0f + spread) : (1.0f - spread)), q, fs)
                    : cShared;

                const FilterOutputs o = states[(size_t) ch].process (c, data[ch][n]);
                const float tap = (mode == Mode::LowPass)  ? o.lp
                          : (mode == Mode::BandPass) ? o.bp
                                                     : o.hp;
                data[ch][n] = tap / circuit::kOutputVolts;
            }
        }
    }

private:
    double fs = 44100.0;

    EnvelopeDetector      detector;
    Photocell             cell;
    Lfo                   lfo;
    std::vector<PreampState> preamps;
    std::vector<MuTronFilterState> states;

    PreampCoeffs preamp;
    float     gainKnob    = 4.0f;
    float     gainNow     = 1.0f;
    float     gainGlide   = 0.0f;
    bool      snapGain    = true;
    float     q           = 2.0f;
    float     manualPos   = 0.5f;
    float     spread      = 0.0f;
    float     lastDriver  = 0.0f;
    float     lastFc      = 1000.0f;

    Source    source      = Source::Envelope;
    Range     range       = Range::High;
    Mode      mode        = Mode::BandPass;
    Direction direction   = Direction::Up;
};

} // namespace zt
