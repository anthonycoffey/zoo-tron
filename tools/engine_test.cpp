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

    printf ("== Opto: cutoff range, sweep and lag ==\n");
    {
        bool optoOk = true;
        auto near = [] (double got, double want, double tol) { return std::fabs (got / want - 1.0) < tol; };

        // Silence, straight from the resistors and capacitors: 1 / (2 pi 220k C).
        const double floorHi = 1.0 / (2.0 * zt::kPi * 220.0e3 * 1800e-12), floorLo = 1.0 / (2.0 * zt::kPi * 220.0e3 * 4000e-12);
        for (bool low : { false, true })
            for (bool down : { false, true })
            {
                zt::MuTronEngine eng; eng.prepare (96000.0, 1);
                eng.setRange (low ? zt::Range::Low : zt::Range::High);
                eng.setDirection (down ? zt::Direction::Down : zt::Direction::Up);
                std::vector<float> buf (96000);
                float* ch[1] = { buf.data() };
                eng.process (ch, 1, 96000);
                const float rest = eng.lastCutoff();
                for (int n = 0; n < 96000; ++n) buf[(size_t) n] = 0.9f * (float) std::sin (2.0 * zt::kPi * 440.0 * n / 96000.0);
                eng.process (ch, 1, 96000);
                const float played = eng.lastCutoff();
                printf ("  %-4s %-4s: at rest %5.0f Hz, playing hard %5.0f Hz\n", low ? "Low" : "High", down ? "Down" : "Up", rest, played);
                if (! down) optoOk &= near (rest, low ? floorLo : floorHi, 0.01) && played > rest * 8.0f;
                else        optoOk &= rest > played * 4.0f;
            }

        // The cell itself, against the figures it is meant to have.
        for (double rate : { 88200.0, 192000.0 })
        {
            zt::Photocell cell; cell.prepare (rate);
            const float bright = zt::circuit::cellConductance (0.01f * zt::circuit::kR23); // 10 mA
            int rise = 0; while (cell.process (bright) < 0.632f * bright) ++rise;
            for (int n = 0; n < (int) rate; ++n) cell.process (bright);
            const double lit = 1.0 / cell.current();
            int fall = 0; while (cell.process (0.0f) > 1.0e-5f) ++fall;
            int fall2 = 0; while (cell.process (0.0f) > 0.5e-5f) ++fall2;
            printf ("  cell at 10 mA, fs=%6.0f: %.1fk lit, rises in %.1f ms, dark to 100k in %.0f ms, on to 200k in %.0f ms more\n",
                    rate, lit * 1.0e-3, 1000.0 * rise / rate, 1000.0 * fall / rate, 1000.0 * fall2 / rate);
            optoOk &= near (lit, 30.0e3 * std::pow (10.0, -0.8), 0.01) && near (fall / rate, 0.035, 0.1)
                   && rise / rate < 0.003 && fall2 > fall;
        }
        ok &= optoOk;
        printf ("  -> opto: %s\n\n", optoOk ? "OK" : "FAIL");
    }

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
        printf ("  amp=%.2f -> peak envelope=%.3f  peak out=%.3f  finite=%s\n",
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

    printf ("== Envelope detector follows the circuit ==\n");
    {
        // C9 computed the slow way: tiny steps through the circuit's own currents.
        auto reference = [] (const std::vector<double>& in, double rate, bool down)
        {
            const int sub = 32;
            const double rin = down ? 22.0e3 * 12.0e3 / 34.0e3 : 22.0e3, dt = 1.0 / (rate * sub);
            double c8 = 0.0, c9 = 0.0, prev = 0.0;
            std::vector<double> out;
            for (double x : in)
            {
                for (int i = 1; i <= sub; ++i)
                {
                    const double a1 = prev + (x - prev) * i / sub;
                    const double current = (a1 - c8) / rin;
                    c8 += dt * current / 2.2e-6;
                    const double a5 = std::clamp (current * 1.0e6, 0.0, (double) zt::circuit::kEnvelopeMax);
                    double amps = -(c9 + 9.0) / 47.0e3;
                    if (a5 > c9) amps += (a5 - c9) / 330.0;
                    if (down)    amps += (3.6 - c9) / 120.0e3;
                    c9 = std::max (0.0, c9 + dt * amps / 4.7e-6);
                }
                prev = x;
                out.push_back (c9);
            }
            return out;
        };

        bool detOk = true;
        for (bool down : { false, true })
        {
            for (double rate : { 88200.0, 192000.0 })
            {
                // Low E at two levels, then silence.
                std::vector<double> in;
                for (int n = 0; n < (int) (rate * 0.7); ++n)
                {
                    const double t = n / rate, amp = t < 0.2 ? 0.03 : t < 0.4 ? 0.1 : 0.0;
                    in.push_back (amp * std::sin (2.0 * zt::kPi * 82.41 * t));
                }
                const auto want = reference (in, rate, down);
                zt::EnvelopeDetector det; det.prepare (rate); det.setDown (down);
                double worst = 0.0, top = 0.0, lo = 9.0, hi = 0.0;
                for (size_t n = 0; n < in.size(); ++n)
                {
                    const double got = det.process ((float) in[n]);
                    worst = std::max (worst, std::fabs (got - want[n]));
                    top = std::max (top, got);
                    if (n > (size_t) (rate * 0.35) && n < (size_t) (rate * 0.4)) { lo = std::min (lo, got); hi = std::max (hi, got); }
                }
                printf ("  %-4s fs=%6.0f: peak %.2f V, ripple %.2f V, worst error %.3f V\n", down ? "Down" : "Up", rate, top, hi - lo, worst);
                detOk &= worst < 0.03 && hi - lo > 0.2;
            }

            // Fall time from full, against the RC answer.
            zt::EnvelopeDetector det; det.prepare (96000.0); det.setDown (down);
            for (int n = 0; n < 48000; ++n) det.process (0.5f * (float) std::sin (2.0 * zt::kPi * 1000.0 * n / 96000.0));
            const double from = det.current();
            const double r = down ? 47.0e3 * 120.0e3 / 167.0e3 : 47.0e3, to = down ? -r * (9.0 / 47.0e3 - 3.6 / 120.0e3) : -9.0;
            int n = 0; while (det.process (0.0f) > 0.1f && n < 96000) ++n;
            const double wantMs = 1000.0 * r * 4.7e-6 * std::log ((from - to) / (0.1 - to)), gotMs = n / 96.0;
            printf ("  %-4s falls from %.2f V to 0.1 V in %.0f ms (want %.0f)\n", down ? "Down" : "Up", from, gotMs, wantMs);
            detOk &= std::fabs (gotMs / wantMs - 1.0) < 0.05;
        }

        // Half-wave: a push one way moves it, the other way does nothing.
        zt::EnvelopeDetector pos, neg; pos.prepare (96000.0); neg.prepare (96000.0);
        float posV = 0.0f, negV = 0.0f;
        for (int n = 0; n < 200; ++n) { posV = pos.process (0.1f); negV = neg.process (-0.1f); }
        printf ("  one-way push: %.2f V, the other way: %.2f V\n", posV, negV);
        detOk &= posV > 1.0f && std::fabs (negV) < 1.0e-6f;
        ok &= detOk;
        printf ("  -> detector: %s\n\n", detOk ? "OK" : "FAIL");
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
        const float quietEnv = run (4.0f, quietOut), loudEnv = run (6.0f, loudOut);
        printf ("  Gain 4: out %.3f, sweep %.3f   Gain 6: out %.3f, sweep %.3f\n", quietOut, quietEnv, loudOut, loudEnv);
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
        float* ch[1] = { buf.data() };
        eng.process (ch, 1, N); // silence, while the photocell settles
        const double fc = eng.lastCutoff();
        for (int n = 0; n < N; ++n) buf[(size_t) n] = 0.01f * (float) std::sin (2.0 * zt::kPi * fc * n / 96000.0);
        eng.process (ch, 1, N);
        const float want = 162.0f / 4.7f * zt::circuit::preampGain (0.5f) * zt::circuit::kInputVolts / zt::circuit::kOutputVolts;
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
            eng.setGain (0.0f); eng.setPeak (5.0f); eng.setContour (90.0f);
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
        printf ("  -> with Contour at 90 Hz, lows trigger the sweep less than mids: %s\n\n", hpOk ? "OK" : "FAIL");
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
