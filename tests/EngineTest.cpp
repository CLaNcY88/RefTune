// Offline checks for AutoTuneEngine (stage 2).
// Build: cmake -DREFTUNE_BUILD_TESTS=ON ... && cmake --build build --target RefTuneEngineTest
// Run:   build\RefTuneEngineTest_artefacts\Release\RefTuneEngineTest.exe

#include "AutoTuneEngine.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace
{
constexpr double kPi = 3.14159265358979323846;

int gChecks = 0;
int gFailures = 0;

void check (bool ok, const char* name, const std::string& detail = {})
{
    std::printf ("[%s] %s%s%s\n", ok ? " OK " : "FAIL", name,
                 detail.empty() ? "" : " — ", detail.c_str());
    ++gChecks;
    if (! ok)
        ++gFailures;
}

std::string fmt1 (const char* spec, double a)
{
    char buf[128];
    std::snprintf (buf, sizeof (buf), spec, a);
    return std::string (buf);
}

double midiToHz (double midi) { return 440.0 * std::pow (2.0, (midi - 69.0) / 12.0); }

double centsBetween (double freq, double target)
{
    if (freq <= 0.0 || target <= 0.0)
        return 1.0e9;
    return 1200.0 * std::log2 (freq / target);
}

std::vector<float> makeTone (double sr, double seconds, double freq, int harmonics, double amp = 0.25)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double v = 0.0;
        double norm = 0.0;
        for (int h = 1; h <= harmonics; ++h)
        {
            if ((double) h * freq > 0.45 * sr)
                break;
            v += std::sin (2.0 * kPi * (double) h * freq * t) / (double) h;
            norm += 1.0 / (double) h;
        }
        x[(size_t) i] = (float) (amp * v / std::max (1.0, norm));
    }
    return x;
}

std::vector<float> makeVibratoTone (double sr, double seconds, double centerHz, double depthSemis,
                                    double vibratoHz, double amp = 0.25)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n);
    double phase = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double f = centerHz * std::pow (2.0, depthSemis * std::sin (2.0 * kPi * vibratoHz * t) / 12.0);
        x[(size_t) i] = (float) (amp * std::sin (phase));
        phase += 2.0 * kPi * f / sr;
    }
    return x;
}

struct RunResult
{
    std::vector<float> out[2];
    int latency = 0;
    bool bad = false;
    double cpuSeconds = 0.0;
};

RunResult runEngine (double sr, const std::vector<float>& in, int blockSize, int channels,
                     float retune, float correction, int key, int scale)
{
    AutoTuneEngine eng;
    eng.prepare (sr, channels);

    RunResult r;
    r.latency = eng.getLatencySamples();
    const int n = (int) in.size();
    for (int ch = 0; ch < channels; ++ch)
        r.out[ch].assign ((size_t) n, 0.0f);

    std::vector<float> chans[2];
    for (int ch = 0; ch < channels; ++ch)
        chans[ch].resize ((size_t) blockSize, 0.0f);

    const auto t0 = std::chrono::steady_clock::now();
    for (int pos = 0; pos < n; pos += blockSize)
    {
        const int len = std::min (blockSize, n - pos);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
                chans[ch][(size_t) i] = in[(size_t) (pos + i)];

        float* ptrs[2] = { chans[0].data(), channels > 1 ? chans[1].data() : nullptr };
        eng.process (ptrs, channels, len, retune, correction, key, scale);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
            {
                const float v = chans[ch][(size_t) i];
                if (! std::isfinite (v))
                    r.bad = true;
                r.out[ch][(size_t) (pos + i)] = v;
            }
    }
    const auto t1 = std::chrono::steady_clock::now();
    r.cpuSeconds = std::chrono::duration<double> (t1 - t0).count();
    return r;
}

double rms (const std::vector<float>& x, int start, int len)
{
    double s = 0.0;
    for (int i = 0; i < len; ++i)
    {
        const double v = x[(size_t) (start + i)];
        s += v * v;
    }
    return std::sqrt (s / (double) len);
}

double maxAbs (const std::vector<float>& x)
{
    double m = 0.0;
    for (float v : x)
        m = std::max (m, (double) std::abs (v));
    return m;
}

