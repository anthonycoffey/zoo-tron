#pragma once

#include "OpAmp.h"
#include "EnvelopeDetector.h"

#include <cmath>
#include <algorithm>

namespace zt
{
/*  A6 and the 0805 opto (docs/CIRCUIT.md): envelope voltage in, filter cutoff out.

        C9 -> A6 -> light source, with its current set by R23 -> two photocells

    Each photocell sits across a 220k resistor in the filter, so more light means
    less resistance and a higher cutoff. */

namespace circuit
{
    // ---- Tune these by ear ---------------------------------------------------
    // The schematic leaves the opto open: R23 was "selected per opto", and the
    // 0805 itself is undocumented. The cell figures are typical of a VTL5C3, the
    // part builders of clones settle on.

    // How far the filter opens. Lower is brighter.
    inline constexpr float kR23 = 3.9e3f;

    // Shape of the sweep: resistance is kCellOhms at 1 mA and falls as current to
    // the power kCellSlope.
    inline constexpr float kCellOhms  = 30.0e3f;
    inline constexpr float kCellSlope = 0.8f;

    // How fast the cell reacts: once dark, its resistance climbs by this many ohms
    // per second. Higher is quicker, in both directions. 2.7M takes it from a few
    // k to 100k in 35 ms.
    inline constexpr float kCellSpeed = 2.7e6f;
    // --------------------------------------------------------------------------

    // The most A6 can put across R23: its rail, less the light source's drop.
    inline constexpr float kLampMax = kRail - 1.7f;

    inline constexpr float kFilterR  = 220.0e3f;  // R10, R12
    inline constexpr float kCHigh    = 1.8e-9f;   // C5, C7
    inline constexpr float kCLow     = 4.0e-9f;   // plus C4, C6

    // Voltage across R23. Up follows the envelope. Down starts fully lit and dims.
    inline float lampVolts (float envelopeVolts, bool down) noexcept
    {
        const float v = down ? 2.0f * (float) kDownBias - envelopeVolts : envelopeVolts;
        return std::clamp (v, 0.0f, kLampMax);
    }

    // Where the cell settles, as a conductance, for a voltage across R23.
    inline float cellConductance (float lampV) noexcept
    {
        const float milliamps = 1000.0f * lampV / kR23;
        return std::pow (milliamps, kCellSlope) / kCellOhms;
    }

    inline float cutoffHz (float cellG, bool lowRange) noexcept
    {
        return (1.0f / kFilterR + cellG) / (6.2831853f * (lowRange ? kCLow : kCHigh));
    }
}

/*  The cell's lag. Light frees carriers at a steady rate and they recombine in
    proportion to the square of how many there are:

        dG/dt = speed * (settled^2 - G^2)

    So it reacts quickly in bright light and ever more slowly as it darkens, which
    is the "owww" at the end of a note. */
class Photocell
{
public:
    void prepare (double sampleRate) noexcept
    {
        dt = (float) (1.0 / sampleRate);
        setSpeed (1.0f, 1.0f);
        reset();
    }

    void reset() noexcept { g = 0.0f; }

    // Multiples of the real cell's speed while brightening and dimming.
    void setSpeed (float rise, float fall) noexcept
    {
        riseStep = circuit::kCellSpeed * rise * dt;
        fallStep = circuit::kCellSpeed * fall * dt;
    }

    // Stable at any step size, and settles exactly on its target.
    inline float process (float settled) noexcept
    {
        const float k = settled > g ? riseStep : fallStep;
        g = (g + k * settled * settled) / (1.0f + k * g);
        return g;
    }

    float current() const noexcept { return g; }

private:
    float dt = 1.0f / 48000.0f, riseStep = 0.0f, fallStep = 0.0f, g = 0.0f;
};

} // namespace zt
