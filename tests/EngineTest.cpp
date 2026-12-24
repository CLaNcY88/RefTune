// Offline checks for AutoTuneEngine (stage 2).
// Build: cmake -DREFTUNE_BUILD_TESTS=ON ... && cmake --build build --target RefTuneEngineTest
// Run:   build\RefTuneEngineTest_artefacts\Release\RefTuneEngineTest.exe

#include "AutoTuneEngine.h"
#include "PluginProcessor.h"
#include "ReferenceAnalyzer.h"
#include "VoiceFx.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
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

// Harmonic tone with a smooth formant-shaped spectral envelope.
std::vector<float> makeFormantTone (double sr, double seconds, double f0, int harmonics, double formantHz)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n, 0.0f);
    double norm = 0.0;
    std::vector<float> amps ((size_t) harmonics + 1, 0.0f);
    for (int h = 1; h <= harmonics; ++h)
    {
        const double f = (double) h * f0;
        if (f > 0.45 * sr)
            break;
        const double a = std::exp (-0.5 * std::pow (std::log2 (f / formantHz) / 0.35, 2.0));
        amps[(size_t) h] = (float) a;
        norm += a;
    }
    norm = std::max (1.0e-9, norm);
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double v = 0.0;
        for (int h = 1; h <= harmonics; ++h)
            if (amps[(size_t) h] > 0.0f)
                v += (double) amps[(size_t) h] * std::sin (2.0 * kPi * (double) h * f0 * t);
        x[(size_t) i] = (float) (0.25 * v / norm);
    }
    return x;
}

std::vector<float> makeTwoTone (double sr, double seconds, double f1, double a1, double f2, double a2)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        x[(size_t) i] = (float) (a1 * std::sin (2.0 * kPi * f1 * t) + a2 * std::sin (2.0 * kPi * f2 * t));
    }
    return x;
}

std::vector<float> makeLevelSteps (double sr, double seconds, double freq, double quiet, double loud)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const int seg = i < (int) (seconds * sr / 3.0) ? 0 : (i < (int) (2.0 * seconds * sr / 3.0) ? 1 : 2);
        const double a = seg == 1 ? loud : quiet;
        x[(size_t) i] = (float) (a * std::sin (2.0 * kPi * freq * t));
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

struct FxRunResult
{
    std::vector<float> out[2];
    int latency = 0;
    bool bad = false;
};

FxRunResult runFx (double sr, const std::vector<float>& in, int blockSize, int channels,
                   float formant, float warmth, float air, float comp)
{
    VoiceFx fx;
    fx.prepare (sr, channels);

    FxRunResult r;
    r.latency = fx.getLatencySamples();
    const int n = (int) in.size();
    for (int ch = 0; ch < channels; ++ch)
        r.out[ch].assign ((size_t) n, 0.0f);

    std::vector<float> chans[2];
    for (int ch = 0; ch < channels; ++ch)
        chans[ch].resize ((size_t) blockSize, 0.0f);

    for (int pos = 0; pos < n; pos += blockSize)
    {
        const int len = std::min (blockSize, n - pos);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
                chans[ch][(size_t) i] = in[(size_t) (pos + i)];

        float* ptrs[2] = { chans[0].data(), channels > 1 ? chans[1].data() : nullptr };
        fx.process (ptrs, channels, len, formant, warmth, air, comp);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
            {
                const float v = chans[ch][(size_t) i];
                if (! std::isfinite (v))
                    r.bad = true;
                r.out[ch][(size_t) (pos + i)] = v;
            }
    }
    return r;
}

FxRunResult runFxMatchEq (double sr, const std::vector<float>& in, int blockSize, int channels,
                          const float* refBands, bool* curveValidOut = nullptr)
{
    VoiceFx fx;
    fx.prepare (sr, channels);
    for (int b = 0; b < refbands::kNumBands; ++b)
        fx.setMatchEqBandDb (b, refBands[b]);
    fx.setMatchEqEnabled (true);

    FxRunResult r;
    r.latency = fx.getLatencySamples();
    const int n = (int) in.size();
    for (int ch = 0; ch < channels; ++ch)
        r.out[ch].assign ((size_t) n, 0.0f);

    std::vector<float> chans[2];
    for (int ch = 0; ch < channels; ++ch)
        chans[ch].resize ((size_t) blockSize, 0.0f);

    for (int pos = 0; pos < n; pos += blockSize)
    {
        const int len = std::min (blockSize, n - pos);
        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
                chans[ch][(size_t) i] = in[(size_t) (pos + i)];

        float* ptrs[2] = { chans[0].data(), channels > 1 ? chans[1].data() : nullptr };
        fx.process (ptrs, channels, len, 0.0f, 0.0f, 0.0f, 0.0f);

        for (int ch = 0; ch < channels; ++ch)
            for (int i = 0; i < len; ++i)
            {
                const float v = chans[ch][(size_t) i];
                if (! std::isfinite (v))
                    r.bad = true;
                r.out[ch][(size_t) (pos + i)] = v;
            }
    }

    if (curveValidOut != nullptr)
    {
        float curve[refbands::kNumBands];
        *curveValidOut = fx.getVoiceCurveDb (curve);
    }
    return r;
}