// First strong autocorrelation peak above 0.75 in the plausible lag range,
// refined by parabolic interpolation.
double estimateFreqHz (const std::vector<float>& x, int start, int len, double sr)
{
    const int minLag = std::max (2, (int) std::floor (sr / 1200.0));
    const int maxLag = std::min (len / 2 - 2, (int) std::ceil (sr / 70.0));
    if (maxLag <= minLag + 3 || start < 0 || start + len > (int) x.size())
        return 0.0;

    double mean = 0.0;
    for (int i = 0; i < len; ++i)
        mean += (double) x[(size_t) (start + i)];
    mean /= (double) len;

    double ac0 = 0.0;
    for (int i = 0; i < len; ++i)
    {
        const double v = (double) x[(size_t) (start + i)] - mean;
        ac0 += v * v;
    }
    ac0 /= (double) len;
    if (ac0 <= 1.0e-12)
        return 0.0;

    std::vector<double> ac ((size_t) maxLag + 2, 0.0);
    ac[0] = 1.0;
    for (int lag = 1; lag <= maxLag + 1; ++lag)
    {
        double s = 0.0;
        const int n = len - lag;
        for (int i = 0; i < n; ++i)
            s += ((double) x[(size_t) (start + i)] - mean)
               * ((double) x[(size_t) (start + i + lag)] - mean);
        ac[(size_t) lag] = (s / (double) n) / ac0;
    }

    int cand = -1;
    for (int lag = minLag + 1; lag < maxLag; ++lag)
    {
        if (ac[(size_t) lag] > 0.75
            && ac[(size_t) lag] >= ac[(size_t) lag - 1]
            && ac[(size_t) lag] >= ac[(size_t) lag + 1])
        {
            cand = lag;
            break;
        }
    }
    if (cand < 0)
    {
        double best = -2.0;
        for (int lag = minLag; lag <= maxLag; ++lag)
            if (ac[(size_t) lag] > best)
            {
                best = ac[(size_t) lag];
                cand = lag;
            }
    }

    double lagEst = (double) cand;
    if (cand > 1 && cand < maxLag)
    {
        const double a = ac[(size_t) cand - 1];
        const double b = ac[(size_t) cand];
        const double c = ac[(size_t) cand + 1];
        const double denom = a - 2.0 * b + c;
        if (std::abs (denom) > 1.0e-12)
            lagEst = (double) cand + 0.5 * (a - c) / denom;
    }
    if (lagEst <= 0.0)
        return 0.0;
    return sr / lagEst;
}

double pearson (const std::vector<float>& a, int aStart, const std::vector<float>& b, int bStart, int len)
{
    double sa = 0.0, sb = 0.0, sab = 0.0;
    for (int i = 0; i < len; ++i)
    {
        const double va = a[(size_t) (aStart + i)];
        const double vb = b[(size_t) (bStart + i)];
        sa += va * va;
        sb += vb * vb;
        sab += va * vb;
    }
    if (sa <= 1.0e-12 || sb <= 1.0e-12)
        return 0.0;
    return sab / std::sqrt (sa * sb);
}

void reportFreq (const char* name, double freq, double target, double maxCents)
{
    char buf[256];
    const double cents = centsBetween (freq, target);
    std::snprintf (buf, sizeof (buf), "%.2f Гц, цель %.2f Гц, %+.2f центов (допуск ±%.1f)",
                   freq, target, cents, maxCents);
    check (std::abs (cents) <= maxCents, name, buf);
}

void reportDb (const char* name, double db, double maxAbsDb)
{
    char buf[128];
    std::snprintf (buf, sizeof (buf), "разница %+.2f дБ (допуск ±%.2f)", db, maxAbsDb);
    check (std::abs (db) <= maxAbsDb, name, buf);
}

double levelDb (const std::vector<float>& in, const std::vector<float>& out, int mStart, int latency, int mLen)
{
    const double rin = rms (in, mStart, mLen);
    const double rout = rms (out, mStart + latency, mLen);
    return 20.0 * std::log10 (std::max (1.0e-9, rout) / std::max (1.0e-9, rin));
}
}

