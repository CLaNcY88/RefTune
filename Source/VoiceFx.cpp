#include "VoiceFx.h"
#include "SpectrumBands.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float kPi = 3.14159265358979323846f;

    int nextPowerOfTwo (int v)
    {
        int p = 1;
        while (p < v)
            p <<= 1;
        return p;
    }

    inline float dbToLin (float db) noexcept
    {
        return std::pow (10.0f, db / 20.0f);
    }

    inline float clampf (float v, float lo, float hi) noexcept
    {
        return v < lo ? lo : (v > hi ? hi : v);
    }

    // MatchEQ band weight: no sub-bass boost, slightly softer at the very top.
    float matchEqWeight (int band) noexcept
    {
        const double f = refbands::centreHz (band);
        if (f < 60.0)   return 0.0f;
        if (f < 120.0)  return (float) ((f - 60.0) / 60.0) * 0.85f;
        if (f > 14000.0) return 0.45f;
        return 0.85f;
    }
}

// ---------------------------------------------------------------------------
void VoiceFx::Biquad::setLowShelf (double sr, double freq, double gainDb, double slope) noexcept
{
    const double f = std::min (std::max (freq, 20.0), 0.45 * sr);
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = 2.0 * 3.14159265358979323846 * f / sr;
    const double cosw = std::cos (w0), sinw = std::sin (w0);
    const double alpha = sinw * 0.5 * std::sqrt ((A + 1.0 / A) * (1.0 / slope - 1.0) + 2.0);
    const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

    const double b0n = A * ((A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha);
    const double b1n = 2.0 * A * ((A - 1.0) - (A + 1.0) * cosw);
    const double b2n = A * ((A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha);
    const double a0n = (A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha;
    const double a1n = -2.0 * ((A - 1.0) + (A + 1.0) * cosw);
    const double a2n = (A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha;

    b0 = (float) (b0n / a0n);
    b1 = (float) (b1n / a0n);
    b2 = (float) (b2n / a0n);
    a1 = (float) (a1n / a0n);
    a2 = (float) (a2n / a0n);
}

void VoiceFx::Biquad::setHighShelf (double sr, double freq, double gainDb, double slope) noexcept
{
    const double f = std::min (std::max (freq, 20.0), 0.45 * sr);
    const double A = std::pow (10.0, gainDb / 40.0);
    const double w0 = 2.0 * 3.14159265358979323846 * f / sr;
    const double cosw = std::cos (w0), sinw = std::sin (w0);
    const double alpha = sinw * 0.5 * std::sqrt ((A + 1.0 / A) * (1.0 / slope - 1.0) + 2.0);
    const double twoSqrtAAlpha = 2.0 * std::sqrt (A) * alpha;

    const double b0n = A * ((A + 1.0) + (A - 1.0) * cosw + twoSqrtAAlpha);
    const double b1n = -2.0 * A * ((A - 1.0) + (A + 1.0) * cosw);
    const double b2n = A * ((A + 1.0) + (A - 1.0) * cosw - twoSqrtAAlpha);
    const double a0n = (A + 1.0) - (A - 1.0) * cosw + twoSqrtAAlpha;
    const double a1n = 2.0 * ((A - 1.0) - (A + 1.0) * cosw);
    const double a2n = (A + 1.0) - (A - 1.0) * cosw - twoSqrtAAlpha;

    b0 = (float) (b0n / a0n);
    b1 = (float) (b1n / a0n);
    b2 = (float) (b2n / a0n);
    a1 = (float) (a1n / a0n);
    a2 = (float) (a2n / a0n);
}

// ---------------------------------------------------------------------------
VoiceFx::VoiceFx()
{
    for (auto& v : refBandDb)
        v.store (0.0f, std::memory_order_relaxed);
    for (auto& v : displayBandDb)
        v.store (0.0f, std::memory_order_relaxed);
    prepare (48000.0, 2);
}

void VoiceFx::prepare (double newSampleRate, int numChannels)
{
    sampleRate = newSampleRate > 0.0 ? newSampleRate : 48000.0;
    preparedChannels = numChannels >= 2 ? 2 : 1;

    fftSize = nextPowerOfTwo (std::max (1024, (int) std::lround (sampleRate * 0.021333)));
    hop = fftSize / 4;
    fftOrder = 0;
    while ((1 << fftOrder) < fftSize)
        ++fftOrder;
    latency = fftSize;
    numBins = fftSize / 2 + 1;

    ringSize = nextPowerOfTwo ((int) std::ceil (sampleRate * 2.0) + fftSize + 4096);
    ringMask = ringSize - 1;

    fft = std::make_unique<juce::dsp::FFT> (fftOrder);

    window.assign ((size_t) fftSize, 0.0f);
    for (int n = 0; n < fftSize; ++n)
        window[(size_t) n] = 0.5f - 0.5f * std::cos (2.0f * kPi * (float) n / (float) fftSize);

    for (int ch = 0; ch < 2; ++ch)
    {
        inRing[ch].assign ((size_t) ringSize, 0.0f);
        outAcc[ch].assign ((size_t) ringSize, 0.0f);
    }
    outWeight.assign ((size_t) ringSize, 0.0f);

    fftA.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    fftB.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    fftSpecA.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    fftSpecB.assign ((size_t) fftSize, juce::dsp::Complex<float> (0.0f, 0.0f));
    monoMagSq.assign ((size_t) numBins, 0.0f);
    binGain.assign ((size_t) numBins, 1.0f);
    envLog.assign ((size_t) numBins, 0.0f);
    logMagPrefix.assign ((size_t) numBins + 1, 0.0f);

    binToBand.assign ((size_t) numBins, -1);
    bandBinCount.assign ((size_t) kNumBands, 0);
    for (int k = 0; k < numBins; ++k)
    {
        const double f = (double) k * sampleRate / (double) fftSize;
        const int b = refbands::bandForFrequency (f);
        binToBand[(size_t) k] = b;
        if (b >= 0)
            ++bandBinCount[(size_t) b];
    }

    compAttackCoef  = std::exp (-1.0f / (0.005f * (float) sampleRate));
    compReleaseCoef = std::exp (-1.0f / (0.100f * (float) sampleRate));

    reset();
}

void VoiceFx::reset()
{
    for (int ch = 0; ch < 2; ++ch)
    {
        std::fill (inRing[ch].begin(), inRing[ch].end(), 0.0f);
        std::fill (outAcc[ch].begin(), outAcc[ch].end(), 0.0f);
    }
    std::fill (outWeight.begin(), outWeight.end(), 0.0f);

    inPos = 0;
    nextFrameEnd = fftSize;

    for (int b = 0; b < kNumBands; ++b)
    {
        voiceAvgDb[b] = 0.0f;
        eqGainDb[b] = 0.0f;
        displayBandDb[(size_t) b].store (0.0f, std::memory_order_relaxed);
    }
    voicedFrameCount.store (0, std::memory_order_relaxed);

    warmthShelf.reset();
    airShelf.reset();
    lastWarmthCfg = -1.0f;
    lastAirCfg = -1.0f;
    compEnv = 0.0f;
    compGainDb = 0.0f;
}

void VoiceFx::setMatchEqBandDb (int band, float db) noexcept
{
    if (band >= 0 && band < kNumBands)
        refBandDb[(size_t) band].store (clampf (db, -30.0f, 30.0f), std::memory_order_relaxed);
}

void VoiceFx::setMatchEqEnabled (bool shouldBeEnabled) noexcept
{
    matchEqEnabled.store (shouldBeEnabled, std::memory_order_relaxed);
}

// ---------------------------------------------------------------------------
void VoiceFx::process (float* const* channels, int numChannels, int numSamples,
                       float formantSt, float warmthPercent, float airPercent, float compPercent)
{
    if (channels == nullptr || numChannels < 1 || numSamples <= 0)
        return;

    numChannels = std::min (numChannels, 2);
    curFormantSt = formantSt;

    // 1) Append the incoming block to the input rings.
    for (int i = 0; i < numSamples; ++i)
    {
        const long long idx = inPos + (long long) i;
        const int slot = (int) (idx & (long long) ringMask);
        inRing[0][(size_t) slot] = channels[0][i];
        if (preparedChannels >= 2)
            inRing[1][(size_t) slot] = numChannels >= 2 ? channels[1][i] : channels[0][i];
    }
    inPos += (long long) numSamples;

    // 2) STFT frames that are now fully available.
    while (nextFrameEnd <= inPos)
    {
        processFrame();
        nextFrameEnd += hop;
    }

    // 3) Emit the delayed output block (latency = fftSize).
    const long long firstGlobal = inPos - (long long) numSamples;
    for (int i = 0; i < numSamples; ++i)
    {
        const long long g = firstGlobal + (long long) i;
        const long long t = g - (long long) latency;
        if (t < 0)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                channels[ch][i] = 0.0f;
            continue;
        }

        const int slot = (int) (t & (long long) ringMask);
        const float w = outWeight[(size_t) slot];
        const float inv = w > 1.0e-4f ? 1.0f / w : 0.0f;
        channels[0][i] = outAcc[0][(size_t) slot] * inv;
        if (numChannels >= 2)
            channels[1][i] = outAcc[1][(size_t) slot] * inv;

        outAcc[0][(size_t) slot] = 0.0f;
        outAcc[1][(size_t) slot] = 0.0f;
        outWeight[(size_t) slot] = 0.0f;
    }

    // 4) Time-domain tone / dynamics section.
    processTimeDomain (channels, numChannels, numSamples, warmthPercent, airPercent, compPercent);
}

void VoiceFx::processFrame()
{
    const long long frameStart = nextFrameEnd - (long long) fftSize;

    double energy = 0.0;
    for (int n = 0; n < fftSize; ++n)
    {
        const long long idx = frameStart + (long long) n;
        const int slot = (int) (idx & (long long) ringMask);
        const float w = window[(size_t) n];
        const float l = idx >= 0 ? inRing[0][(size_t) slot] : 0.0f;
        const float r = preparedChannels >= 2 ? (idx >= 0 ? inRing[1][(size_t) slot] : 0.0f) : l;

        energy += (double) l * (double) l;
        if (preparedChannels >= 2)
            energy += (double) r * (double) r;

        fftA[(size_t) n] = juce::dsp::Complex<float> (l * w, 0.0f);
        if (preparedChannels >= 2)
            fftB[(size_t) n] = juce::dsp::Complex<float> (r * w, 0.0f);
    }

    const float frameRms = (float) std::sqrt (energy / (double) (fftSize * preparedChannels));

    fft->perform (fftA.data(), fftSpecA.data(), false);
    if (preparedChannels >= 2)
        fft->perform (fftB.data(), fftSpecB.data(), false);

    for (int k = 0; k < numBins; ++k)
    {
        const float lr = fftSpecA[(size_t) k].real(), li = fftSpecA[(size_t) k].imag();
        const float pL = lr * lr + li * li;
        float pMono = pL;
        if (preparedChannels >= 2)
        {
            const float rr = fftSpecB[(size_t) k].real(), ri = fftSpecB[(size_t) k].imag();
            pMono = 0.5f * (pL + rr * rr + ri * ri);
        }
        monoMagSq[(size_t) k] = pMono;
    }

    updateMatchEqAndVoiceCurve (monoMagSq.data(), frameRms);
    applyMatchEqAndFormant (curFormantSt);

    fft->perform (fftSpecA.data(), fftA.data(), true);
    if (preparedChannels >= 2)
        fft->perform (fftSpecB.data(), fftB.data(), true);

    // juce::dsp::FFT already normalises the inverse transform.
    for (int n = 0; n < fftSize; ++n)
    {
        const long long idx = frameStart + (long long) n;
        if (idx < 0)
            continue;
        const int slot = (int) (idx & (long long) ringMask);
        const float w = window[(size_t) n];
        outWeight[(size_t) slot] += w * w;
        outAcc[0][(size_t) slot] += fftA[(size_t) n].real() * w;
        if (preparedChannels >= 2)
            outAcc[1][(size_t) slot] += fftB[(size_t) n].real() * w;
    }
}

void VoiceFx::computeBandLevels (const float* magSq, float* normDbOut) const
{
    float power[kNumBands] {};
    for (int k = 1; k < numBins; ++k)
    {
        const int b = binToBand[(size_t) k];
        if (b >= 0)
            power[b] += magSq[k];
    }

    float raw[kNumBands];
    bool valid[kNumBands];
    for (int b = 0; b < kNumBands; ++b)
    {
        valid[b] = bandBinCount[(size_t) b] > 0;
        raw[b] = valid[b] ? 10.0f * std::log10 (std::max (1.0e-20f, power[b])) : 0.0f;
    }
    refbands::fillGapsAndNormalise (raw, valid, normDbOut);
}

void VoiceFx::updateMatchEqAndVoiceCurve (const float* magSq, float frameRms)
{
    if (frameRms > 0.0015f)
    {
        float bandDb[kNumBands];
        computeBandLevels (magSq, bandDb);
        for (int b = 0; b < kNumBands; ++b)
        {
            voiceAvgDb[b] += (bandDb[b] - voiceAvgDb[b]) * 0.08f;
            displayBandDb[(size_t) b].store (voiceAvgDb[b], std::memory_order_relaxed);
        }
        voicedFrameCount.fetch_add (1, std::memory_order_relaxed);
    }

    const bool on = matchEqEnabled.load (std::memory_order_relaxed);
    const float coeff = on ? 0.25f : 0.4f;
    for (int b = 0; b < kNumBands; ++b)
    {
        float target = 0.0f;
        if (on)
        {
            const float ref = refBandDb[(size_t) b].load (std::memory_order_relaxed);
            target = clampf ((ref - voiceAvgDb[b]) * matchEqWeight (b), -12.0f, 12.0f);
        }
        eqGainDb[b] += (target - eqGainDb[b]) * coeff;
    }
}

void VoiceFx::applyMatchEqAndFormant (float formantSt)
{
    for (int k = 0; k < numBins; ++k)
        binGain[(size_t) k] = 1.0f;

    // ---- MatchEQ: interpolate the 31 band gains over log-frequency ----------
    for (int k = 1; k < numBins; ++k)
    {
        const float f = (float) ((double) k * sampleRate / (double) fftSize);
        if (f < 40.0f)
            continue;

        const float fade = clampf ((f - 40.0f) / 30.0f, 0.0f, 1.0f);
        const float pos = clampf (3.0f * std::log2 (f / 20.0f), 0.0f, (float) (kNumBands - 1));
        const int i0 = std::min (kNumBands - 2, (int) pos);
        const float frac = pos - (float) i0;
        const float db = eqGainDb[i0] * (1.0f - frac) + eqGainDb[i0 + 1] * frac;
        if (std::abs (db) > 0.001f)
            binGain[(size_t) k] *= dbToLin (db * fade);
    }

    // ---- Formant shift: warp the smoothed spectral envelope ---------------
    if (std::abs (formantSt) > 0.05f)
    {
        const float ratio = std::pow (2.0f, formantSt / 12.0f);
        for (int k = 0; k < numBins; ++k)
            envLog[(size_t) k] = 0.5f * std::log (monoMagSq[(size_t) k] + 1.0e-12f);

        logMagPrefix[0] = 0.0f;
        for (int k = 0; k < numBins; ++k)
            logMagPrefix[(size_t) k + 1] = logMagPrefix[(size_t) k] + envLog[(size_t) k];

        auto smoothAt = [this] (float binPos) -> float
        {
            if (binPos <= 0.5f)  return envLog.front();
            if (binPos >= (float) (numBins - 1)) return envLog.back();

            int lo = (int) std::floor (binPos * 0.7937f);
            int hi = (int) std::ceil (binPos * 1.2599f);
            lo = std::min (numBins - 1, std::max (1, lo));
            hi = std::min (numBins - 1, std::max (lo, hi));
            return (logMagPrefix[(size_t) hi + 1] - logMagPrefix[(size_t) lo]) / (float) (hi - lo + 1);
        };

        for (int k = 1; k < numBins; ++k)
        {
            const float f = (float) ((double) k * sampleRate / (double) fftSize);
            const float fadeIn  = clampf ((f - 70.0f) / 50.0f, 0.0f, 1.0f);
            const float fadeOut = clampf ((14000.0f - f) / 4000.0f, 0.0f, 1.0f);
            const float fade = fadeIn * fadeOut;
            if (fade <= 0.001f)
                continue;

            const float envHere = smoothAt ((float) k);
            const float envShift = smoothAt ((float) k / ratio);
            const float d = clampf ((envShift - envHere) * fade, -1.5f, 1.5f);
            binGain[(size_t) k] *= std::exp (d);
        }
    }

    // ---- Apply the real gain curve to both channel spectra -----------------
    for (int k = 0; k < fftSize; ++k)
    {
        const int bin = k <= fftSize / 2 ? k : fftSize - k;
        const float g = binGain[(size_t) bin];
        if (g == 1.0f)
            continue;
        const auto a = fftSpecA[(size_t) k];
        fftSpecA[(size_t) k] = juce::dsp::Complex<float> (a.real() * g, a.imag() * g);
        if (preparedChannels >= 2)
        {
            const auto b = fftSpecB[(size_t) k];
            fftSpecB[(size_t) k] = juce::dsp::Complex<float> (b.real() * g, b.imag() * g);
        }
    }
}

// ---------------------------------------------------------------------------
void VoiceFx::configureWarmth (float percent)
{
    if (std::abs (percent - lastWarmthCfg) < 0.01f)
        return;
    lastWarmthCfg = percent;
    const float k = clampf (percent / 100.0f, 0.0f, 1.0f);
    warmthShelf.setLowShelf (sampleRate, 180.0, (double) (k * 4.0f), 0.8);
}

void VoiceFx::configureAir (float percent)
{
    if (std::abs (percent - lastAirCfg) < 0.01f)
        return;
    lastAirCfg = percent;
    const float k = clampf (percent / 100.0f, 0.0f, 1.0f);
    airShelf.setHighShelf (sampleRate, 7000.0, (double) (k * 9.0f), 0.7);
}

void VoiceFx::processTimeDomain (float* const* channels, int numChannels, int numSamples,
                                 float warmthPercent, float airPercent, float compPercent)
{
    const float warmthK = clampf (warmthPercent / 100.0f, 0.0f, 1.0f);
    const float airK    = clampf (airPercent / 100.0f, 0.0f, 1.0f);
    const float compK   = clampf (compPercent / 100.0f, 0.0f, 1.0f);

    configureWarmth (warmthPercent);
    configureAir (airPercent);

    // ---- Warmth (low shelf) + Air (high shelf) + saturation ---------------
    if (warmthK > 0.001f || airK > 0.001f)
    {
        const float drive = 1.0f + 5.0f * warmthK;
        const float invDrive = 1.0f / drive;
        for (int i = 0; i < numSamples; ++i)
        {
            for (int ch = 0; ch < numChannels; ++ch)
            {
                float x = channels[ch][i];

                if (warmthK > 0.001f)
                {
                    x = warmthShelf.process (x, ch);
                    const float sat = std::tanh (x * drive) * invDrive;
                    x = (1.0f - warmthK) * x + warmthK * sat;
                }

                if (airK > 0.001f)
                    x = airShelf.process (x, ch);

                channels[ch][i] = x;
            }
        }
    }

    // ---- Compressor (stereo-linked, feed-forward) --------------------------
    if (compK > 0.001f)
    {
        const float threshDb = -10.0f - 14.0f * compK;
        const float ratio = 1.0f + 7.0f * compK;
        const float slope = 1.0f - 1.0f / ratio;
        const float makeupDb = compK * 5.0f;

        for (int i = 0; i < numSamples; ++i)
        {
            const float l = channels[0][i];
            const float r = numChannels >= 2 ? channels[1][i] : l;
            const float level = std::max (std::abs (l), std::abs (r));

            if (level > compEnv)
                compEnv = level;
            else
                compEnv = compEnv * compReleaseCoef + level * (1.0f - compReleaseCoef);

            const float envDb = 20.0f * std::log10 (std::max (compEnv, 1.0e-7f));
            const float targetGr = envDb > threshDb ? -(envDb - threshDb) * slope : 0.0f;
            const float c = targetGr < compGainDb ? compAttackCoef : compReleaseCoef;
            compGainDb = compGainDb * c + targetGr * (1.0f - c);

            const float g = dbToLin (compGainDb + makeupDb);
            channels[0][i] = l * g;
            if (numChannels >= 2)
                channels[1][i] = r * g;
        }
    }
}

bool VoiceFx::getVoiceCurveDb (float* outBands) const noexcept
{
    if (outBands == nullptr || voicedFrameCount.load (std::memory_order_relaxed) < 8)
        return false;
    for (int b = 0; b < kNumBands; ++b)
        outBands[b] = displayBandDb[(size_t) b].load (std::memory_order_relaxed);
    return true;
}
