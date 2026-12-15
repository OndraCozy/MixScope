// MixScope Monitor - monitor control section (MONO / DIM / MUTE / LOW / SIDE / REF)
// When every control is off the audio is passed through untouched (bit-transparent).
#pragma once

#include "MeterDSP.h"

namespace mixscope
{

class LinearSmoother
{
public:
    void prepare (double fs, double seconds) { rampLen = std::max (1, (int) (fs * seconds)); }
    void snap (float v) noexcept { current = target = v; remaining = 0; }
    void setTarget (float t) noexcept
    {
        if (t == target) return;
        target = t;
        step = (target - current) / (float) rampLen;
        remaining = rampLen;
    }
    inline float next() noexcept
    {
        if (remaining > 0) { current += step; if (--remaining == 0) current = target; }
        return current;
    }
    bool isActive() const noexcept { return remaining > 0; }
    float getCurrent() const noexcept { return current; }
    float getTarget() const noexcept { return target; }

private:
    float current = 0, target = 0, step = 0;
    int rampLen = 960, remaining = 0;
};

struct MonitorSettings
{
    bool mono = false, side = false, low = false, dim = false, mute = false, ref = false;
    float dimDb = -20.0f, lowHz = 120.0f, refGainDb = 0.0f;
};

class MonitorProcessor
{
public:
    void prepare (double sampleRate)
    {
        fs = sampleRate;
        for (auto* s : { &monoS, &sideS, &lowS, &refS, &gainS }) s->prepare (fs, 0.02);
        refGainS.prepare (fs, 0.05);
        refGainS.snap (1.0f);
        snapToRest();
        designLow (lowHz);
        resetFilters();
    }

    // L/R are processed in place. R == nullptr -> mono bus. refL == nullptr -> no reference.
    void process (float* L, float* R, const float* refL, const float* refR, int n,
                  const MonitorSettings& s, bool bypass) noexcept
    {
        if (bypass) { snapToRest(); return; }

        const bool refAvail = refL != nullptr;
        if (! refAvail && refS.getCurrent() > 0.0f) refS.snap (0.0f);

        monoS.setTarget (s.mono ? 1.0f : 0.0f);
        sideS.setTarget (s.side ? 1.0f : 0.0f);
        refS.setTarget (s.ref && refAvail ? 1.0f : 0.0f);
        gainS.setTarget (s.mute ? 0.0f : (s.dim ? (float) dbToLin (s.dimDb) : 1.0f));
        refGainS.setTarget ((float) dbToLin (std::clamp (s.refGainDb, -36.0f, 36.0f)));

        if (s.lowHz != lowHz) designLow (s.lowHz);
        const bool lowStarting = lowS.getCurrent() == 0.0f && s.low;
        lowS.setTarget (s.low ? 1.0f : 0.0f);
        if (lowStarting) resetFilters();

        if (atRest()) { refGainS.snap (refGainS.getTarget()); return; }

        const float* rR = refR != nullptr ? refR : refL;

        for (int i = 0; i < n; ++i)
        {
            float l = L[i];
            float r = R != nullptr ? R[i] : l;

            const float ra = refS.next(), rg = refGainS.next();
            if (ra > 0.0f)
            {
                const float rl = refL[i] * rg, rr = rR[i] * rg;
                l += (rl - l) * ra;
                r += (rr - r) * ra;
            }

            const float sa = sideS.next();
            if (sa > 0.0f)
            {
                const float sd = (l - r) * 0.5f;
                l += (sd - l) * sa;
                r += (sd - r) * sa;
            }

            const float ma = monoS.next();
            if (ma > 0.0f)
            {
                const float m = (l + r) * 0.5f;   // -6 dB sum: L==R unchanged, L==-R cancels
                l += (m - l) * ma;
                r += (m - r) * ma;
            }

            const float la = lowS.next();
            if (la > 0.0f)
            {
                const float lf = (float) lp[0][1].process (lp[0][0].process (l));
                const float rf = (float) lp[1][1].process (lp[1][0].process (r));
                l += (lf - l) * la;
                r += (rf - r) * la;
            }

            const float g = gainS.next();
            L[i] = l * g;
            if (R != nullptr) R[i] = r * g;
        }

        for (auto& c : lp) for (auto& b : c) b.flush();
    }

    bool isAtRest() const noexcept { return atRest(); }

private:
    bool atRest() const noexcept
    {
        for (auto* s : { &monoS, &sideS, &lowS, &refS, &gainS }) if (s->isActive()) return false;
        return monoS.getCurrent() == 0.0f && sideS.getCurrent() == 0.0f && lowS.getCurrent() == 0.0f
            && refS.getCurrent() == 0.0f && gainS.getCurrent() == 1.0f;
    }

    void snapToRest() noexcept
    {
        monoS.snap (0); sideS.snap (0); lowS.snap (0); refS.snap (0); gainS.snap (1);
        refGainS.snap (refGainS.getTarget());
    }

    void designLow (float hz)
    {
        lowHz = hz;
        const double f = std::clamp ((double) hz, 20.0, fs * 0.45);
        for (auto& c : lp) for (auto& b : c) b.setLowpass (fs, f, 0.70710678);   // LR4 = 2x Butterworth
    }
    void resetFilters() noexcept { for (auto& c : lp) for (auto& b : c) b.reset(); }

    double fs = 48000.0;
    float lowHz = 120.0f;
    LinearSmoother monoS, sideS, lowS, refS, gainS, refGainS;
    Biquad lp[2][2];
};

} // namespace mixscope