int main()
{
    std::printf ("RefTune AutoTuneEngine offline tests\n");

    // ---- scale snapping (pure logic) -------------------------------------
    {
        const int a1 = AutoTuneEngine::snapMidiToScale (70.0, 9, 2); // A#4 in A natural minor -> A4 or B4
        check (a1 == 69 || a1 == 71, "snap: A#4 в A natural minor -> A4/B4", fmt1 ("получено %.0f", (double) a1));
        const int c1 = AutoTuneEngine::snapMidiToScale (61.3, 0, 1); // C#4+0.3 in C major -> D4
        check (c1 == 62, "snap: 61.3 в C major -> D4 (62)", fmt1 ("получено %.0f", (double) c1));
        const int c2 = AutoTuneEngine::snapMidiToScale (60.2, 0, 1);
        check (c2 == 60, "snap: 60.2 в C major -> C4 (60)", fmt1 ("получено %.0f", (double) c2));
        const int c3 = AutoTuneEngine::snapMidiToScale (66.4, 0, 1); // F#4+0.4 -> G4
        check (c3 == 67, "snap: 66.4 в C major -> G4 (67)", fmt1 ("получено %.0f", (double) c3));
        const int c4 = AutoTuneEngine::snapMidiToScale (61.4, 0, 0); // Chromatic -> nearest semitone
        check (c4 == 61, "snap: 61.4 в Chromatic -> 61", fmt1 ("получено %.0f", (double) c4));
        const int a2 = AutoTuneEngine::snapMidiToScale (57.9, 9, 8); // A pentatonic minor
        check (a2 == 57, "snap: 57.9 в A pentatonic minor -> A3 (57)", fmt1 ("получено %.0f", (double) a2));
    }

    // ---- Test B: in-tune 440 Hz in A minor: identity + latency -----------
    const double sr = 48000.0;
    {
        const double seconds = 2.5;
        const auto in = makeTone (sr, seconds, 440.0, 1);
        const auto r = runEngine (sr, in, 512, 1, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "in-tune 440: нет NaN/Inf");

        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.6 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("in-tune 440 Гц (A minor): выход остаётся на 440", freq, 440.0, 5.0);
        reportDb ("in-tune 440: уровень сохранён", levelDb (in, r.out[0], mStart, r.latency, mLen), 0.5);

        const double corr = pearson (r.out[0], mStart + r.latency, in, mStart, mLen);
        check (corr > 0.99, "in-tune 440: сигнал совпадает со входом через задержку", fmt1 ("корреляция %.4f", corr));

        // First latency samples must be silent pre-roll.
        double pre = 0.0;
        for (int i = 0; i < std::min (r.latency - 1, (int) r.out[0].size()); ++i)
            pre = std::max (pre, (double) std::abs (r.out[0][(size_t) i]));
        check (pre < 1.0e-6, "in-tune 440: первые latency-1 отсчётов — тишина", fmt1 ("макс %.2e", pre));

        std::printf ("       задержка = %d отсчётов (%.1f мс при %.0f Гц), CPU %.3f с на %.1f с аудио (%.0fx реального времени)\n",
                     r.latency, 1000.0 * r.latency / sr, sr, r.cpuSeconds, seconds,
                     seconds / std::max (1.0e-9, r.cpuSeconds));
        check (r.cpuSeconds < seconds, "in-tune 440: быстрее реального времени",
               "CPU " + fmt1 ("%.3f", r.cpuSeconds) + " с < " + fmt1 ("%.1f", seconds) + " с");
    }

    // ---- Test C: detuned +0.47 st (452.1 Hz) -> snapped to 440 in A minor --
    {
        const double seconds = 2.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeTone (sr, seconds, fIn, 1);
        const auto r = runEngine (sr, in, 512, 1, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "detune +0.47 st: нет NaN/Inf");
        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.6 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("detune +0.47 st (452.1 Гц) -> 440 Гц", freq, 440.0, 10.0);
        reportDb ("detune +0.47 st: уровень в пределах ±2 дБ", levelDb (in, r.out[0], mStart, r.latency, mLen), 2.0);
    }

    // ---- Test D: harmonic-rich tone, same target, no octave error ---------
    {
        const double seconds = 2.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeTone (sr, seconds, fIn, 6);
        const auto r = runEngine (sr, in, 480, 1, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "гармоники: нет NaN/Inf");
        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.6 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("6 гармоник 452.1 Гц -> 440 Гц (без октавной ошибки)", freq, 440.0, 15.0);
    }

    // ---- Test E: pitch up (C#4+0.3 in C major -> D4), odd block size 137 --
    {
        const double seconds = 2.5;
        const double fIn = midiToHz (61.3);
        const double fTarget = midiToHz (62.0);
        const auto in = makeTone (sr, seconds, fIn, 1);
        const auto r = runEngine (sr, in, 137, 1, 0.0f, 100.0f, 0, 1);
        check (! r.bad, "сдвиг вверх: нет NaN/Inf");
        const int mStart = (int) (0.6 * sr);
        const int mLen = (int) (1.5 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("сдвиг вверх (C#4+0.3 -> D4, блок 137)", freq, fTarget, 12.0);
        reportDb ("сдвиг вверх: уровень в пределах ±2 дБ", levelDb (in, r.out[0], mStart, r.latency, mLen), 2.0);
    }

    // ---- Test F: Correction knob = 0 and 50% ------------------------------
    {
        const double seconds = 2.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeTone (sr, seconds, fIn, 1);
        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.6 * sr);

        const auto r0 = runEngine (sr, in, 512, 1, 0.0f, 0.0f, 9, 2);
        const double f0 = estimateFreqHz (r0.out[0], mStart, mLen, sr);
        reportFreq ("Коррекция 0%: высота не меняется (452.1 Гц)", f0, fIn, 8.0);

        const double fHalf = fIn * std::pow (2.0, -0.47 * 0.5 / 12.0);
        const auto r50 = runEngine (sr, in, 512, 1, 0.0f, 50.0f, 9, 2);
        const double f50 = estimateFreqHz (r50.out[0], mStart, mLen, sr);
        reportFreq ("Коррекция 50%: сдвиг наполовину (446.0 Гц)", f50, fHalf, 12.0);
    }

    // ---- Test G: retune 65 (Natural preset speed) still converges ----------
    {
        const double seconds = 3.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeTone (sr, seconds, fIn, 1);
        const auto r = runEngine (sr, in, 512, 1, 65.0f, 100.0f, 9, 2);
        check (! r.bad, "retune 65: нет NaN/Inf");
        const int mStart = (int) (2.2 * sr);
        const int mLen = (int) (1.1 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("retune 65 (Natural): за 2+ с доходит до 440 Гц", freq, 440.0, 12.0);
    }

    // ---- Test H: stereo identical channels --------------------------------
    {
        const double seconds = 2.0;
        const auto in = makeTone (sr, seconds, 440.0 * std::pow (2.0, 0.47 / 12.0), 1);
        const auto r = runEngine (sr, in, 512, 2, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "стерео: нет NaN/Inf");
        double maxDiff = 0.0;
        for (size_t i = 0; i < in.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (r.out[0][i] - r.out[1][i]));
        check (maxDiff < 1.0e-5, "стерео: L и R одинаковы при одинаковом входе", fmt1 ("макс разница %.2e", maxDiff));
        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.1 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("стерео: 452.1 -> 440 Гц", freq, 440.0, 12.0);
    }

    // ---- Test K: vibrato (5.5 Hz, ±0.5 st) around detuned A -> steady 440 ----
    {
        const double seconds = 2.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeVibratoTone (sr, seconds, fIn, 0.5, 5.5);
        const auto r = runEngine (sr, in, 512, 1, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "вибрато: нет NaN/Inf");
        const int mStart = (int) (0.5 * sr);
        const int mLen = (int) (1.6 * sr);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr);
        reportFreq ("вибрато ±0.5 ст, 5.5 Гц: средняя высота ~440 Гц", freq, 440.0, 12.0);
        reportDb ("вибрато: уровень в пределах ±2 дБ", levelDb (in, r.out[0], mStart, r.latency, mLen), 2.0);
    }

    // ---- Test I: silence ------------------------------------------------
    {
        const std::vector<float> in ((size_t) (1.0 * sr), 0.0f);
        const auto r = runEngine (sr, in, 512, 1, 0.0f, 100.0f, 9, 2);
        const double m = maxAbs (r.out[0]);
        check (! r.bad && m < 1.0e-6, "тишина на входе -> тишина на выходе", fmt1 ("макс %.2e", m));
    }

    // ---- Test J: 44.1 kHz ----------------------------------------------
    {
        const double sr2 = 44100.0;
        const double seconds = 2.5;
        const double fIn = 440.0 * std::pow (2.0, 0.47 / 12.0);
        const auto in = makeTone (sr2, seconds, fIn, 1);
        const auto r = runEngine (sr2, in, 441, 1, 0.0f, 100.0f, 9, 2);
        check (! r.bad, "44.1 кГц: нет NaN/Inf");
        const int mStart = (int) (0.5 * sr2);
        const int mLen = (int) (1.6 * sr2);
        const double freq = estimateFreqHz (r.out[0], mStart, mLen, sr2);
        reportFreq ("44.1 кГц: 452.1 -> 440 Гц", freq, 440.0, 12.0);
        std::printf ("       44.1 кГц задержка = %d отсчётов (%.1f мс)\n", r.latency, 1000.0 * r.latency / sr2);
    }

    std::printf ("\nИтог: проверок %d, провалено %d\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