// ---- stage 4 test helpers ------------------------------------------------
bool writeWavFile (const juce::File& file, double sr, const std::vector<float>& mono)
{
    juce::WavAudioFormat wav;
    auto stream = file.createOutputStream();
    if (stream == nullptr)
        return false;

    std::unique_ptr<juce::AudioFormatWriter> writer (
        wav.createWriterFor (stream.get(), sr, 1, 16, {}, 0));
    if (writer == nullptr)
        return false;

    stream.release(); // the writer owns the stream now
    const float* chans[] = { mono.data() };
    const bool ok = writer->writeFromFloatArrays (chans, 1, (int) mono.size());
    writer.reset();
    return ok;
}

void appendChord (std::vector<float>& out, double sr, double seconds,
                  const std::vector<int>& midis, double level = 0.18)
{
    const int n = (int) std::llround (sr * seconds);
    const int start = (int) out.size();
    out.resize ((size_t) (start + n), 0.0f);
    const double ampPer = level / (double) std::max<size_t> (1, midis.size());

    for (int i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        const double env = std::min (1.0, t / 0.02) * std::min (1.0, std::max (0.0, seconds - t) / 0.02);
        double v = 0.0;
        for (int m : midis)
        {
            const double f = 440.0 * std::pow (2.0, (m - 69) / 12.0);
            for (int h = 1; h <= 5; ++h)
                v += std::sin (2.0 * kPi * (double) h * f * t) / (double) h;
        }
        out[(size_t) (start + i)] = (float) (ampPer * env * v);
    }
}

std::vector<float> makeClickTrack (double sr, double seconds, double bpm)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n, 0.0f);
    const double beat = 60.0 / bpm;
    const int burst = (int) std::llround (0.05 * sr);
    unsigned int seed = 12345u;

    for (double t = 0.05; t < seconds - 0.1; t += beat)
    {
        const int s0 = (int) std::llround (t * sr);
        for (int i = 0; i < burst && s0 + i < n; ++i)
        {
            const double tt = (double) i / sr;
            const double env = std::exp (-tt / 0.012);
            seed = seed * 1664525u + 1013904223u;
            const double noise = ((double) (seed >> 8) / 16777216.0) * 2.0 - 1.0;
            x[(size_t) (s0 + i)] += (float) (0.35 * env * (0.7 * std::sin (2.0 * kPi * 180.0 * tt) + 0.5 * noise));
        }
    }
    return x;
}

std::vector<float> makeWhiteNoise (double sr, double seconds, float amp, unsigned int seed)
{
    const int n = (int) std::llround (sr * seconds);
    std::vector<float> x ((size_t) n);
    for (int i = 0; i < n; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        x[(size_t) i] = amp * (((float) (seed >> 8) / 8388608.0f) - 1.0f);
    }
    return x;
}

std::vector<float> makeLowPassedNoise (double sr, double seconds, float amp, double cutoffHz, unsigned int seed)
{
    auto x = makeWhiteNoise (sr, seconds, amp, seed);
    const float a = (float) std::exp (-2.0 * kPi * cutoffHz / sr);
    float y = 0.0f;
    float mx = 1.0e-9f;
    for (float& v : x)
    {
        y = (1.0f - a) * v + a * y;
        v = y;
        mx = std::max (mx, std::abs (v));
    }
    for (float& v : x)
        v *= amp / mx;
    return x;
}

std::vector<float> makeLevelNoise (double sr, double seconds, float quiet, float loud,
                                   double segmentSeconds, unsigned int seed)
{
    auto x = makeWhiteNoise (sr, seconds, 1.0f, seed);
    const int segLen = std::max (1, (int) std::llround (segmentSeconds * sr));
    for (int i = 0; i < (int) x.size(); ++i)
        x[(size_t) i] *= ((i / segLen) % 2 == 0) ? quiet : loud;
    return x;
}

// Windowed single-bin DFT power (arbitrary units, consistent across calls).
double tonePower (const std::vector<float>& x, int start, int len, double sr, double freq)
{
    if (start < 0 || len <= 1 || start + len > (int) x.size())
        return 0.0;
    double re = 0.0, im = 0.0, wsum = 0.0;
    for (int i = 0; i < len; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) (len - 1));
        const double v = (double) x[(size_t) (start + i)] * w;
        const double ph = 2.0 * kPi * freq * (double) i / sr;
        re += v * std::cos (ph);
        im -= v * std::sin (ph);
        wsum += w;
    }
    re /= wsum;
    im /= wsum;
    return re * re + im * im;
}

