// DSP unit tests (no JUCE). Build: c++ -std=c++17 -O2 -I Source tests/test_dsp.cpp -o dsp_tests
#include "dsp/MeterDSP.h"
#include "dsp/MonitorDSP.h"
#include <cstdio>
#include <random>
#include <string>

using namespace mixscope;

static int failures = 0;
static void check (bool ok, const std::string& name, double value = 0)
{
    std::printf ("%s  %-58s  %.4f\n", ok ? "PASS" : "FAIL", name.c_str(), value);
    if (! ok) ++failures;
}

static const double fs = 48000.0;
static const int block = 512;

template <typename Gen>
static void run (MeterEngine& m, double seconds, Gen gen, bool stereo = true)
{
    std::vector<float> L (block), R (block);
    const long total = (long) (seconds * fs);
    for (long pos = 0; pos < total; pos += block)
    {
        const int n = (int) std::min<long> (block, total - pos);
        for (int i = 0; i < n; ++i) gen (pos + i, L[(size_t) i], R[(size_t) i]);
        m.process (L.data(), stereo ? R.data() : nullptr, n);
    }
}

static bool finite (float v) { return std::isfinite (v); }

int main()
{
    std::mt19937 rng (1234);
    std::normal_distribution<float> nd (0.0f, 0.1f);

    // 1. Silence -------------------------------------------------------------
    {
        MeterEngine m; m.prepare (fs);
        run (m, 2.0, [] (long, float& l, float& r) { l = r = 0.0f; });
        const auto& s = m.snapshot();
        check (s.correlation == 0.0f && ! s.correlationValid, "silence: correlation 0, gated", s.correlation);
        check (finite (s.correlation) && finite (s.balance) && finite (s.width) && finite (s.lufsI)
               && finite (s.vu[0]) && finite (s.crest), "silence: all values finite");
        check (s.lufsM <= -149.0f, "silence: LUFS at floor", s.lufsM);

        // denormal-range input
        run (m, 1.0, [] (long i, float& l, float& r) { l = (i & 1) ? 1e-38f : -1e-38f; r = l; });
        check (finite (s.correlation) && finite (s.lufsS) && s.correlation == 0.0f, "denormal input: stable, gated", s.correlation);
    }

    // 2. Pure mono L == R ------------------------------------------------------
    {
        for (int mode : { 0, 1 })
        {
            MeterEngine m; m.prepare (fs); m.setCorrelationMode (mode);
            run (m, 2.0, [&] (long, float& l, float& r) { l = r = nd (rng); });
            const auto& s = m.snapshot();
            check (s.correlation > 0.9999f, std::string ("mono: correlation +1 (mode ") + std::to_string (mode) + ")", s.correlation);
            check (s.width < 1e-4f && std::abs (s.balance) < 1e-4f, "mono: width 0, balance 0", s.width);
        }
        MonitorProcessor mon; mon.prepare (fs);
        MonitorSettings st; st.mono = true;
        bool identical = true;
        std::vector<float> L (block), R (block), L0 (block);
        for (int b = 0; b < 50; ++b)
        {
            for (int i = 0; i < block; ++i) { L[i] = R[i] = L0[i] = nd (rng); }
            mon.process (L.data(), R.data(), nullptr, nullptr, block, st, false);
            for (int i = 0; i < block; ++i) identical &= (L[i] == L0[i] && R[i] == L0[i]);
        }
        check (identical, "mono: MONO switch leaves L==R signal bit-identical");
    }

    // 3. Pure anti-phase L == -R -------------------------------------------------
    {
        for (int mode : { 0, 1 })
        {
            MeterEngine m; m.prepare (fs); m.setCorrelationMode (mode);
            run (m, 2.0, [&] (long, float& l, float& r) { l = nd (rng); r = -l; });
            const auto& s = m.snapshot();
            check (s.correlation < -0.9999f, std::string ("anti-phase: correlation -1 (mode ") + std::to_string (mode) + ")", s.correlation);
            check (s.phaseWarning, "anti-phase: phase warning raised");
        }
        MonitorProcessor mon; mon.prepare (fs);
        MonitorSettings st; st.mono = true;
        std::vector<float> L (block), R (block);
        double maxOut = 0;
        for (int b = 0; b < 50; ++b)
        {
            for (int i = 0; i < block; ++i) { L[i] = nd (rng); R[i] = -L[i]; }
            mon.process (L.data(), R.data(), nullptr, nullptr, block, st, false);
            if (b > 4) for (int i = 0; i < block; ++i) maxOut = std::max (maxOut, (double) std::abs (L[i]));
        }
        check (maxOut == 0.0, "anti-phase: MONO cancels to silence", maxOut);
    }

    // 4. Single-sample spike ----------------------------------------------------
    {
        MeterEngine m; m.prepare (fs); m.setVuReferenceDb (-18.0f);
        float vuMax = -200;
        std::vector<float> L (block, 0.0f), R (block, 0.0f);
        for (int b = 0; b < 100; ++b)
        {
            std::fill (L.begin(), L.end(), 0.0f); std::fill (R.begin(), R.end(), 0.0f);
            if (b == 10) { L[100] = 1.0f; R[100] = 1.0f; }
            m.process (L.data(), R.data(), block);
            vuMax = std::max (vuMax, m.snapshot().vu[0].load());
        }
        const auto& s = m.snapshot();
        check (std::abs (s.maxPeak[0]) < 0.01f, "spike: peak max catches 0 dBFS single sample", s.maxPeak[0]);
        check (s.clip[0], "spike: clip latched at 0 dBFS ceiling");
        check (vuMax < -40.0f, "spike: VU stays calm (< -40 VU)", vuMax);
    }

    // 5. VU calibration & ballistics ----------------------------------------------
    {
        MeterEngine m; m.prepare (fs); m.setVuReferenceDb (-18.0f);
        const double A = dbToLin (-18.0);
        long t99 = -1; long n = 0;
        const double target = 1.0; // linear, relative
        std::vector<float> L (64), R (64);
        while (n < (long) fs * 2)
        {
            for (int i = 0; i < 64; ++i) { L[i] = R[i] = (float) (A * std::sin (2 * kPi * 1000.0 * (n + i) / fs)); }
            m.process (L.data(), R.data(), 64);
            n += 64;
            const double lin = dbToLin (m.snapshot().vu[0]);
            if (t99 < 0 && lin >= 0.99 * target) t99 = n;
        }
        const float vu = m.snapshot().vu[0];
        check (std::abs (vu) < 0.15f, "VU: -18 dBFS sine reads 0 VU", vu);
        const double ms = t99 * 1000.0 / fs;
        check (ms > 240 && ms < 360, "VU: rise to 99 % in ~300 ms", ms);
    }

    // 6. LUFS: stereo 1 kHz sine at -23 dBFS reads -23 LUFS --------------------------
    {
        MeterEngine m; m.prepare (fs);
        const double A = dbToLin (-23.0);
        run (m, 10.0, [&] (long i, float& l, float& r) { l = r = (float) (A * std::sin (2 * kPi * 1000.0 * i / fs)); });
        const auto& s = m.snapshot();
        check (std::abs (s.lufsI + 23.0f) < 0.1f, "LUFS: integrated -23 (sine -23 dBFS)", s.lufsI);
        check (std::abs (s.lufsS + 23.0f) < 0.1f, "LUFS: short-term -23", s.lufsS);
        check (std::abs (s.lufsM + 23.0f) < 0.1f, "LUFS: momentary -23", s.lufsM);
        check (std::abs (s.crest - 3.01f) < 0.1f, "crest factor of sine = 3.01 dB", s.crest);
    }

    // 7. LRA: EBU Tech 3342 case 1 (20 s @ -20, 20 s @ -30) = 10 LU ------------------
    {
        MeterEngine m; m.prepare (fs);
        const double A1 = dbToLin (-20.0), A2 = dbToLin (-30.0);
        run (m, 40.0, [&] (long i, float& l, float& r)
        {
            const double A = i < (long) (20 * fs) ? A1 : A2;
            l = r = (float) (A * std::sin (2 * kPi * 1000.0 * i / fs));
        });
        const float lra = m.snapshot().lra;
        check (std::abs (lra - 10.0f) < 1.0f, "LRA: EBU 3342 case 1 = 10 +/-1 LU", lra);
    }

    // 8. True peak: fs/4 sine at 45 deg (samples at -3 dB, true peak 0 dB) ------------
    for (double rate : { 44100.0, 48000.0, 96000.0 })
    {
        MeterEngine m; m.prepare (rate);
        std::vector<float> L (block), R (block);
        for (long pos = 0; pos < (long) rate; pos += block)
        {
            for (int i = 0; i < block; ++i)
                L[i] = R[i] = (float) std::sin (2 * kPi * 0.25 * (pos + i) + kPi / 4);
            m.process (L.data(), R.data(), block);
        }
        const auto& s = m.snapshot();
        check (std::abs (s.maxPeak[0] + 3.01f) < 0.05f, "true peak: sample peak -3.01 dB @" + std::to_string ((int) rate), s.maxPeak[0]);
        // 2x oversampling at 96k is coarser (ITU allows it); tolerance accordingly
        const float tol = rate < 96000 ? 0.3f : 1.0f;
        check (std::abs (s.truePeakMax) < tol, "true peak: ~0 dBTP @" + std::to_string ((int) rate), s.truePeakMax);
    }

    // 9. Uncorrelated noise ------------------------------------------------------------
    {
        MeterEngine m; m.prepare (fs);
        run (m, 3.0, [&] (long, float& l, float& r) { l = nd (rng); r = nd (rng); });
        const auto& s = m.snapshot();
        check (std::abs (s.correlation) < 0.1f, "uncorrelated: correlation ~0", s.correlation);
        check (std::abs (s.width - 0.5f) < 0.06f, "uncorrelated: width ~50 %", s.width);
    }

    // 10. Balance: left only ------------------------------------------------------------
    {
        MeterEngine m; m.prepare (fs);
        run (m, 1.0, [&] (long, float& l, float& r) { l = nd (rng); r = 0.0f; });
        check (m.snapshot().balance < -0.99f, "balance: left-only signal = full left", m.snapshot().balance);
    }

    // 11. Monitor: bit-transparent at rest, DIM, MUTE, render bypass -----------------------
    {
        MonitorProcessor mon; mon.prepare (fs);
        MonitorSettings off;
        std::vector<float> L (block), R (block), L0 (block), R0 (block);
        bool same = true;
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < block; ++i) { L[i] = L0[i] = nd (rng); R[i] = R0[i] = nd (rng); }
            mon.process (L.data(), R.data(), nullptr, nullptr, block, off, false);
            for (int i = 0; i < block; ++i) same &= (L[i] == L0[i] && R[i] == R0[i]);
        }
        check (same, "monitor: all off = bit-transparent");

        MonitorSettings dim; dim.dim = true; dim.dimDb = -20.0f;
        for (int b = 0; b < 10; ++b)
        {
            std::fill (L.begin(), L.end(), 1.0f); std::fill (R.begin(), R.end(), 1.0f);
            mon.process (L.data(), R.data(), nullptr, nullptr, block, dim, false);
        }
        check (std::abs (L[block - 1] - 0.1f) < 1e-5f, "monitor: DIM -20 dB = x0.1", L[block - 1]);

        MonitorSettings mute; mute.mute = true;
        for (int b = 0; b < 10; ++b)
        {
            std::fill (L.begin(), L.end(), 1.0f); std::fill (R.begin(), R.end(), 1.0f);
            mon.process (L.data(), R.data(), nullptr, nullptr, block, mute, false);
        }
        check (L[block - 1] == 0.0f, "monitor: MUTE = silence", L[block - 1]);

        std::fill (L.begin(), L.end(), 0.5f); std::fill (R.begin(), R.end(), 0.5f);
        mon.process (L.data(), R.data(), nullptr, nullptr, block, mute, true);
        check (L[0] == 0.5f && L[block - 1] == 0.5f, "monitor: render bypass ignores MUTE instantly", L[0]);

        // SIDE solo of mono material = silence
        MonitorProcessor mon2; mon2.prepare (fs);
        MonitorSettings side; side.side = true;
        double mx = 0;
        for (int b = 0; b < 20; ++b)
        {
            for (int i = 0; i < block; ++i) L[i] = R[i] = nd (rng);
            mon2.process (L.data(), R.data(), nullptr, nullptr, block, side, false);
            if (b > 3) for (int i = 0; i < block; ++i) mx = std::max (mx, (double) std::abs (L[i]));
        }
        check (mx == 0.0, "monitor: SIDE solo of mono = silence", mx);

        // LOW check attenuates 2 kHz strongly
        MonitorProcessor mon3; mon3.prepare (fs);
        MonitorSettings low; low.low = true; low.lowHz = 120.0f;
        double pk = 0; long n = 0;
        for (int b = 0; b < 100; ++b)
        {
            for (int i = 0; i < block; ++i) { L[i] = R[i] = (float) std::sin (2 * kPi * 2000.0 * (n + i) / fs); }
            n += block;
            mon3.process (L.data(), R.data(), nullptr, nullptr, block, low, false);
            if (b > 50) for (int i = 0; i < block; ++i) pk = std::max (pk, (double) std::abs (L[i]));
        }
        check (linToDb (pk) < -60.0f, "monitor: LOW 120 Hz kills 2 kHz (< -60 dB)", linToDb (pk));

        // REF replaces the mix
        MonitorProcessor mon4; mon4.prepare (fs);
        MonitorSettings ref; ref.ref = true;
        std::vector<float> rL (block, 0.25f), rR (block, -0.25f);
        for (int b = 0; b < 10; ++b)
        {
            std::fill (L.begin(), L.end(), 0.9f); std::fill (R.begin(), R.end(), 0.9f);
            mon4.process (L.data(), R.data(), rL.data(), rR.data(), block, ref, false);
        }
        check (std::abs (L[block - 1] - 0.25f) < 1e-6f && std::abs (R[block - 1] + 0.25f) < 1e-6f, "monitor: REF outputs reference", L[block - 1]);
    }

    // 12. Mono bus (R == nullptr) ------------------------------------------------------
    {
        MeterEngine m; m.prepare (fs);
        const double A = dbToLin (-23.0);
        run (m, 5.0, [&] (long i, float& l, float& r) { l = r = (float) (A * std::sin (2 * kPi * 1000.0 * i / fs)); }, false);
        const auto& s = m.snapshot();
        check (s.correlation > 0.9999f, "mono bus: correlation +1", s.correlation);
        check (std::abs (s.lufsI + 26.01f) < 0.1f, "mono bus: single-channel LUFS (-26)", s.lufsI);
    }

    std::printf ("\n%s (%d failure%s)\n", failures == 0 ? "ALL TESTS PASSED" : "TESTS FAILED", failures, failures == 1 ? "" : "s");
    return failures == 0 ? 0 : 1;
}
