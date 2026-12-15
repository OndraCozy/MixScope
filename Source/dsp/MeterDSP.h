// MixScope Monitor - measurement DSP (no JUCE dependency, unit-testable)
// All buffers are allocated in prepare(); process() never allocates.
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mixscope
{
constexpr double kPi = 3.14159265358979323846;
constexpr float kFloorDb = -150.0f;

inline float linToDb (double v) { return v > 1.0e-8 ? (float) (20.0 * std::log10 (v)) : kFloorDb; }
inline float powToDb (double p) { return p > 1.0e-16 ? (float) (10.0 * std::log10 (p)) : kFloorDb; }
inline double dbToLin (double db) { return std::pow (10.0, db / 20.0); }
inline double flushTiny (double x) { return std::abs (x) < 1.0e-30 ? 0.0 : x; }

//==============================================================================
struct Biquad
{
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    double z1 = 0, z2 = 0;

    inline double process (double x) noexcept
    {
        const double y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
    void reset() noexcept { z1 = z2 = 0; }
    void flush() noexcept { z1 = flushTiny (z1); z2 = flushTiny (z2); }

    void setLowpass (double fs, double f, double q)
    {
        const double w0 = 2.0 * kPi * f / fs;
        const double cw = std::cos (w0), alpha = std::sin (w0) / (2.0 * q);
        const double a0 = 1.0 + alpha;
        b0 = (1.0 - cw) * 0.5 / a0;
        b1 = (1.0 - cw) / a0;
        b2 = b0;
        a1 = -2.0 * cw / a0;
        a2 = (1.0 - alpha) / a0;
    }
};

//==============================================================================
// ITU-R BS.1770-4 K-weighting, valid for any sample rate (bilinear design)
struct KWeighting
{
    Biquad shelf, highpass;

    void prepare (double fs)
    {
        double f0 = 1681.974450955533, G = 3.999843853973347, Q = 0.7071752369554196;
        double K = std::tan (kPi * f0 / fs);
        const double Vh = std::pow (10.0, G / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);
        double a0 = 1.0 + K / Q + K * K;
        shelf.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelf.b1 = 2.0 * (K * K - Vh) / a0;
        shelf.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelf.a1 = 2.0 * (K * K - 1.0) / a0;
        shelf.a2 = (1.0 - K / Q + K * K) / a0;

        f0 = 38.13547087602444; Q = 0.5003270373238773;
        K = std::tan (kPi * f0 / fs);
        a0 = 1.0 + K / Q + K * K;
        highpass.b0 = 1.0; highpass.b1 = -2.0; highpass.b2 = 1.0;
        highpass.a1 = 2.0 * (K * K - 1.0) / a0;
        highpass.a2 = (1.0 - K / Q + K * K) / a0;
        reset();
    }
    inline double process (double x) noexcept { return highpass.process (shelf.process (x)); }
    void reset() noexcept { shelf.reset(); highpass.reset(); }
    void flush() noexcept { shelf.flush(); highpass.flush(); }
};

//==============================================================================
// EBU R128 loudness: Momentary (400 ms), Short-term (3 s), Integrated (gated), LRA
class LoudnessMeter
{
public:
    static constexpr int kHopsMomentary = 4;   // 4 x 100 ms
    static constexpr int kHopsShort = 30;      // 30 x 100 ms
    static constexpr double kHistMin = -70.0, kHistStep = 0.01;
    static constexpr int kBins = 8000;         // -70 .. +10 LUFS in 0.01 LU

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        hopLen = std::max (1, (int) std::lround (fs * 0.1));
        kw[0].prepare (fs); kw[1].prepare (fs);
        intCount.assign (kBins, 0);   intEnergy.assign (kBins, 0.0);
        lraCount.assign (kBins, 0);   lraEnergy.assign (kBins, 0.0);
        reset();
    }

    void reset()
    {
        kw[0].reset(); kw[1].reset();
        hopAcc = 0; hopPos = 0; hopsSeen = 0; ringIdx = 0;
        ring.fill (0.0);
        momentary = shortTerm = integrated = kFloorDb;
        lra = 0.0f;
        std::fill (intCount.begin(), intCount.end(), 0u);
        std::fill (intEnergy.begin(), intEnergy.end(), 0.0);
        std::fill (lraCount.begin(), lraCount.end(), 0u);
        std::fill (lraEnergy.begin(), lraEnergy.end(), 0.0);
        intLo = lraLo = kBins; intHi = lraHi = -1;
    }

    // R == nullptr -> mono (single channel, per BS.1770)
    void process (const float* L, const float* R, int n) noexcept
    {
        for (int i = 0; i < n; ++i)
        {
            const double l = kw[0].process (L[i]);
            double e = l * l;
            if (R != nullptr) { const double r = kw[1].process (R[i]); e += r * r; }
            hopAcc += e;
            if (++hopPos >= hopLen) endHop();
        }
        kw[0].flush(); kw[1].flush();
    }

    float getMomentary() const noexcept  { return momentary; }
    float getShortTerm() const noexcept  { return shortTerm; }
    float getIntegrated() const noexcept { return integrated; }
    float getLRA() const noexcept        { return lra; }

private:
    static float toLufs (double meanSquare)
    {
        return meanSquare > 1.0e-20 ? (float) (-0.691 + 10.0 * std::log10 (meanSquare)) : kFloorDb;
    }
    double sumLast (int k) const noexcept
    {
        double s = 0; int idx = ringIdx;
        for (int j = 0; j < k; ++j) { idx = (idx - 1 + kHopsShort) % kHopsShort; s += ring[(size_t) idx]; }
        return s;
    }
    static double binCentre (int b) { return kHistMin + (b + 0.5) * kHistStep; }

    void addBlock (std::vector<uint32_t>& cnt, std::vector<double>& en, int& lo, int& hi, float lufs, double ms)
    {
        if (lufs <= -70.0f) return;   // absolute gate
        const int b = std::clamp ((int) ((lufs - kHistMin) / kHistStep), 0, kBins - 1);
        ++cnt[(size_t) b]; en[(size_t) b] += ms;
        lo = std::min (lo, b); hi = std::max (hi, b);
    }

    void endHop() noexcept
    {
        ring[(size_t) ringIdx] = hopAcc;
        ringIdx = (ringIdx + 1) % kHopsShort;
        hopAcc = 0; hopPos = 0; ++hopsSeen;

        const int nm = std::min (hopsSeen, kHopsMomentary);
        const double em = sumLast (nm) / ((double) nm * hopLen);
        momentary = toLufs (em);

        const int ns = std::min (hopsSeen, kHopsShort);
        const double es = sumLast (ns) / ((double) ns * hopLen);
        shortTerm = toLufs (es);

        if (hopsSeen >= kHopsMomentary)
        {
            addBlock (intCount, intEnergy, intLo, intHi, momentary, em);
            computeIntegrated();
        }
        if (hopsSeen >= kHopsShort)
        {
            addBlock (lraCount, lraEnergy, lraLo, lraHi, shortTerm, es);
            computeLRA();
        }
    }

    void computeIntegrated() noexcept
    {
        if (intHi < 0) { integrated = kFloorDb; return; }
        double e = 0; uint64_t n = 0;
        for (int b = intLo; b <= intHi; ++b) { e += intEnergy[(size_t) b]; n += intCount[(size_t) b]; }
        if (n == 0) { integrated = kFloorDb; return; }
        const double relGate = toLufs (e / (double) n) - 10.0;
        e = 0; n = 0;
        for (int b = intLo; b <= intHi; ++b)
            if (binCentre (b) >= relGate) { e += intEnergy[(size_t) b]; n += intCount[(size_t) b]; }
        integrated = n > 0 ? toLufs (e / (double) n) : kFloorDb;
    }

    void computeLRA() noexcept
    {
        if (lraHi < 0) { lra = 0; return; }
        double e = 0; uint64_t n = 0;
        for (int b = lraLo; b <= lraHi; ++b) { e += lraEnergy[(size_t) b]; n += lraCount[(size_t) b]; }
        if (n == 0) { lra = 0; return; }
        const double relGate = toLufs (e / (double) n) - 20.0;
        uint64_t total = 0;
        for (int b = lraLo; b <= lraHi; ++b)
            if (binCentre (b) >= relGate) total += lraCount[(size_t) b];
        if (total == 0) { lra = 0; return; }
        const double tLo = 0.10 * (double) total, tHi = 0.95 * (double) total;
        double lo = 0, hi = 0; uint64_t cum = 0; bool gotLo = false;
        for (int b = lraLo; b <= lraHi; ++b)
        {
            if (binCentre (b) < relGate) continue;
            cum += lraCount[(size_t) b];
            if (! gotLo && (double) cum >= tLo) { lo = binCentre (b); gotLo = true; }
            if ((double) cum >= tHi) { hi = binCentre (b); break; }
        }
        lra = (float) std::max (0.0, hi - lo);
    }

    double fs = 48000.0;
    int hopLen = 4800, hopPos = 0, hopsSeen = 0, ringIdx = 0;
    double hopAcc = 0;
    std::array<double, kHopsShort> ring {};
    KWeighting kw[2];
    std::vector<uint32_t> intCount, lraCount;
    std::vector<double> intEnergy, lraEnergy;
    int intLo = kBins, intHi = -1, lraLo = kBins, lraHi = -1;
    float momentary = kFloorDb, shortTerm = kFloorDb, integrated = kFloorDb, lra = 0.0f;
};

//==============================================================================
// True-peak detector: polyphase windowed-sinc interpolation
// 4x below 96 kHz, 2x below 192 kHz, 1x above (per ITU-R BS.1770-4 Annex 2)
class TruePeakDetector
{
public:
    static constexpr int kTaps = 16;   // taps per phase

    void prepare (double fs)
    {
        factor = fs < 96000.0 ? 4 : (fs < 192000.0 ? 2 : 1);
        const int N = factor * kTaps;
        coeffs.assign ((size_t) N, 0.0f);
        std::vector<double> h ((size_t) N);
        const double c = (N - 1) * 0.5;
        const double beta = 7.0;
        auto besselI0 = [] (double x)
        {
            double sum = 1, term = 1;
            for (int k = 1; k < 50; ++k) { term *= (x / (2.0 * k)) * (x / (2.0 * k)); sum += term; }
            return sum;
        };
        for (int n = 0; n < N; ++n)
        {
            const double t = (n - c) / factor;
            const double sinc = std::abs (t) < 1e-12 ? 1.0 : std::sin (kPi * t) / (kPi * t);
            const double r = (n - c) / (c + 1.0);
            const double w = besselI0 (beta * std::sqrt (std::max (0.0, 1.0 - r * r))) / besselI0 (beta);
            h[(size_t) n] = sinc * w;
        }
        for (int p = 0; p < factor; ++p)
        {
            double sum = 0;
            for (int k = 0; k < kTaps; ++k) sum += h[(size_t) (p + k * factor)];
            for (int k = 0; k < kTaps; ++k)
                coeffs[(size_t) (p * kTaps + k)] = (float) (h[(size_t) (p + k * factor)] / sum);
        }
        hist.assign (2 * kTaps, 0.0f);
        pos = 0;
    }

    void reset() { std::fill (hist.begin(), hist.end(), 0.0f); pos = 0; }
    int getFactor() const { return factor; }

    // returns max |x| over the input sample and its interpolated neighbours
    inline float process (float x) noexcept
    {
        float m = std::abs (x);
        if (factor == 1) return m;
        pos = (pos == 0) ? kTaps - 1 : pos - 1;
        hist[(size_t) pos] = x;
        hist[(size_t) (pos + kTaps)] = x;
        const float* hp = hist.data() + pos;
        for (int p = 0; p < factor; ++p)
        {
            const float* cf = coeffs.data() + p * kTaps;
            float acc = 0.0f;
            for (int k = 0; k < kTaps; ++k) acc += cf[k] * hp[k];
            m = std::max (m, std::abs (acc));
        }
        return m;
    }

private:
    int factor = 4, pos = 0;
    std::vector<float> coeffs, hist;
};

//==============================================================================
// Lock-free single-producer/single-consumer FIFO of stereo sample pairs (goniometer)
class GonioFifo
{
public:
    static constexpr uint32_t kSize = 1u << 14;

    inline void push (float l, float r) noexcept
    {
        const uint32_t w = writeIdx.load (std::memory_order_relaxed);
        const uint32_t rd = readIdx.load (std::memory_order_acquire);
        if (w - rd >= kSize) return;   // full: drop (editor closed)
        const uint32_t i = (w & (kSize - 1)) * 2;
        buf[i] = l; buf[i + 1] = r;
        writeIdx.store (w + 1, std::memory_order_release);
    }

    int pop (float* dst, int maxPairs) noexcept
    {
        const uint32_t rd = readIdx.load (std::memory_order_relaxed);
        const uint32_t w = writeIdx.load (std::memory_order_acquire);
        const int n = (int) std::min<uint32_t> (w - rd, (uint32_t) maxPairs);
        for (int k = 0; k < n; ++k)
        {
            const uint32_t i = ((rd + (uint32_t) k) & (kSize - 1)) * 2;
            dst[2 * k] = buf[i]; dst[2 * k + 1] = buf[i + 1];
        }
        readIdx.store (rd + (uint32_t) n, std::memory_order_release);
        return n;
    }

private:
    std::array<float, kSize * 2> buf {};
    std::atomic<uint32_t> writeIdx { 0 }, readIdx { 0 };
};

//==============================================================================
// Values published by the audio thread, read by the UI (relaxed atomics)
struct MeterSnapshot
{
    std::atomic<float> vu[2] { { kFloorDb }, { kFloorDb } };          // VU (dB rel. reference)
    std::atomic<float> peak[2] { { kFloorDb }, { kFloorDb } };        // sample-peak bar (dBFS)
    std::atomic<float> hold[2] { { kFloorDb }, { kFloorDb } };        // peak-hold marker
    std::atomic<float> maxPeak[2] { { kFloorDb }, { kFloorDb } };     // max since reset
    std::atomic<float> truePeak[2] { { kFloorDb }, { kFloorDb } };    // true-peak bar (dBTP)
    std::atomic<float> truePeakMax { kFloorDb };
    std::atomic<float> rms[2] { { kFloorDb }, { kFloorDb } };
    std::atomic<bool>  clip[2] { { false }, { false } };
    std::atomic<bool>  truePeakOver { false };

    std::atomic<float> lufsM { kFloorDb }, lufsS { kFloorDb }, lufsI { kFloorDb }, lra { 0.0f };
    std::atomic<float> crest { 0.0f }, plr { 0.0f };

    std::atomic<float> correlation { 0.0f }, balance { 0.0f }, width { 0.0f };
    std::atomic<bool>  correlationValid { false }, phaseWarning { false };
};

//==============================================================================
class MeterEngine
{
public:
    enum CorrelationMode { energy = 0, pearson = 1 };

    void prepare (double sampleRate)
    {
        fs = sampleRate;
        // VU: full-wave rectifier + 2 cascaded one-poles, ~99 % of step in 300 ms
        vuCoef = 1.0 - std::exp (-1.0 / (0.3 / 6.638 * fs));
        rmsCoef = 1.0 - std::exp (-1.0 / (0.3 * fs));
        corrCoef = 1.0 - std::exp (-1.0 / (0.25 * fs));
        crestLen = std::max (1, (int) std::lround (fs * 0.1));
        gonioStep = std::max (1, (int) std::lround (fs / 48000.0));
        for (auto& c : ch) c.tp.prepare (fs);
        loudness.prepare (fs);
        resetAll();
    }

    void setVuReferenceDb (float db) noexcept         { vuRefDb = db; }
    void setPeakReleaseDbPerSec (float d) noexcept    { releaseDbPerSec = std::max (0.1f, d); }
    void setPeakHoldSeconds (float s) noexcept        { holdSamples = s < 0 ? -1 : (int64_t) (s * fs); }
    void setClipCeilingDb (float db) noexcept         { ceilingLin = (float) dbToLin (db); }
    void setCorrelationMode (int m) noexcept          { corrMode = m; }

    void requestPeakReset() noexcept     { peakResetFlag.store (true); }
    void requestLoudnessReset() noexcept { loudnessResetFlag.store (true); }

    const MeterSnapshot& snapshot() const noexcept { return snap; }
    GonioFifo& gonio() noexcept { return fifo; }

    // R == nullptr -> mono bus (treated as L == R for stereo tools, single channel for LUFS)
    void process (const float* L, const float* R, int n) noexcept
    {
        if (n <= 0) return;
        if (peakResetFlag.exchange (false)) resetPeaks();
        if (loudnessResetFlag.exchange (false)) { loudness.reset(); }

        const bool stereo = R != nullptr;
        const float* Rp = stereo ? R : L;
        constexpr double vuScale = kPi / 2.0;   // sine of peak A reads A (0 VU = sine at ref dBFS)

        float pk[2] { 0, 0 }, tpk[2] { 0, 0 };

        for (int i = 0; i < n; ++i)
        {
            const float l = L[i], r = Rp[i];
            const float al = std::abs (l), ar = std::abs (r);

            ch[0].vu1 += vuCoef * (al * vuScale - ch[0].vu1);
            ch[0].vu2 += vuCoef * (ch[0].vu1 - ch[0].vu2);
            ch[1].vu1 += vuCoef * (ar * vuScale - ch[1].vu1);
            ch[1].vu2 += vuCoef * (ch[1].vu1 - ch[1].vu2);

            ch[0].ms += rmsCoef * ((double) l * l - ch[0].ms);
            ch[1].ms += rmsCoef * ((double) r * r - ch[1].ms);

            pk[0] = std::max (pk[0], al);
            pk[1] = std::max (pk[1], ar);
            tpk[0] = std::max (tpk[0], ch[0].tp.process (l));
            tpk[1] = stereo ? std::max (tpk[1], ch[1].tp.process (r)) : tpk[0];

            sLL += corrCoef * ((double) l * l - sLL);
            sRR += corrCoef * ((double) r * r - sRR);
            sLR += corrCoef * ((double) l * r - sLR);

            crestPk = std::max (crestPk, std::max (al, ar));
            crestSum += 0.5 * ((double) l * l + (double) r * r);
            if (++crestPos >= crestLen) endCrestBlock();

            if (++gonioCounter >= gonioStep) { gonioCounter = 0; fifo.push (l, r); }
        }

        loudness.process (L, stereo ? R : nullptr, n);

        for (auto& c : ch) { c.vu1 = flushTiny (c.vu1); c.vu2 = flushTiny (c.vu2); c.ms = flushTiny (c.ms); }
        sLL = flushTiny (sLL); sRR = flushTiny (sRR); sLR = flushTiny (sLR);

        // --- peak ballistics (instant attack, hold, dB/s release) ---
        const float decay = (float) dbToLin (-(double) releaseDbPerSec * n / fs);
        for (int c = 0; c < 2; ++c)
        {
            auto& s = ch[c];
            s.env = std::max (pk[c], s.env * decay);
            if (pk[c] >= s.hold || holdSamples == 0)
            {
                s.hold = std::max (pk[c], holdSamples == 0 ? s.env : pk[c]);
                s.holdLeft = holdSamples;
            }
            else if (holdSamples > 0)
            {
                s.holdLeft -= n;
                if (s.holdLeft <= 0) s.hold = std::max (s.env, s.hold * decay);
            }
            s.maxPk = std::max (s.maxPk, pk[c]);
            if (pk[c] >= ceilingLin) s.clip = true;

            s.tpEnv = std::max (tpk[c], s.tpEnv * decay);
            tpMax = std::max (tpMax, tpk[c]);
            if (tpk[c] > ceilingLin) tpOver = true;
        }

        // --- correlation / balance / width ---
        const double e = sLL + sRR;
        const bool valid = e > 2.0e-7;   // ~ -70 dBFS gate
        float corr = 0, bal = 0, wid = 0;
        if (valid)
        {
            const double cEnergy = 2.0 * sLR / (e + 1.0e-20);
            const double cPearson = sLR / std::sqrt (sLL * sRR + 1.0e-30);
            corr = (float) std::clamp (corrMode == pearson ? cPearson : cEnergy, -1.0, 1.0);
            bal = (float) std::clamp ((sRR - sLL) / e, -1.0, 1.0);
            wid = (float) std::clamp ((1.0 - cEnergy) * 0.5, 0.0, 1.0);   // side / (mid + side) energy
        }
        const double dt = (double) n / fs;
        negTime += (valid && corr < 0.0f) ? dt : -dt;
        negTime = std::clamp (negTime, 0.0, 3.0);

        // --- publish ---
        for (int c = 0; c < 2; ++c)
        {
            const auto& s = ch[c];
            snap.vu[c].store (linToDb (s.vu2) - vuRefDb, std::memory_order_relaxed);
            snap.peak[c].store (linToDb (s.env), std::memory_order_relaxed);
            snap.hold[c].store (linToDb (s.hold), std::memory_order_relaxed);
            snap.maxPeak[c].store (linToDb (s.maxPk), std::memory_order_relaxed);
            snap.truePeak[c].store (linToDb (s.tpEnv), std::memory_order_relaxed);
            snap.rms[c].store (powToDb (s.ms), std::memory_order_relaxed);
            snap.clip[c].store (s.clip, std::memory_order_relaxed);
        }
        snap.truePeakMax.store (linToDb (tpMax), std::memory_order_relaxed);
        snap.truePeakOver.store (tpOver, std::memory_order_relaxed);

        const float I = loudness.getIntegrated();
        snap.lufsM.store (loudness.getMomentary(), std::memory_order_relaxed);
        snap.lufsS.store (loudness.getShortTerm(), std::memory_order_relaxed);
        snap.lufsI.store (I, std::memory_order_relaxed);
        snap.lra.store (loudness.getLRA(), std::memory_order_relaxed);
        snap.crest.store (crestDb, std::memory_order_relaxed);
        snap.plr.store (I > -70.0f && tpMax > 0 ? linToDb (tpMax) - I : 0.0f, std::memory_order_relaxed);

        snap.correlation.store (corr, std::memory_order_relaxed);
        snap.correlationValid.store (valid, std::memory_order_relaxed);
        snap.balance.store (bal, std::memory_order_relaxed);
        snap.width.store (wid, std::memory_order_relaxed);
        snap.phaseWarning.store (negTime > 1.0, std::memory_order_relaxed);
    }

private:
    struct Chan
    {
        double vu1 = 0, vu2 = 0, ms = 0;
        float env = 0, hold = 0, maxPk = 0, tpEnv = 0;
        int64_t holdLeft = 0;
        bool clip = false;
        TruePeakDetector tp;
    };

    void endCrestBlock() noexcept
    {
        crestPeaks[(size_t) crestIdx] = crestPk;
        crestMs[(size_t) crestIdx] = crestSum / crestLen;
        crestIdx = (crestIdx + 1) % kCrestBlocks;
        crestFilled = std::min (crestFilled + 1, kCrestBlocks);
        crestPk = 0; crestSum = 0; crestPos = 0;

        float p = 0; double ms = 0;
        for (int k = 0; k < crestFilled; ++k) { p = std::max (p, crestPeaks[(size_t) k]); ms += crestMs[(size_t) k]; }
        ms /= crestFilled;
        crestDb = (ms > 1.0e-10 && p > 0) ? std::max (0.0f, linToDb (p) - powToDb (ms)) : 0.0f;
    }

    void resetPeaks() noexcept
    {
        for (auto& c : ch) { c.hold = 0; c.maxPk = 0; c.clip = false; c.holdLeft = 0; }
        tpMax = 0; tpOver = false;
    }

    void resetAll() noexcept
    {
        for (auto& c : ch) { c.vu1 = c.vu2 = c.ms = 0; c.env = c.tpEnv = 0; c.tp.reset(); }
        resetPeaks();
        sLL = sRR = sLR = 0; negTime = 0;
        crestPeaks.fill (0); crestMs.fill (0); crestIdx = crestFilled = crestPos = 0;
        crestPk = 0; crestSum = 0; crestDb = 0;
        gonioCounter = 0;
    }

    static constexpr int kCrestBlocks = 30;   // 3 s window

    double fs = 48000.0, vuCoef = 0, rmsCoef = 0, corrCoef = 0;
    float vuRefDb = -18.0f, releaseDbPerSec = 20.0f, ceilingLin = 1.0f;
    int64_t holdSamples = 96000;
    int corrMode = energy;

    Chan ch[2];
    float tpMax = 0; bool tpOver = false;
    double sLL = 0, sRR = 0, sLR = 0, negTime = 0;

    std::array<float, kCrestBlocks> crestPeaks {};
    std::array<double, kCrestBlocks> crestMs {};
    int crestLen = 4800, crestIdx = 0, crestFilled = 0, crestPos = 0;
    float crestPk = 0, crestDb = 0; double crestSum = 0;

    int gonioStep = 1, gonioCounter = 0;
    LoudnessMeter loudness;
    GonioFifo fifo;
    MeterSnapshot snap;
    std::atomic<bool> peakResetFlag { false }, loudnessResetFlag { false };
};

} // namespace mixscope
