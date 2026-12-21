#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>

#include <atomic>
#include <complex>
#include <vector>

// Stage 2: monophonic vocal autotune.
//
// Pitch detection: YIN (FFT autocorrelation for the difference function, cumulative-mean
// normalisation, parabolic interpolation).  Pitch shifting: streaming TD-PSOLA-style
// overlap-add of Hann grains re-spaced to the target period (pitch-synchronous, timeline
// preserving).  The whole chain has a fixed look-ahead latency, reported to the host.
class AutoTuneEngine
{
public:
    AutoTuneEngine();

    void prepare (double sampleRate, int numChannels);
    void reset();

    // channels[ch] points to the block for channel ch (1 or 2 channels).
    void process (float* const* channels, int numChannels, int numSamples,
                  float retune01, float correction01, int keyIndex, int scaleIndex);

    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept { return sampleRate; }

    // For the editor (updated from the audio thread, lock-free).
    float getDisplayPitchHz() const noexcept { return displayPitchHz.load (std::memory_order_relaxed); }

    static int snapMidiToScale (double midi, int keyIndex, int scaleIndex);

private:
    struct HistorySlot
    {
        long long center = -1;
        float period = 0.0f;      // input period in samples (0 = unvoiced)
        float corrSemi = 0.0f;    // smoothed correction in semitones
        bool voiced = false;
    };

    void runDetections();
    bool detectPitch (float& outPeriodSamples);
    HistorySlot queryHistory (double time) const;
    void scheduleGrains (int numChannels);
    void addGrain (double analysisPos, double synthPos, int halfLen, int numChannels);
    void renderOutput (float* const* channels, int numChannels, int numSamples);
    float readInput (int ch, double pos) const;
    float readInputRing (const std::vector<float>& ring, long long idx) const;
    float readMono (long long idx) const;

    double sampleRate = 48000.0;
    double hopSec = 0.005;
    int hop = 240;
    int frameSize = 2048;         // YIN window (power of two)
    int fftSize = 4096;           // 2 * frameSize
    int fftOrder = 12;
    int tauMin = 48;
    int tauMax = 800;
    int defaultPeriod = 240;      // used for unvoiced identity grains (~5 ms)
    int latency = 0;
    int ringSize = 131072;
    int ringMask = 131071;
    int historySize = 1024;
    int historyMask = 1023;

    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<juce::dsp::Complex<float>> fftA, fftB, fftC;
    std::vector<float> window;
    std::vector<float> frameBuf;
    std::vector<float> prefixEnergy;
    std::vector<float> diff;
    std::vector<float> diffNorm;

    // Input rings (last two seconds) + mono mix for analysis.
    std::vector<float> inRing[2];
    std::vector<float> inMono;
    long long inPos = 0;

    // Output overlap-add rings.
    std::vector<float> outAcc[2];
    std::vector<float> outWeight;

    // Detection history.
    std::vector<HistorySlot> history;
    long long nextDetectEnd = 0;
    long long detectionIndex = 0;
    long long lastDetectionIndex = -1;
    long long lastDetectedCenter = -1;
    float periodHist[3] = { 0.0f, 0.0f, 0.0f };
    int periodHistCount = 0;

    // Grain scheduling state.
    double nextSynthPos = 0.0;
    double phaseOffset = 0.0;

    // Smoothed correction (semitones) state.
    double corrSmooth = 0.0;

    // Parameter snapshot for the current block.
    float curRetune = 2.0f;
    float curCorrection = 100.0f;
    int curKey = 0;
    int curScale = 2;

    std::atomic<float> displayPitchHz { 0.0f };
};
