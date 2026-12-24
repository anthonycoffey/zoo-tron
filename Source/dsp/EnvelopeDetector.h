#pragma once

#include "OpAmp.h"

#include <cmath>
#include <algorithm>

namespace zt
{
/*  A5 and C9, the Mu-Tron III's envelope detector (docs/CIRCUIT.md).

        A1 output -> C8 -> A5, a half-wave rectifier with 45x gain -> R17 -> C9

    A5 charges C9 through R17 in a millisecond or two. Nothing discharges it but
    R18, which pulls towards -9 V, so the envelope falls almost in a straight line
    until A5 catches it at 0. Between the peaks of a low note it sags, and that
    ripple reaches the filter.

    Down adds R24 in parallel with R14, for 9 dB more sensitivity, and loads C9
    with R21. */

namespace circuit
{
    inline constexpr double kR14 = 22.0e3, kR24 = 12.0e3;  // A1 -> A5
    inline constexpr double kR16 = 1.0e6;                  // A5 feedback
    inline constexpr double kR17 = 330.0, kC9 = 4.7e-6;
    inline constexpr double kR18 = 47.0e3;                 // C9 -> -9 V
    inline constexpr double kR21 = 120.0e3;                // C9 -> A6
    inline constexpr double kC8  = 2.2e-6;
    inline constexpr double kSupply = 9.0;
    inline constexpr double kDownBias = 3.6;               // R19 / R20 divider

    // The most A5 can put on C9: its rail, less D2's drop.
    inline constexpr float kEnvelopeMax = kRail - 0.6f;
}

class EnvelopeDetector
{
public:
    void prepare (double sampleRate) noexcept
    {
        up   = compute (false, sampleRate);
        down = compute (true, sampleRate);
        reset();
    }

    void reset() noexcept { s = v = 0.0f; }

    void setDown (bool shouldBeDown) noexcept { isDown = shouldBeDown; }

    // Takes A1's output and returns the voltage on C9, both in volts.
    inline float process (float volts) noexcept
    {
        const Coeffs& c = isDown ? down : up;

        const float x  = (volts - s) * c.hp; // C8
        const float lp = x + s;
        s = lp + x;

        // A5 and D2 hold their output at the rectified signal, which is never
        // below 0. When C9 is above it D2 is off and only the slow path is left.
        const float target = std::clamp (c.gain * (volts - lp), 0.0f, circuit::kEnvelopeMax);
        if (target > v)
        {
            const float settled = c.chargeTarget * target + c.chargeOffset;
            v = settled + c.charge * (v - settled);
        }
        else
        {
            v = c.fallTo + c.fall * (v - c.fallTo);
        }
        v = std::max (v, 0.0f);
        return v;
    }

    float current() const noexcept { return v; }

private:
    struct Coeffs
    {
        float gain = 0.0f, hp = 0.0f;
        float charge = 0.0f, chargeTarget = 0.0f, chargeOffset = 0.0f;
        float fall = 0.0f, fallTo = 0.0f;
    };

    static Coeffs compute (bool isDown, double fs) noexcept
    {
        using namespace circuit;
        const double rin = isDown ? kR14 * kR24 / (kR14 + kR24) : kR14;
        const double g   = std::tan (0.5 / (rin * kC8 * fs));

        // Conductances on C9, and the current they supply with C9 at 0 V.
        const double slowG = 1.0 / kR18 + (isDown ? 1.0 / kR21 : 0.0);
        const double slowI = -kSupply / kR18 + (isDown ? kDownBias / kR21 : 0.0);
        const double fastG = slowG + 1.0 / kR17;

        Coeffs c;
        c.gain         = (float) (kR16 / rin);
        c.hp           = (float) (g / (1.0 + g));
        c.charge       = (float) std::exp (-fastG / (kC9 * fs));
        c.chargeTarget = (float) (1.0 / (kR17 * fastG));
        c.chargeOffset = (float) (slowI / fastG);
        c.fall         = (float) std::exp (-slowG / (kC9 * fs));
        c.fallTo       = (float) (slowI / slowG);
        return c;
    }

    Coeffs up, down;
    bool   isDown = false;
    float  s = 0.0f; // C8
    float  v = 0.0f; // C9
};

} // namespace zt
