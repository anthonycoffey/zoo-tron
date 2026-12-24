#pragma once

#include "StateVariableFilter.h"

#include <cmath>
#include <algorithm>

namespace zt
{
/*  The Mu-Tron III filter: A2, A3 and A4 of the schematic in docs/CIRCUIT.md.

        A2 (summer)      hp = rail (G * in - k * bp - lp)
        A3 (integrator)  bp' = w * hp,   bp held within the rails
        A4 (integrator)  lp' = w * bp,   lp held within the rails

    Signals are in volts. A3 inverts in the hardware; bp is kept positive here so
    the wet/dry mix behaves the same in every mode. */

namespace circuit
{
    inline constexpr float kR5      = 4.7e3f;   // A1 output -> A2 +
    inline constexpr float kR9      = 12.0e3f;  // in series with the Peak pot
    inline constexpr float kPeakPot = 150.0e3f;

    // How far a 4558 swings on +/-9 V, and where A2 starts to bend. Typical
    // figures, not measured on a pedal.
    inline constexpr float kRail = 7.5f;
    inline constexpr float kKnee = 6.5f;

    // Volts at 0 dBFS. The schematic can't supply this one: it is a choice.
    // +12 dBu is a common full-scale level for instrument inputs.
    inline constexpr float kVoltsPerFullScale = 4.36f;

    // Audio-taper pot: 15% of its resistance at half rotation.
    inline float logTaper (float t) noexcept
    {
        constexpr float base = 32.11f; // (1 / 0.15 - 1)^2
        return (std::pow (base, std::clamp (t, 0.0f, 1.0f)) - 1.0f) / (base - 1.0f);
    }

    inline float peakResistance (float knob0to1) noexcept
    {
        return kR9 + kPeakPot * logTaper (knob0to1);
    }

    // Q = (R5 + Rp) / 2 R5, so 1.78 to 17.7.
    inline float peakToQ (float knob0to1) noexcept
    {
        return (kR5 + peakResistance (knob0to1)) / (2.0f * kR5);
    }
}

struct MuTronFilterCoeffs
{
    float g = 0.0f;       // integrator gain, tan (pi fc / fs)
    float k = 1.0f;       // damping, 1 / Q
    float inGain = 1.0f;  // 2 Rp / (R5 + Rp), which is the same as 2 - k
    float d = 1.0f;       // 1 / (1 + g (g + k))
};

inline MuTronFilterCoeffs computeMuTronCoeffs (double cutoffHz, double q, double sampleRate) noexcept
{
    cutoffHz = std::clamp (cutoffHz, 20.0, sampleRate * 0.49);
    const double g = std::tan (kPi * cutoffHz / sampleRate);
    const double k = 1.0 / std::max (0.51, q);
    return { (float) g, (float) k, (float) (2.0 - k), (float) (1.0 / (1.0 + g * (g + k))) };
}

struct MuTronFilterState
{
    float s1 = 0.0f, s2 = 0.0f; // trapezoidal integrator states

    void reset() noexcept { s1 = s2 = 0.0f; }

    /*  One sample, input in volts. While every op-amp is clear of its rails this
        is exactly the linear filter, so resonance is not eroded and does not
        depend on the sample rate. Otherwise the loop is solved with the limits in
        place. */
    inline SVFOutputs process (const MuTronFilterCoeffs& c, float volts) noexcept
    {
        const float in = c.inGain * volts;

        float hp = (in - (c.k + c.g) * s1 - s2) * c.d;
        float bp = s1 + c.g * hp;
        float lp = s2 + c.g * bp;

        if (std::fabs (hp) > circuit::kKnee || std::fabs (bp) > circuit::kRail || std::fabs (lp) > circuit::kRail)
        {
            hp = solveClipped (c, in, hp);
            bp = clampToRail (s1 + c.g * hp);
            lp = clampToRail (s2 + c.g * bp);
        }

        s1 = bp + c.g * hp;
        s2 = lp + c.g * bp;
        return { lp, bp, hp };
    }

private:
    // An integrator simply stops at the rail, so a hard clamp is both the right
    // model and independent of the sample rate. A curve here would leak a little
    // of the stored charge on every sample.
    static inline float clampToRail (float v) noexcept
    {
        return std::clamp (v, -circuit::kRail, circuit::kRail);
    }

    // A2 has no memory, so it can have a rounded knee.
    static inline float summerOut (float v, float& slope) noexcept
    {
        constexpr float room = circuit::kRail - circuit::kKnee;
        const float a = std::fabs (v);
        if (a <= circuit::kKnee) { slope = 1.0f; return v; }
        const float t = std::tanh ((a - circuit::kKnee) / room);
        slope = 1.0f - t * t;
        return std::copysign (circuit::kKnee + room * t, v);
    }

    /*  Finds hp where hp = summerOut (in - k bp (hp) - lp (hp)). The mismatch only
        ever rises with hp, so there is exactly one answer and it lies between the
        rails: Newton, falling back to bisection, cannot miss it. */
    inline float solveClipped (const MuTronFilterCoeffs& c, float in, float guess) const noexcept
    {
        float lo = -circuit::kRail, hi = circuit::kRail;
        float hp = std::clamp (guess, lo, hi);

        for (int i = 0; i < 24; ++i)
        {
            const float bpRaw = s1 + c.g * hp;
            const float bp    = clampToRail (bpRaw);
            const float lpRaw = s2 + c.g * bp;
            const float lp    = clampToRail (lpRaw);

            float slope = 1.0f;
            const float mismatch = hp - summerOut (in - c.k * bp - lp, slope);
            if (mismatch > 0.0f) hi = hp; else lo = hp;

            const float dbp = (std::fabs (bpRaw) < circuit::kRail) ? c.g : 0.0f;
            const float dlp = (std::fabs (lpRaw) < circuit::kRail) ? c.g * dbp : 0.0f;
            float next = hp - mismatch / (1.0f + slope * (c.k * dbp + dlp));
            if (! (next >= lo && next <= hi)) next = 0.5f * (lo + hi);

            const float moved = std::fabs (next - hp);
            hp = next;
            if (moved < 1.0e-5f) break;
        }
        return hp;
    }
};

} // namespace zt
