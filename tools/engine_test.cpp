// Offline sanity checks for the Zoo-Tron DSP core (no JUCE required).
// Build and run: tools/run-tests.sh (other options in tools/README.md).
#include "dsp/MuTronEngine.h"
#include <cstdio>
#include <cmath>
#include <vector>

static double rms (const std::vector<float>& v, int from)
{
    double s = 0.0; int n = 0;
    for (int i = from; i < (int) v.size(); ++i) { s += (double) v[i] * v[i]; ++n; }
    return std::sqrt (s / std::max (1, n));
}

// Steady-state gain (dB) of one SVF tap at frequency f, cutoff fc, Q.
static double svfGainDb (int tap, double f, double fc, double q, double fs)
{
    const auto c = zt::computeSVFCoeffs (fc, q, fs);
    zt::SVFState st;
    const int N = (int) (fs * 0.5);
    std::vector<float> out (N);
    for (int n = 0; n < N; ++n)
    {
        const float x = (float) std::sin (2.0 * zt::kPi * f * n / fs);
        const auto o = st.process (c, x);
        out[n] = (tap == 0 ? o.lp : tap == 1 ? o.bp : o.hp);
    }
    const double g = rms (out, N / 2) / 0.70710678; // input RMS of unit sine
    return 20.0 * std::log10 (std::max (1e-9, g));
}