double dbRatio (double a, double b)
{
    return 10.0 * std::log10 (std::max (1.0e-30, a) / std::max (1.0e-30, b));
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

    // =====================================================================
    // Stage 3: VoiceFx (MatchEQ off, Formant / Warmth / Air / Compressor)
    // =====================================================================

    // ---- Fx A: unity settings -> transparent delayed copy ---------------
    {
        const auto in = makeTone (sr, 1.5, 440.0, 3);
        const auto r = runFx (sr, in, 333, 1, 0.0f, 0.0f, 0.0f, 0.0f);
        check (! r.bad, "VoiceFx: нет NaN/Inf");
        check (r.latency == 1024, "VoiceFx: задержка 1024 отсчёта @48 кГц", fmt1 ("%.0f", (double) r.latency));
        const int mStart = (int) (0.4 * sr);
        const int mLen = (int) (0.8 * sr);
        const double corr = pearson (r.out[0], mStart + r.latency, in, mStart, mLen);
        check (corr > 0.999, "VoiceFx (0/0/0/0): прозрачный обход (WOLA-реконструкция)",
               fmt1 ("корреляция %.5f", corr));
        reportDb ("VoiceFx (0/0/0/0): уровень сохранён", levelDb (in, r.out[0], mStart, r.latency, mLen), 0.2);
    }

    // ---- Fx B: Formant +12 st shifts the spectral envelope up -----------
    {
        const auto in = makeFormantTone (sr, 2.0, 220.0, 28, 1200.0);
        const auto r0 = runFx (sr, in, 512, 1, 0.0f, 0.0f, 0.0f, 0.0f);
        const auto rp = runFx (sr, in, 512, 1, 12.0f, 0.0f, 0.0f, 0.0f);
        check (! rp.bad, "Формант: нет NaN/Inf");
        const int start = (int) (0.6 * sr) + r0.latency;
        const int len = (int) (0.8 * sr);
        auto bandPower = [&] (const std::vector<float>& x, int hFrom, int hTo)
        {
            double s = 0.0;
            for (int h = hFrom; h <= hTo; ++h)
                s += tonePower (x, start, len, sr, 220.0 * h);
            return s;
        };
        const double baseRatio = dbRatio (bandPower (r0.out[0], 10, 12), bandPower (r0.out[0], 5, 7));
        const double shiftRatio = dbRatio (bandPower (rp.out[0], 10, 12), bandPower (rp.out[0], 5, 7));
        char buf[160];
        std::snprintf (buf, sizeof (buf), "ВЧ/НЧ %+.2f дБ -> %+.2f дБ (сдвиг %+.2f дБ)",
                       baseRatio, shiftRatio, shiftRatio - baseRatio);
        check (shiftRatio - baseRatio > 6.0,
               "Формант +12 ст: огибающая сдвинута вверх (энергия ~2.4 кГц выросла относительно ~1.2 кГц)", buf);
    }

    // ---- Fx C: Air high shelf ------------------------------------------
    {
        const auto in = makeTwoTone (sr, 1.5, 500.0, 0.2, 10000.0, 0.05);
        const auto r0 = runFx (sr, in, 512, 1, 0.0f, 0.0f, 0.0f, 0.0f);
        const auto rA = runFx (sr, in, 512, 1, 0.0f, 0.0f, 100.0f, 0.0f);
        check (! rA.bad, "Воздух: нет NaN/Inf");
        const int start = (int) (0.5 * sr) + r0.latency;
        const int len = (int) (0.6 * sr);
        const double gain10k = dbRatio (tonePower (rA.out[0], start, len, sr, 10000.0),
                                        tonePower (r0.out[0], start, len, sr, 10000.0));
        const double gain500 = dbRatio (tonePower (rA.out[0], start, len, sr, 500.0),
                                        tonePower (r0.out[0], start, len, sr, 500.0));
        char buf[128];
        std::snprintf (buf, sizeof (buf), "10 кГц %+.2f дБ, 500 Гц %+.2f дБ", gain10k, gain500);
        check (gain10k > 6.0 && gain10k < 12.0, "Воздух 100%: полка ВЧ поднимает 10 кГц на +6..+12 дБ", buf);
        check (std::abs (gain500) < 0.7, "Воздух 100%: 500 Гц не меняется (±0.7 дБ)",
               fmt1 ("%+.2f дБ", gain500));
    }

    // ---- Fx D: Warmth low shelf + saturation (3rd harmonic) ------------
    {
        const auto in = makeTone (sr, 1.5, 100.0, 1);
        const auto r0 = runFx (sr, in, 512, 1, 0.0f, 0.0f, 0.0f, 0.0f);
        const auto rW = runFx (sr, in, 512, 1, 0.0f, 100.0f, 0.0f, 0.0f);
        check (! rW.bad, "Тепло: нет NaN/Inf");
        const int start = (int) (0.5 * sr) + r0.latency;
        const int len = (int) (0.6 * sr);
        const double fund0 = tonePower (r0.out[0], start, len, sr, 100.0);
        const double fundW = tonePower (rW.out[0], start, len, sr, 100.0);
        const double h3 = tonePower (rW.out[0], start, len, sr, 300.0);
        const double fundGain = dbRatio (fundW, fund0);
        const double h3Rel = dbRatio (h3, fundW);
        char buf[160];
        std::snprintf (buf, sizeof (buf), "100 Гц %+.2f дБ, 3-я гармоника %.1f дБ от тона", fundGain, h3Rel);
        check (h3Rel > -35.0, "Тепло 100%: сатурация добавляет 3-ю гармонику (300 Гц > -35 дБ от тона)", buf);

        // At a low level tanh stays nearly linear, so only the low shelf acts.
        const auto quietIn = makeTone (sr, 1.5, 100.0, 1, 0.01);
        const auto rQ0 = runFx (sr, quietIn, 512, 1, 0.0f, 0.0f, 0.0f, 0.0f);
        const auto rQW = runFx (sr, quietIn, 512, 1, 0.0f, 100.0f, 0.0f, 0.0f);
        const double qGain = dbRatio (tonePower (rQW.out[0], start, len, sr, 100.0),
                                      tonePower (rQ0.out[0], start, len, sr, 100.0));
        check (qGain > 2.5 && qGain < 5.5,
               "Тепло 100%: полка НЧ поднимает тихий 100 Гц на +2.5..+5.5 дБ",
               fmt1 ("%+.2f дБ", qGain));
    }

    // ---- Fx E: Compressor reduces dynamic range -------------------------
    {
        const double seconds = 2.7;
        const auto in = makeLevelSteps (sr, seconds, 440.0, 0.05, 0.5);
        const auto rC = runFx (sr, in, 512, 1, 0.0f, 0.0f, 0.0f, 80.0f);
        check (! rC.bad, "Компресс: нет NaN/Inf");
        auto segLevel = [&] (double t0, double t1)
        {
            const int s = (int) (t0 * sr) + rC.latency;
            const int l = (int) ((t1 - t0) * sr);
            return 20.0 * std::log10 (std::max (1.0e-9, rms (rC.out[0], s, l)));
        };
        const double inDiff = 20.0 * std::log10 (0.5 / 0.05);
        const double outDiff = segLevel (1.10, 1.55) - segLevel (2.05, 2.50);
        char buf[160];
        std::snprintf (buf, sizeof (buf), "перепад вход %.1f дБ -> выход %.1f дБ", inDiff, outDiff);
        check (outDiff < inDiff - 5.0, "Компресс 80%: громкий/тихий перепад сжат (> 5 дБ)", buf);
    }

    // ---- Fx F: stereo path, L == R, mono-safe ---------------------------
    {
        const auto in = makeTone (sr, 1.5, 220.0, 6);
        const auto r = runFx (sr, in, 480, 2, 5.0f, 30.0f, 40.0f, 30.0f);
        check (! r.bad, "VoiceFx стерео (формант+тепло+воздух+компресс): нет NaN/Inf");
        double maxDiff = 0.0;
        for (size_t i = 0; i < in.size(); ++i)
            maxDiff = std::max (maxDiff, (double) std::abs (r.out[0][i] - r.out[1][i]));
        check (maxDiff < 1.0e-5, "VoiceFx стерео: L и R одинаковы при одинаковом входе",
               fmt1 ("макс разница %.2e", maxDiff));
    }

    // =====================================================================
    // Stage 4: ReferenceAnalyzer (WAV/MP3, key, tempo, timbre) + MatchEQ
    // =====================================================================
    {
        const double srA = 48000.0;
        const auto tmpDir = juce::File::getSpecialLocation (juce::File::tempDirectory);

        auto analyzeSamples = [&] (const char* name, const std::vector<float>& samples)
        {
            const juce::File f = tmpDir.getChildFile (juce::String ("reftune_test_") + name + ".wav");
            ReferenceProfile p;
            if (! writeWavFile (f, srA, samples))
            {
                p.error = "write WAV failed";
                return p;
            }
            p = ReferenceAnalyzer::analyzeFile (f);
            f.deleteFile();
            return p;
        };

        auto curvePowerMeanDb = [] (const ReferenceProfile& p)
        {
            double s = 0.0;
            int n = 0;
            for (int b = refbands::kMeanFirst; b <= refbands::kMeanLast; ++b)
            {
                s += std::pow (10.0, (double) p.eq[(size_t) b] / 10.0);
                ++n;
            }
            return n > 0 && s > 0.0 ? 10.0 * std::log10 (s / (double) n) : 0.0;
        };

        // ---- key + scale: C major and A natural minor progressions --------
        std::vector<float> cMaj;
        appendChord (cMaj, srA, 1.2, { 60, 64, 67 });
        appendChord (cMaj, srA, 1.2, { 53, 57, 60 });
        appendChord (cMaj, srA, 1.2, { 55, 59, 62 });
        appendChord (cMaj, srA, 1.2, { 60, 64, 67 });
        const auto pC = analyzeSamples ("cmaj", cMaj);
        check (pC.valid, "Анализ WAV: файл читается", pC.error.toStdString());
        if (pC.valid)
        {
            char buf[160];
            std::snprintf (buf, sizeof (buf), "найдено %s %s",
                           ReferenceAnalyzer::getKeyName (pC.keyIndex).toRawUTF8(),
                           ReferenceAnalyzer::getScaleName (pC.scaleIndex).toRawUTF8());
            check (pC.keyIndex == 0 && pC.scaleIndex == 1, "Анализ: C-dur прогрессия -> C Major", buf);
        }

        std::vector<float> aMin;
        appendChord (aMin, srA, 1.2, { 57, 60, 64 });
        appendChord (aMin, srA, 1.2, { 50, 53, 57 });
        appendChord (aMin, srA, 1.2, { 52, 55, 59 });
        appendChord (aMin, srA, 1.2, { 57, 60, 64 });
        const auto pA = analyzeSamples ("amin", aMin);
        check (pA.valid, "Анализ WAV: a-moll прогрессия читается", pA.error.toStdString());
        if (pA.valid)
        {
            char buf[160];
            std::snprintf (buf, sizeof (buf), "найдено %s %s",
                           ReferenceAnalyzer::getKeyName (pA.keyIndex).toRawUTF8(),
                           ReferenceAnalyzer::getScaleName (pA.scaleIndex).toRawUTF8());
            check (pA.keyIndex == 9 && pA.scaleIndex == 2, "Анализ: Am прогрессия -> A Natural Minor", buf);
        }

        // ---- tempo + tune style -------------------------------------------
        const auto p128 = analyzeSamples ("tempo128", makeClickTrack (srA, 10.0, 128.0));
        check (p128.valid, "Анализ: клик-трек 128 BPM читается", p128.error.toStdString());
        if (p128.valid)
        {
            char buf[160];
            std::snprintf (buf, sizeof (buf), "BPM %.1f, стиль %s", (double) p128.bpm,
                           ReferenceAnalyzer::getTuneStyleName (p128.tuneStylePreset).toRawUTF8());
            check (std::abs (p128.bpm - 128.0f) <= 2.5f, "Анализ: темп 128 BPM (±2.5)", buf);
            check (p128.tuneStylePreset == 3, "Анализ: 128 BPM -> стиль Trap — Hard", buf);
        }

        const auto p100 = analyzeSamples ("tempo100", makeClickTrack (srA, 10.0, 100.0));
        check (p100.valid, "Анализ: клик-трек 100 BPM читается", p100.error.toStdString());
        if (p100.valid)
        {
            char buf[160];
            std::snprintf (buf, sizeof (buf), "BPM %.1f, стиль %s", (double) p100.bpm,
                           ReferenceAnalyzer::getTuneStyleName (p100.tuneStylePreset).toRawUTF8());
            check (std::abs (p100.bpm - 100.0f) <= 2.5f, "Анализ: темп 100 BPM (±2.5)", buf);
            check (p100.tuneStylePreset == 1, "Анализ: 100 BPM -> стиль Pop", buf);
        }

        // ---- brightness + 31-band timbre curve ----------------------------
        const auto pBright = analyzeSamples ("bright", makeWhiteNoise (srA, 4.0, 0.2f, 5u));
        const auto pDark = analyzeSamples ("dark", makeLowPassedNoise (srA, 4.0, 0.2f, 350.0, 6u));
        check (pBright.valid && pDark.valid, "Анализ: белый и тёмный шум читаются");
        if (pBright.valid && pDark.valid)
        {
            char buf[192];
            std::snprintf (buf, sizeof (buf), "белый %.0f Гц, тёмный %.0f Гц",
                           (double) pBright.brightnessHz, (double) pDark.brightnessHz);
            check (pBright.brightnessHz > pDark.brightnessHz * 3.0,
                   "Анализ: яркость (центроид) белого шума заметно выше тёмного", buf);

            const int bLow = refbands::bandForFrequency (250.0);
            const int bHigh = refbands::bandForFrequency (4000.0);
            std::snprintf (buf, sizeof (buf), "тёмный: низ %+.1f дБ, верх %+.1f дБ; белый: низ %+.1f дБ, верх %+.1f дБ",
                           (double) pDark.eq[(size_t) bLow], (double) pDark.eq[(size_t) bHigh],
                           (double) pBright.eq[(size_t) bLow], (double) pBright.eq[(size_t) bHigh]);
            const float whiteTilt = pBright.eq[(size_t) bHigh] - pBright.eq[(size_t) bLow];
            const float darkTilt = pDark.eq[(size_t) bHigh] - pDark.eq[(size_t) bLow];
            check (whiteTilt - darkTilt > 12.0f,
                   "Анализ: кривая тёмного шума завалена в ВЧ относительно белого (> 12 дБ)", buf);
            check (whiteTilt > 5.0f && whiteTilt < 18.0f,
                   "Анализ: белый шум даёт полосовой подъём ~+3 дБ/окт", buf);
            char buf2[96];
            std::snprintf (buf2, sizeof (buf2), "средняя мощность по полосам: белый %+.3f дБ, тёмный %+.3f дБ",
                           curvePowerMeanDb (pBright), curvePowerMeanDb (pDark));
            check (std::abs (curvePowerMeanDb (pBright)) < 0.05 && std::abs (curvePowerMeanDb (pDark)) < 0.05,
                   "Анализ: кривая нормирована по энергии (средняя мощность 0 дБ)", buf2);
        }

        // ---- density / dynamics -------------------------------------------
        const auto pSteady = analyzeSamples ("steady", makeWhiteNoise (srA, 3.0, 0.15f, 11u));
        const auto pDyn = analyzeSamples ("dynamic", makeLevelNoise (srA, 4.0, 0.03f, 0.4f, 0.5, 12u));
        check (pSteady.valid && pDyn.valid, "Анализ: ровный и динамичный сигналы читаются");
        if (pSteady.valid && pDyn.valid)
        {
            char buf[192];
            std::snprintf (buf, sizeof (buf), "ровный: размах %.1f дБ, плотность %.2f; динамичный: размах %.1f дБ, плотность %.2f",
                           (double) pSteady.dynamicRangeDb, (double) pSteady.density,
                           (double) pDyn.dynamicRangeDb, (double) pDyn.density);
            check (pSteady.density > 0.85f && pSteady.dynamicRangeDb < 4.0f,
                   "Анализ: ровный сигнал -> плотность ~1, динамика мала", buf);
            check (pDyn.density < 0.35f && pDyn.dynamicRangeDb > 12.0f,
                   "Анализ: ступени 22 дБ -> плотность низкая, динамика большая", buf);
        }

        // ---- progress + cancel --------------------------------------------
        {
            const juce::File progFile = tmpDir.getChildFile ("reftune_test_progress.wav");
            const bool wrote = writeWavFile (progFile, srA, cMaj);
            std::vector<float> progressSeen;
            const auto pProg = ReferenceAnalyzer::analyzeFile (progFile, [&] (float f)
            {
                progressSeen.push_back (f);
            });
            bool sawPartial = false;
            for (float f : progressSeen)
                if (f > 0.02f && f < 0.98f)
                    sawPartial = true;
            char buf[128];
            std::snprintf (buf, sizeof (buf), "вызовов %d, последний %.2f",
                           (int) progressSeen.size(), progressSeen.empty() ? 0.0 : (double) progressSeen.back());
            check (wrote && pProg.valid && ! progressSeen.empty() && progressSeen.back() >= 0.999f && sawPartial,
                   "Анализ: прогресс идёт от 0 до 100%", buf);

            const auto pCancel = ReferenceAnalyzer::analyzeFile (progFile, {}, [] { return true; });
            check (! pCancel.valid && pCancel.error.isNotEmpty(),
                   "Анализ: отмена возвращает ошибку без падения", pCancel.error.toStdString());
            progFile.deleteFile();
        }

        // ---- JSON profile roundtrip ---------------------------------------
        {
            const juce::File jsonFile = tmpDir.getChildFile ("reftune_test_profile.json");
            const bool saved = pC.valid && pC.saveToFile (jsonFile);
            const auto loaded = ReferenceProfile::loadFromFile (jsonFile);
            bool eqSame = loaded.valid && pC.valid;
            if (eqSame)
                for (int b = 0; b < refbands::kNumBands; ++b)
                    if (std::abs (loaded.eq[(size_t) b] - pC.eq[(size_t) b]) > 0.01f)
                        eqSame = false;
            check (saved && loaded.valid && eqSame
                       && loaded.keyIndex == pC.keyIndex && loaded.scaleIndex == pC.scaleIndex,
                   "Профиль: JSON сохраняется и читается без потерь");
            const auto broken = ReferenceProfile::fromJsonString ("{ broken json");
            check (! broken.valid, "Профиль: битый JSON отклоняется");
            jsonFile.deleteFile();
        }

        // ---- real MP3 (optional; skip if the file is absent) --------------
        {
            const char* envPath = std::getenv ("REFTUNE_TEST_MP3");
            const juce::File mp3 = (envPath != nullptr && *envPath != 0)
                ? juce::File (juce::String::fromUTF8 (envPath))
                : juce::File ("C:/Users/Admin/Downloads/morgenshtern-cristal-amp-mojot.mp3");
            if (mp3.existsAsFile())
            {
                const auto pMp3 = ReferenceAnalyzer::analyzeFile (mp3);
                check (pMp3.valid, "MP3: реальный трек декодируется и анализируется",
                       pMp3.error.toStdString());
                if (pMp3.valid)
                {
                    char buf[256];
                    std::snprintf (buf, sizeof (buf),
                                   "%s %s, %.1f BPM, яркость %.0f Гц, плотность %.2f, размах %.1f дБ, стиль %s, ср.мощн. %+.2f дБ",
                                   ReferenceAnalyzer::getKeyName (pMp3.keyIndex).toRawUTF8(),
                                   ReferenceAnalyzer::getScaleName (pMp3.scaleIndex).toRawUTF8(),
                                   (double) pMp3.bpm, (double) pMp3.brightnessHz,
                                   (double) pMp3.density, (double) pMp3.dynamicRangeDb,
                                   ReferenceAnalyzer::getTuneStyleName (pMp3.tuneStylePreset).toRawUTF8(),
                                   curvePowerMeanDb (pMp3));
                    bool eqOk = true;
                    for (int b = 0; b < refbands::kNumBands; ++b)
                        if (! std::isfinite (pMp3.eq[(size_t) b]) || pMp3.eq[(size_t) b] < -40.01f || pMp3.eq[(size_t) b] > 40.01f)
                            eqOk = false;
                    check (pMp3.bpm > 50.0f && pMp3.bpm < 220.0f
                               && pMp3.brightnessHz > 100.0f
                               && pMp3.density >= 0.0f && pMp3.density <= 1.0f
                               && eqOk,
                           "MP3: поля профиля заполнены и кривая в диапазоне ±40 дБ", buf);
                    std::printf ("       MP3-анализ: %s\n", buf);
                }
            }
            else
            {
                std::printf ("       MP3-тест пропущен: файл не найден (%s)\n", mp3.getFullPathName().toRawUTF8());
            }
        }
    }

    // ---- Fx G: MatchEQ follows the reference curve ------------------------
    {
        const auto in = makeTwoTone (sr, 2.5, 250.0, 0.2, 4000.0, 0.05);
        const auto bypass = runFx (sr, in, 512, 1, 0.0f, 0.0f, 0.0f, 0.0f);

        float refBands[refbands::kNumBands] {};
        const int lowBand = refbands::bandForFrequency (250.0);
        const int highBand = refbands::bandForFrequency (4000.0);
        for (int b = lowBand - 1; b <= lowBand + 1; ++b)
            refBands[b] = -8.0f;
        for (int b = highBand - 1; b <= highBand + 1; ++b)
            refBands[b] = 12.0f;

        bool curveValid = false;
        const auto matched = runFxMatchEq (sr, in, 512, 1, refBands, &curveValid);
        check (! matched.bad, "MatchEQ: нет NaN/Inf");

        const int start = (int) (1.3 * sr) + matched.latency;
        const int len = (int) (1.0 * sr);
        const double bypassRatio = dbRatio (tonePower (bypass.out[0], start, len, sr, 4000.0),
                                            tonePower (bypass.out[0], start, len, sr, 250.0));
        const double matchedRatio = dbRatio (tonePower (matched.out[0], start, len, sr, 4000.0),
                                             tonePower (matched.out[0], start, len, sr, 250.0));
        char buf[160];
        std::snprintf (buf, sizeof (buf), "ВЧ/НЧ: обход %+.2f дБ -> MatchEQ %+.2f дБ (сдвиг %+.2f дБ)",
                       bypassRatio, matchedRatio, matchedRatio - bypassRatio);
        check (matchedRatio - bypassRatio > 6.0,
               "MatchEQ: поднимает ВЧ и приглушает НЧ по кривой референса (> 6 дБ)", buf);
        check (curveValid, "VoiceFx: кривая голоса доступна после звука (≥ 8 кадров)");
    }

    // ---- Stage 4: processor state (profile apply, save/load) ---------------
    {
        juce::ScopedJuceInitialiser_GUI juceInit;

        auto readParams = [] (RefTuneAudioProcessor& p)
        {
            std::vector<float> v;
            for (const char* id : { refid::retune, refid::correction, refid::formant,
                                    refid::warmth, refid::air, refid::comp,
                                    refid::key, refid::scale, refid::preset })
                v.push_back (p.apvts.getRawParameterValue (id)->load());
            return v;
        };
        auto setParam = [] (RefTuneAudioProcessor& p, const char* id, float value)
        {
            if (auto* param = p.apvts.getParameter (id))
                param->setValueNotifyingHost (param->convertTo0to1 (value));
        };
        auto near = [] (float a, float b, float tol = 0.02f) { return std::abs (a - b) <= tol; };
        auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil (80); };

        ReferenceProfile prof;
        prof.valid = true;
        prof.sourcePath = "D:/Music/ref-test.wav";
        prof.fileName = "ref-test.wav";
        prof.keyIndex = 7;        // G
        prof.scaleIndex = 5;      // Phrygian
        prof.bpm = 70.0f;
        prof.brightnessHz = 1000.0f;
        prof.density = 0.42f;
        prof.tuneStylePreset = 4; // Soft
        for (int b = 0; b < refbands::kNumBands; ++b)
            prof.eq[(size_t) b] = (float) (b - 15) * 0.5f;

        // 1) Reference profile -> knobs / key / scale / style / MatchEQ.
        {
            RefTuneAudioProcessor p;
            p.setReferenceProfile (prof, true);
            p.applyReferenceProfile();
            const auto v = readParams (p);
            char buf[320];
            std::snprintf (buf, sizeof (buf),
                           "Retune %.1f, Коррекция %.1f, Формант %.1f, Тепло %.2f, Воздух %.1f, Компресс %.1f, key %d, scale %d, preset %d, MatchEQ %d",
                           v[0], v[1], v[2], v[3], v[4], v[5],
                           (int) std::lround (v[6]), (int) std::lround (v[7]), (int) std::lround (v[8]),
                           (int) p.isMatchEqEnabled());
            const bool ok = near (v[0], 45.0f) && near (v[1], 90.0f) && near (v[2], -1.0f)
                         && near (v[3], 44.5f) && near (v[4], 5.0f) && near (v[5], 31.0f)
                         && (int) std::lround (v[6]) == 7 && (int) std::lround (v[7]) == 5
                         && (int) std::lround (v[8]) == 4 && p.isMatchEqEnabled()
                         && p.getVoiceFx().isMatchEqEnabled()
                         && p.getReferenceFilePath() == prof.sourcePath;
            check (ok, "Процессор: профиль применяет Soft, G Phrygian, ручки и MatchEQ", buf);
            pump();
        }

        // 2-3) Manual knob edits + profile/path/MatchEQ survive save -> load.
        {
            RefTuneAudioProcessor p1;
            p1.setReferenceProfile (prof, true);
            p1.applyReferenceProfile();
            setParam (p1, refid::retune, 12.0f);
            setParam (p1, refid::correction, 77.0f);
            setParam (p1, refid::formant, 2.0f);
            setParam (p1, refid::warmth, 33.0f);
            setParam (p1, refid::air, 18.0f);
            setParam (p1, refid::comp, 41.0f);
            // Let the async "manual edit -> Custom preset" callback run before saving.
            pump();
            juce::MemoryBlock savedState;
            p1.getStateInformation (savedState);

            RefTuneAudioProcessor p2;
            p2.setStateInformation (savedState.getData(), (int) savedState.getSize());
            pump();
            const auto v = readParams (p2);
            const bool knobsOk = near (v[0], 12.0f) && near (v[1], 77.0f) && near (v[2], 2.0f)
                              && near (v[3], 33.0f) && near (v[4], 18.0f) && near (v[5], 41.0f)
                              && (int) std::lround (v[8]) == RefTuneAudioProcessor::presetCustomIndex;
            char buf[256];
            std::snprintf (buf, sizeof (buf),
                           "Retune %.1f, Коррекция %.1f, Формант %.1f, Тепло %.1f, Воздух %.1f, Компресс %.1f, preset %d",
                           v[0], v[1], v[2], v[3], v[4], v[5], (int) std::lround (v[8]));
            check (knobsOk, "Состояние: ручные правки ручек переживают сохранение/загрузку", buf);

            const auto restored = p2.getReferenceProfile();
            bool eqOk = restored.valid;
            for (int b = 0; b < refbands::kNumBands && eqOk; ++b)
                if (std::abs (restored.eq[(size_t) b] - prof.eq[(size_t) b]) > 0.01f)
                    eqOk = false;
            const bool profileOk = eqOk && restored.fileName == prof.fileName
                                && restored.keyIndex == 7 && restored.scaleIndex == 5
                                && restored.tuneStylePreset == 4
                                && p2.getReferenceFilePath() == prof.sourcePath
                                && p2.isMatchEqEnabled() && p2.getVoiceFx().isMatchEqEnabled();
            std::snprintf (buf, sizeof (buf), "профиль %d, кривая %d, путь «%s», MatchEQ %d",
                           (int) restored.valid, (int) eqOk, p2.getReferenceFilePath().toRawUTF8(),
                           (int) p2.isMatchEqEnabled());
            check (profileOk, "Состояние: профиль, путь референса и MatchEQ восстанавливаются", buf);
        }

        // 4) State with preset = built-in Soft (4) but custom-edited knobs: loading it
        //    must not let a queued preset callback reset the restored knobs to defaults.
        {
            juce::MemoryBlock softEdited;
            {
                RefTuneAudioProcessor p1;
                p1.setReferenceProfile (prof, true);
                p1.applyReferenceProfile();     // preset = 4 (Soft), Тепло 44.5
                setParam (p1, refid::warmth, 22.0f);
                setParam (p1, refid::retune, 15.0f);
                p1.getStateInformation (softEdited); // async "Custom" switch has not run yet
                pump();
            }
            RefTuneAudioProcessor p2;
            p2.setStateInformation (softEdited.getData(), (int) softEdited.getSize());
            pump();
            const auto v = readParams (p2);
            char buf[200];
            std::snprintf (buf, sizeof (buf), "после загрузки: Retune %.1f (ожид. 15), Тепло %.1f (ожид. 22), preset %d",
                           v[0], v[3], (int) std::lround (v[8]));
            check (near (v[0], 15.0f) && near (v[3], 22.0f),
                   "Состояние: отложенный колбэк пресета не сбрасывает восстановленные ручки", buf);
        }

        // 5) MatchEQ switched off stays off after save/load.
        {
            RefTuneAudioProcessor p1;
            p1.setReferenceProfile (prof, true);
            p1.applyReferenceProfile();
            p1.setMatchEqEnabled (false);
            juce::MemoryBlock st;
            p1.getStateInformation (st);
            RefTuneAudioProcessor p2;
            p2.setStateInformation (st.getData(), (int) st.getSize());
            pump();
            const bool ok = ! p2.isMatchEqEnabled() && ! p2.getVoiceFx().isMatchEqEnabled()
                         && p2.getReferenceProfile().valid;
            check (ok, "Состояние: выключенный MatchEQ остаётся выключенным после загрузки",
                   std::string ("MatchEQ ") + (p2.isMatchEqEnabled() ? "вкл" : "выкл"));
        }

        // 6) MatchEQ cannot be enabled while no reference profile is loaded.
        {
            RefTuneAudioProcessor p;
            p.setMatchEqEnabled (true);
            check (! p.isMatchEqEnabled() && ! p.getVoiceFx().isMatchEqEnabled(),
                   "Процессор: MatchEQ не включается без профиля",
                   std::string ("MatchEQ ") + (p.isMatchEqEnabled() ? "вкл" : "выкл"));
        }

        // 7) Broken profileJson in the saved state must not crash and must disable MatchEQ.
        {
            RefTuneAudioProcessor p1;
            p1.setReferenceProfile (prof, true);
            p1.applyReferenceProfile();
            juce::MemoryBlock raw;
            p1.getStateInformation (raw);
            juce::MemoryBlock broken;
            bool edited = false;
            if (auto xml = juce::AudioProcessor::getXmlFromBinary (raw.getData(), (int) raw.getSize()))
            {
                xml->setAttribute ("profileJson", "{broken json");
                juce::AudioProcessor::copyXmlToBinary (*xml, broken);
                edited = true;
            }
            RefTuneAudioProcessor p2;
            if (edited)
                p2.setStateInformation (broken.getData(), (int) broken.getSize());
            pump();
            const bool ok = edited && ! p2.isMatchEqEnabled() && ! p2.getVoiceFx().isMatchEqEnabled()
                         && ! p2.getReferenceProfile().valid;
            check (ok, "Состояние: битый profileJson не роняет плагин и выключает MatchEQ",
                   std::string ("профиль ") + (p2.getReferenceProfile().valid ? "валиден" : "сброшен")
                       + ", MatchEQ " + (p2.isMatchEqEnabled() ? "вкл" : "выкл"));
        }

        // 8) Garbage state data is ignored, parameters stay intact.
        {
            RefTuneAudioProcessor p;
            setParam (p, refid::retune, 25.0f);
            pump();
            const float before = readParams (p)[0];
            const char junk[] = "this is not a RefTune state";
            p.setStateInformation (junk, (int) sizeof (junk));
            const char junk2[] = { 1, 2, 3, 4, 5, 6, 7, 8 };
            p.setStateInformation (junk2, (int) sizeof (junk2));
            p.setStateInformation (nullptr, 0);
            const float after = readParams (p)[0];
            char buf[128];
            std::snprintf (buf, sizeof (buf), "Retune до %.1f, после %.1f", before, after);
            check (near (before, 25.0f) && near (after, 25.0f),
                   "Состояние: мусорные данные игнорируются, ручки не меняются", buf);
            pump();
        }
    }

    std::printf ("\nИтог: проверок %d, провалено %d\n", gChecks, gFailures);
    return gFailures == 0 ? 0 : 1;
}
