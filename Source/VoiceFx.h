#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <array>
#include <atomic>
#include <memory>
#include <vector>

// Post-autotune voice chain (stage 3 + MatchEQ).
//
// STFT stage (fixed look-ahead, reported to the host):
//   - MatchEQ: 31-band difference between the reference curve and the running
//     voice spectrum, smoothed in time and clamped;
//   - Formant: shifts the spectral envelope by N semitones while keeping the
//     pitch (the FFT phase stays untouched).
// Time-domain stage after the STFT:
//   - Warmth: low shelf + soft saturation;
//   - Air: high shelf;
//   - Compressor: stereo-linked feed-forward peak compressor.
class VoiceFx
{
public:
    static constexpr int kNumBands = 31;

    VoiceFx();

    void prepare (double sampleRate, int numChannels);
    void reset();

    // formantSt in semitones (-12..12); warmth / air / comp in percent (0..100).
    void process (float* const* channels, int numChannels, int numSamples,
                  float formantSt, float warmthPercent, float airPercent, float compPercent);

    void setMatchEqBandDb (int band, float db) noexcept;
    void setMatchEqEnabled (bool shouldBeEnabled) noexcept;
    bool isMatchEqEnabled() const noexcept { return matchEqEnabled.load (std::memory_order_relaxed); }

    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept { return sampleRate; }

    // 31-band normalised spectral curve of the recent input (dB, mean over
    // 100 Hz..8 kHz is 0). Returns false while no voiced signal has been seen.
    bool getVoiceCurveDb (float* outBands) const noexcept;

private:
    struct Biquad
    {
        float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
        float z1[2] { 0.0f, 0.0f };
        float z2[2] { 0.0f, 0.0f };

        void reset() noexcept { z1[0] = z1[1] = z2[0] = z2[1] = 0.0f; }
        float process (float x, int ch) noexcept
        {
            const float y = b0 * x + z1[ch];
            z1[ch] = b1 * x - a1 * y + z2[ch];
            z2[ch] = b2 * x - a2 * y;
            return y;
        }

        void setLowShelf (double sr, double freq, double gainDb, double slope) noexcept;
        void setHighShelf (double sr, double freq, double gainDb, double slope) noexcept;
    };

    void processFrame();
    void computeBandLevels (const float* magSq, float* normDbOut) const;
    void updateMatchEqAndVoiceCurve (const float* magSq, float frameRms);
    void applyMatchEqAndFormant (float formantSt);
    void processTimeDomain (float* const* channels, int numChannels, int numSamples,
                            float warmthPercent, float airPercent, float compPercent);
    void configureWarmth (float percent);
    void configureAir (float percent);

    double sampleRate = 48000.0;
    int fftSize = 1024;
    int hop = 256;
    int fftOrder = 10;
    int latency = 1024;
    int ringSize = 131072;
    int ringMask = 131071;
    int numBins = 513;
    int preparedChannels = 2;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window;
    std::vector<float> inRing[2];
    std::vector<float> outAcc[2];
    std::vector<float> outWeight;
    std::vector<juce::dsp::Complex<float>> fftA, fftB;
    std::vector<juce::dsp::Complex<float>> fftSpecA, fftSpecB;
    std::vector<float> monoMagSq;
    std::vector<float> binGain;
    std::vector<float> envLog;
    std::vector<float> logMagPrefix;
    std::vector<int> binToBand;
    std::vector<int> bandBinCount;

    long long inPos = 0;
    long long nextFrameEnd = 0;
    float curFormantSt = 0.0f;

    // MatchEQ / voice curve state (audio thread owns the plain arrays).
    std::array<std::atomic<float>, kNumBands> refBandDb;
    std::atomic<bool> matchEqEnabled { false };
    float voiceAvgDb[kNumBands] {};
    float eqGainDb[kNumBands] {};
    std::array<std::atomic<float>, kNumBands> displayBandDb;
    std::atomic<int> voicedFrameCount { 0 };

    // Time-domain stage state.
    Biquad warmthShelf, airShelf;
    float lastWarmthCfg = -1.0f;
    float lastAirCfg = -1.0f;
    float compEnv = 0.0f;
    float compGainDb = 0.0f;
    float compAttackCoef = 0.0f;
    float compReleaseCoef = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (VoiceFx)
};