int main()
{
    const double fs = 48000.0;
    bool ok = true;

    printf ("== SVF frequency response (fc=1000 Hz, Q=2) ==\n");
    const char* names[3] = { "LowPass ", "BandPass", "HighPass" };
    double f[3] = { 100.0, 1000.0, 8000.0 };
    for (int tap = 0; tap < 3; ++tap)
    {
        printf ("  %s:", names[tap]);
        for (double ff : f) printf ("  %6.0fHz=%+6.1fdB", ff, svfGainDb (tap, ff, 1000.0, 2.0, fs));
        printf ("\n");
    }
    // Expectations: LP passes 100/attenuates 8k; HP opposite; BP peaks at 1k.
    ok &= svfGainDb (0, 100, 1000, 2, fs) > svfGainDb (0, 8000, 1000, 2, fs) + 20.0;
    ok &= svfGainDb (2, 8000, 1000, 2, fs) > svfGainDb (2, 100, 1000, 2, fs) + 20.0;
    ok &= svfGainDb (1, 1000, 1000, 2, fs) > svfGainDb (1, 100, 1000, 2, fs) + 6.0;
    printf ("  -> shapes %s\n\n", ok ? "OK" : "FAIL");

    printf ("== Vactrol dynamics (fast attack, slow level-dependent release) ==\n");
    zt::Vactrol vac; vac.prepare (fs);
    int riseSamps = -1, fallSamps = -1;
    for (int n = 0; n < (int) (fs * 0.02); ++n) { vac.process (1.0f); if (riseSamps < 0 && vac.current() > 0.9f) riseSamps = n; }
    for (int n = 0; n < (int) (fs * 1.0);  ++n) { vac.process (0.0f); if (fallSamps < 0 && vac.current() < 0.1f) fallSamps = n; }
    printf ("  attack to 0.9: %.1f ms   release to 0.1: %.1f ms\n",
            1000.0 * riseSamps / fs, 1000.0 * fallSamps / fs);
    const bool vacOk = (riseSamps > 0 && fallSamps > riseSamps * 5);
    ok &= vacOk;
    printf ("  -> release slower than attack: %s\n\n", vacOk ? "OK" : "FAIL");

    printf ("== Full engine: louder input sweeps further, output stays finite ==\n");
    auto burstPeak = [&] (float amp)
    {
        zt::MuTronEngine eng; eng.prepare (fs, 2);
        eng.setSensitivity (5.0f); eng.setPeak (5.0f);
        eng.setRange (zt::Range::High); eng.setMode (zt::Mode::BandPass);
        eng.setDirection (zt::Direction::Up);
        const int N = 2048; std::vector<float> L (N), R (N);
        float maxEnv = 0.0f, maxAbs = 0.0f; bool finite = true;
        for (int blk = 0; blk < 24; ++blk)
        {
            for (int n = 0; n < N; ++n)
            {
                const int t = blk * N + n;
                const float decay = std::exp (-t / (fs * 0.15f));
                const float s = amp * decay * std::sin (2.0 * zt::kPi * 110.0 * t / fs);
                L[n] = R[n] = s;
            }
            float* ch[2] = { L.data(), R.data() };
            eng.process (ch, 2, N);
            for (int n = 0; n < N; ++n)
            {
                if (! std::isfinite (L[n]) || ! std::isfinite (R[n])) finite = false;
                maxAbs = std::max (maxAbs, std::fabs (L[n]));
            }
            maxEnv = std::max (maxEnv, eng.lastEnvelope());
        }
        printf ("  amp=%.2f -> peak vactrol=%.3f  peak out=%.3f  finite=%s\n",
                amp, maxEnv, maxAbs, finite ? "yes" : "NO");
        ok &= finite;
        return maxEnv;
    };
    const float quiet = burstPeak (0.1f);
    const float loud  = burstPeak (0.9f);
    const bool sweepOk = loud > quiet;
    ok &= sweepOk;
    printf ("  -> louder opens filter more: %s\n\n", sweepOk ? "OK" : "FAIL");

    printf ("== Filter matches the schematic at every sample rate ==\n");
    {
        // Settled output RMS over input RMS, for one tap at one frequency.
        auto gainOf = [] (int tap, double freq, double fc, double q, double rate, double volts)
        {
            const auto c = zt::computeMuTronCoeffs (fc, q, rate);
            zt::MuTronFilterState st;
            const int N = (int) rate;
            std::vector<float> out ((size_t) N);
            for (int n = 0; n < N; ++n)
            {
                const auto o = st.process (c, (float) (volts * std::sin (2.0 * zt::kPi * freq * n / rate)));
                out[(size_t) n] = tap == 0 ? o.lp : tap == 1 ? o.bp : o.hp;
            }
            return rms (out, N / 2) * std::sqrt (2.0) / volts;
        };

        // Peak pot at each end: R9 + Rpot = 12k and 162k, against R5 = 4.7k.
        bool lawOk = true;
        const double rp[2] = { 12.0e3, 162.0e3 };
        for (int end = 0; end < 2; ++end)
        {
            const double q = zt::circuit::peakToQ ((float) end);
            lawOk &= std::fabs (q - (4.7e3 + rp[end]) / 9.4e3) < 0.01;
            const double bpWant = rp[end] / 4.7e3, passWant = 2.0 * rp[end] / (4.7e3 + rp[end]);
            for (double rate : { 88200.0, 96000.0, 192000.0 })
                for (double volts : { 0.01, 0.2 }) // both below clipping
                {
                    const double bp = gainOf (1, 800.0, 800.0, q, rate, volts);
                    const double lp = gainOf (0, 20.0, 800.0, q, rate, volts);
                    const double hp = gainOf (2, 16000.0, 800.0, q, rate, volts);
                    printf ("  Q=%5.2f fs=%6.0f in=%.2fV: BP=%5.2f (want %5.2f)  LP=%.3f HP=%.3f (want %.3f)\n",
                            q, rate, volts, bp, bpWant, lp, hp, passWant);
                    lawOk &= std::fabs (bp / bpWant - 1.0) < 0.01
                          && std::fabs (lp / passWant - 1.0) < 0.01
                          && std::fabs (hp / passWant - 1.0) < 0.01;
                }
        }
        ok &= lawOk;
        printf ("  -> gains match the resistor values: %s\n\n", lawOk ? "OK" : "FAIL");

        printf ("== Clipping stays at the rails and does not depend on sample rate ==\n");
        bool clipOk = true;
        for (double freq : { 400.0, 800.0 }) // off resonance, then on it; fc = 800 Hz, Peak at 10
            for (double volts : { 0.5, 5.0 })
            {
                const double a = gainOf (1, freq, 800.0, 17.73, 96000.0, volts);
                const double b = gainOf (1, freq, 800.0, 17.73, 192000.0, volts);
                printf ("  %3.0f Hz in=%.1fV: BP gain %.3f at 96k, %.3f at 192k\n", freq, volts, a, b);
                clipOk &= std::fabs (a / b - 1.0) < 0.02;
            }

        // Noise far past clipping while the cutoff jumps around every sample.
        // Also checks the solver: hp must satisfy the A2 equation it solved.
        zt::MuTronFilterState st;
        uint32_t rng = 1u;
        auto rnd = [&rng] { rng = rng * 1664525u + 1013904223u; return (float) (rng >> 9) / 8388608.0f; };
        float worst = 0.0f, worstErr = 0.0f; bool finite = true;
        for (int n = 0; n < 400000; ++n)
        {
            const auto c = zt::computeMuTronCoeffs (20.0 * std::pow (2.0, 11.0 * rnd()), 1.78 + 15.9 * rnd(), 96000.0);
            const float x = 60.0f * (rnd() - 0.5f);
            const auto o = st.process (c, x);
            const float v = c.inGain * x - c.k * o.bp - o.lp, a = std::fabs (v);
            const float want = std::copysign (a <= zt::circuit::kKnee ? a
                : zt::circuit::kKnee + (zt::circuit::kRail - zt::circuit::kKnee)
                    * std::tanh ((a - zt::circuit::kKnee) / (zt::circuit::kRail - zt::circuit::kKnee)), v);
            for (float y : { o.lp, o.bp, o.hp }) { finite &= std::isfinite (y); worst = std::max (worst, std::fabs (y)); }
            worstErr = std::max (worstErr, std::fabs (o.hp - want));
        }
        printf ("  abused: worst output %.3f V, worst solver error %.5f V, finite=%s\n", worst, worstErr, finite ? "yes" : "NO");
        clipOk &= finite && worst <= zt::circuit::kRail + 1.0e-3f && worstErr < 0.01f;
        ok &= clipOk;
        printf ("  -> clipping bounded and consistent: %s\n\n", clipOk ? "OK" : "FAIL");
    }

    printf ("== Drive at 0 leaves the filter clean ==\n");
    {
        zt::MuTronEngine eng; eng.prepare (96000.0, 1);
        eng.setSource (zt::Source::Manual); eng.setManual (0.5f); eng.setPeak (10.0f); eng.setDrive (0.0f);
        const int N = 96000; std::vector<float> buf ((size_t) N);
        eng.setRange (zt::Range::High);
        const double fc = 180.0 * std::pow (2.0, 4.25 * 0.5);
        for (int n = 0; n < N; ++n) buf[(size_t) n] = 0.02f * (float) std::sin (2.0 * zt::kPi * fc * n / 96000.0);
        float* ch[1] = { buf.data() };
        eng.process (ch, 1, N);
        float pk = 0.0f;
        for (int n = N / 2; n < N; ++n) pk = std::max (pk, std::fabs (buf[(size_t) n]));
        printf ("  Peak at 10, band-pass at resonance: gain %.2f (want %.2f)\n", pk / 0.02f, 162.0 / 4.7);
        const bool cleanOk = std::fabs (pk / 0.02f / (162.0f / 4.7f) - 1.0f) < 0.01f;
        ok &= cleanOk;
        printf ("  -> engine passes the filter through: %s\n\n", cleanOk ? "OK" : "FAIL");
    }

    printf ("== Detector high-pass tames low-note over-trigger ==\n");
    {
        auto envForTone = [&] (double freq)
        {
            zt::MuTronEngine eng; eng.prepare (fs, 1);
            eng.setSensitivity (5.0f); eng.setPeak (5.0f);
            const int N = 2048; std::vector<float> buf ((size_t) N);
            float maxEnv = 0.0f;
            for (int blk = 0; blk < 16; ++blk)
            {
                for (int n = 0; n < N; ++n)
                    buf[(size_t) n] = 0.3f * (float) std::sin (2.0 * zt::kPi * freq * (blk * N + n) / fs);
                float* ch[1] = { buf.data() };
                eng.process (ch, 1, N);
                maxEnv = std::max (maxEnv, eng.lastEnvelope());
            }
            return maxEnv;
        };
        const float lowEnv = envForTone (50.0);
        const float midEnv = envForTone (300.0);
        printf ("  50 Hz env=%.3f   300 Hz env=%.3f  (identical input level)\n", lowEnv, midEnv);
        const bool hpOk = midEnv > lowEnv;
        ok &= hpOk;
        printf ("  -> lows trigger the sweep less than mids: %s\n\n", hpOk ? "OK" : "FAIL");
    }

    printf ("== LFO source sweeps the filter with no playing ==\n");
    {
        zt::MuTronEngine eng; eng.prepare (fs, 1);
        eng.setSource (zt::Source::Lfo); eng.setLfoShape (0); eng.setLfoRate (4.0f);
        eng.setRange (zt::Range::High); eng.setPeak (5.0f);
        const int N = 1024; std::vector<float> buf ((size_t) N);
        float fcLo = 1.0e9f, fcHi = -1.0e9f;
        for (int blk = 0; blk < 48; ++blk) // ~1 s
        {
            for (int n = 0; n < N; ++n)
                buf[(size_t) n] = 0.1f * (float) std::sin (2.0 * zt::kPi * 220.0 * (blk * N + n) / fs);
            float* ch[1] = { buf.data() };
            eng.process (ch, 1, N);
            fcLo = std::min (fcLo, eng.lastCutoff());
            fcHi = std::max (fcHi, eng.lastCutoff());
        }
        printf ("  LFO @4 Hz cutoff range: %.0f .. %.0f Hz\n", fcLo, fcHi);
        const bool lfoOk = fcHi > fcLo * 1.5f;
        ok &= lfoOk;
        printf ("  -> sweeps on its own: %s\n\n", lfoOk ? "OK" : "FAIL");
    }

    printf ("== Stereo width detunes L/R cutoff ==\n");
    {
        zt::MuTronEngine eng; eng.prepare (fs, 2);
        eng.setSource (zt::Source::Manual); eng.setManual (0.6f); eng.setWidth (1.0f);
        eng.setPeak (6.0f); eng.setMode (zt::Mode::BandPass);
        const int N = 2048; std::vector<float> L ((size_t) N), R ((size_t) N);
        float maxDiff = 0.0f;
        for (int blk = 0; blk < 8; ++blk)
        {
            for (int n = 0; n < N; ++n)
            {
                const float s = 0.3f * (float) std::sin (2.0 * zt::kPi * 500.0 * (blk * N + n) / fs);
                L[(size_t) n] = R[(size_t) n] = s;
            }
            float* ch[2] = { L.data(), R.data() };
            eng.process (ch, 2, N);
            for (int n = 0; n < N; ++n)
                maxDiff = std::max (maxDiff, std::fabs (L[(size_t) n] - R[(size_t) n]));
        }
        printf ("  width=100%%, identical mono in: max|L-R|=%.4f\n", maxDiff);
        const bool wOk = maxDiff > 0.01f;
        ok &= wOk;
        printf ("  -> stereo image diverges: %s\n\n", wOk ? "OK" : "FAIL");
    }

    printf ("%s\n", ok ? "ALL CHECKS PASSED" : "SOME CHECKS FAILED");
    return ok ? 0 : 1;
}
