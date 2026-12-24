#pragma once

#include "OpAmp.h"

#include <cmath>

namespace zt
{
/*  A1, the Mu-Tron III's input stage: the Gain pot, R2, C1 and R4 of the schematic
    in docs/CIRCUIT.md. It feeds both the filter and the envelope detector, so Gain
    sets loudness, distortion and sweep depth together.

    Signals are in volts. A1 inverts in the hardware; the sign is dropped here so
    that the wet/dry mix does not cancel. C3 (10 pF) is left out: it only acts
    above 130 kHz. */

namespace circuit
{
    inline constexpr float kGainPot = 1.0e6f;
    inline constexpr float kR2      = 3.3e3f;
    inline constexpr float kR4      = 120.0e3f;
    inline constexpr float kC1      = 4.7e-6f;

    // Gain pot plus R2. The pot is a reverse-log part, so it falls as you turn up.
    inline float gainResistance (float knob0to1) noexcept
    {
        return kR2 + kGainPot * logTaper (1.0f - knob0to1);
    }

    // 0.12 to 36.4
    inline float preampGain (float knob0to1) noexcept
    {
        return kR4 / gainResistance (knob0to1);
    }
}

struct PreampCoeffs
{
    float gain = 1.0f; // R4 / (R2 + pot)
    float hp   = 0.0f; // C1's high-pass, as a trapezoidal one-pole; 10 Hz at most
};

inline PreampCoeffs computePreampCoeffs (float knob0to1, double sampleRate) noexcept
{
    const double rc = (double) circuit::gainResistance (knob0to1) * circuit::kC1;
    const double g  = std::tan (0.5 / (rc * sampleRate));
    return { circuit::preampGain (knob0to1), (float) (g / (1.0 + g)) };
}

struct PreampState
{
    float  s  = 0.0f; // C1
    double x1 = 0.0;  // last sample into the clipper
    double f1 = 0.0;  // softRailIntegral (x1)

    void reset() noexcept { s = 0.0f; x1 = f1 = 0.0; }

    inline float process (const PreampCoeffs& c, float volts) noexcept
    {
        const float v  = (volts - s) * c.hp;
        const float lp = v + s;
        s = lp + v;

        // With up to 31 dB of gain this can clip hard, so it is anti-aliased the
        // same way as the Drive stage (first-order ADAA). In double precision,
        // because the integral gets large while its differences stay small.
        const double x  = (double) c.gain * (volts - lp);
        const double f  = circuit::softRailIntegral (x);
        const double dx = x - x1;
        float slope;
        const float y = std::fabs (dx) < 1.0e-6
            ? circuit::softRail ((float) (0.5 * (x + x1)), slope)
            : (float) ((f - f1) / dx);
        x1 = x;
        f1 = f;
        return y;
    }
};

} // namespace zt
