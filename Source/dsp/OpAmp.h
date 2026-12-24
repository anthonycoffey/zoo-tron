#pragma once

#include <cmath>
#include <algorithm>

namespace zt
{
/*  What the circuit stages share: the voltage scale, the 4558's output limits and
    the taper of the pots. None of these are on the schematic (docs/CIRCUIT.md);
    they are typical figures, not measured on a pedal. */

namespace circuit
{
    // How far a 4558 swings on +/-9 V, and where it starts to bend.
    inline constexpr float kRail = 7.5f;
    inline constexpr float kKnee = 6.5f;

    // Volts at 0 dBFS, in and out. In: a track recorded at a normal level plays the
    // part of a hot guitar, which puts the sweep across the whole Gain knob. Out:
    // set so that the default patch comes out about as loud as it went in.
    inline constexpr float kInputVolts  = 1.0f;
    inline constexpr float kOutputVolts = 1.1f;

    // Audio-taper pot: 15% of its resistance at half rotation.
    inline float logTaper (float t) noexcept
    {
        constexpr float base = 32.11f; // (1 / 0.15 - 1)^2
        return (std::pow (base, std::clamp (t, 0.0f, 1.0f)) - 1.0f) / (base - 1.0f);
    }

    // Output of an amplifier stage with no memory: straight up to the knee, then
    // rounding off into the rail. slope receives its derivative.
    inline float softRail (float v, float& slope) noexcept
    {
        constexpr float room = kRail - kKnee;
        const float a = std::fabs (v);
        if (a <= kKnee) { slope = 1.0f; return v; }
        const float t = std::tanh ((a - kKnee) / room);
        slope = 1.0f - t * t;
        return std::copysign (kKnee + room * t, v);
    }

    // The integral of softRail, for anti-aliasing.
    inline double softRailIntegral (double v) noexcept
    {
        constexpr double knee = kKnee, room = kRail - kKnee;
        const double a = std::fabs (v);
        if (a <= knee) return 0.5 * v * v;
        const double u = (a - knee) / room;
        const double logCosh = u + std::log1p (std::exp (-2.0 * u)) - 0.6931471805599453;
        return 0.5 * knee * knee + knee * (a - knee) + room * room * logCosh;
    }
}

} // namespace zt
