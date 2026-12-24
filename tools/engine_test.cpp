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
        eng.setGain (5.0f); eng.setPeak (5.0f);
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

    printf ("== Preamp matches the schematic, and clips cleanly ==\n");
    {
        // 120k over 3.3k plus the 1M pot, at each end of the knob.
        bool preOk = true;
        const double want[2] = { 120.0 / 1003.3, 120.0 / 3.3 };
        auto runPreamp = [] (float knob, double freq, double volts, double rate)
        {
            const auto c = zt::computePreampCoeffs (knob, rate);
            zt::PreampState st;
            std::vector<float> out ((size_t) rate);
            for (int n = 0; n < (int) rate; ++n)
                out[(size_t) n] = st.process (c, (float) (volts * std::sin (2.0 * zt::kPi * freq * n / rate)));
            return out;
        };
        for (int end = 0; end < 2; ++end)
            for (double rate : { 88200.0, 192000.0 })
            {
                const double g = rms (runPreamp ((float) end, 1000.0, 0.05, rate), (int) rate / 2) * std::sqrt (2.0) / 0.05;
                printf ("  Gain at %2d, fs=%6.0f: %.3f (want %.3f)\n", end * 10, rate, g, want[end]);
                preOk &= std::fabs (g / want[end] - 1.0) < 0.01;
            }

        // C1 with 3.3k: -3 dB at 10.26 Hz, so 10 Hz keeps 0.698 of the gain.
        const double low = rms (runPreamp (1.0f, 10.0, 0.05, 96000.0), 48000) * std::sqrt (2.0) / 0.05 / want[1];
        printf ("  10 Hz at full Gain: %.3f of midband (want 0.698)\n", low);
        preOk &= std::fabs (low - 0.698) < 0.01;

        float pk = 0.0f; bool finite = true;
        for (float y : runPreamp (1.0f, 1234.0, 4.0, 96000.0)) { finite &= std::isfinite (y); pk = std::max (pk, std::fabs (y)); }
        printf ("  4 V in at full Gain: peak out %.3f V\n", pk);
        preOk &= finite && pk <= zt::circuit::kRail + 1.0e-3f && pk > zt::circuit::kKnee;
        ok &= preOk;
        printf ("  -> gain, low cut and rails: %s\n\n", preOk ? "OK" : "FAIL");
    }

    printf ("== Gain drives loudness and sweep together ==\n");
    {
        auto run = [&] (float knob, float& level)
        {
            zt::MuTronEngine eng; eng.prepare (96000.0, 1);
            eng.setGain (knob); eng.setPeak (0.0f); eng.setDrive (0.0f); eng.setMode (zt::Mode::LowPass);
            std::vector<float> buf (96000);
            for (int n = 0; n < 96000; ++n) buf[(size_t) n] = 0.05f * (float) std::sin (2.0 * zt::kPi * 110.0 * n / 96000.0);
            float* ch[1] = { buf.data() };
            eng.process (ch, 1, 96000);
            level = (float) rms (buf, 48000);
            return eng.lastEnvelope();
        };
        float quietOut = 0.0f, loudOut = 0.0f;
        const float quietEnv = run (4.0f, quietOut), loudEnv = run (8.0f, loudOut);
        printf ("  Gain 4: out %.3f, sweep %.3f   Gain 8: out %.3f, sweep %.3f\n", quietOut, quietEnv, loudOut, loudEnv);
        const bool bothOk = loudOut > quietOut * 2.0f && loudEnv > quietEnv * 2.0f;
        ok &= bothOk;
        printf ("  -> both rise: %s\n\n", bothOk ? "OK" : "FAIL");
    }

    printf ("== Moving Gain does not click ==\n");
    {
        // Jump the knob between blocks on a steady tone; the output may only move
        // a little faster than the tone itself would at the louder setting.
        zt::MuTronEngine eng; eng.prepare (96000.0, 1);
        eng.setSource (zt::Source::Manual); eng.setManual (1.0f); eng.setPeak (0.0f);
        eng.setDrive (0.0f); eng.setMode (zt::Mode::LowPass);
        std::vector<float> buf (4800);
        float last = 0.0f, stepBefore = 0.0f, stepAfter = 0.0f; int t = 0;
        for (int blk = 0; blk < 8; ++blk)
        {
            eng.setGain (blk < 4 ? 4.0f : 7.0f);
            for (auto& s : buf) s = 0.1f * (float) std::cos (2.0 * zt::kPi * 100.0 * t++ / 96000.0);
            float* ch[1] = { buf.data() };
            eng.process (ch, 1, (int) buf.size());
            for (float s : buf)
            {
                float& step = blk == 4 ? stepAfter : stepBefore;
                if (blk > 0 && blk != 5 && blk != 6) step = std::max (step, std::fabs (s - last));
                last = s;
            }
        }
        printf ("  largest step while settled %.5f, while moving %.5f\n", stepBefore, stepAfter);
        const bool clickOk = stepAfter < stepBefore * 1.5f;
        ok &= clickOk;
        printf ("  -> glides: %s\n\n", clickOk ? "OK" : "FAIL");
    }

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
            float slope;
            const float want = zt::circuit::softRail (c.inGain * x - c.k * o.bp - o.lp, slope);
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
        eng.setGain (5.0f);
        const double fc = 180.0 * std::pow (2.0, 4.25 * 0.5);
        for (int n = 0; n < N; ++n) buf[(size_t) n] = 0.01f * (float) std::sin (2.0 * zt::kPi * fc * n / 96000.0);
        float* ch[1] = { buf.data() };
        eng.process (ch, 1, N);
        const float want = 162.0f / 4.7f * zt::circuit::preampGain (0.5f);
        float pk = 0.0f;
        for (int n = N / 2; n < N; ++n) pk = std::max (pk, std::fabs (buf[(size_t) n]));
        printf ("  Peak at 10, band-pass at resonance: gain %.2f (want %.2f)\n", pk / 0.01f, want);
        const bool cleanOk = std::fabs (pk / 0.01f / want - 1.0f) < 0.01f;
        ok &= cleanOk;
        printf ("  -> engine passes the filter through: %s\n\n", cleanOk ? "OK" : "FAIL");
    }

    printf ("== Detector high-pass tames low-note over-trigger ==\n");
    {
        auto envForTone = [&] (double freq)
        {
            zt::MuTronEngine eng; eng.prepare (fs, 1);
            eng.setGain (5.0f); eng.setPeak (5.0f);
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
