#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include <array>
#include <functional>

#include "SpectrumBands.h"

// Stage 4: reference-song analysis.
//
// Decodes WAV/AIFF/FLAC/OGG/MP3 through JUCE AudioFormatManager, then works out:
//   - key + scale (chromagram correlated against Krumhansl-style templates);
//   - tempo (autocorrelation of the energy-onset envelope, 55..220 BPM);
//   - brightness (energy-weighted spectral centroid, Hz);
//   - density / dynamic range (10..95 percentile spread of frame RMS, dB);
//   - 31-band third-octave timbre curve (dB, mean band power 0 dB over 100 Hz..8 kHz).
//
// The result is a plain profile object that can be saved as JSON, restored with
// the plugin state and sent to VoiceFx's MatchEQ.
struct ReferenceProfile
{
    bool valid = false;
    juce::String error;

    juce::String sourcePath;   // audio file
    juce::String fileName;     // display name
    juce::String profilePath;  // JSON file in the profiles folder (if saved)

    int keyIndex = 0;          // 0..11, C..B
    int scaleIndex = 2;        // 0..10, matches RefTuneAudioProcessor::getScaleNames()
    float keyConfidence = 0.0f;

    float bpm = 0.0f;
    float brightnessHz = 0.0f;
    float density = 0.0f;      // 0..1, higher = denser / more compressed
    float dynamicRangeDb = 0.0f;
    int tuneStylePreset = 0;   // 0..5 built-in preset index

    std::array<float, refbands::kNumBands> eq {};

    juce::String toJsonString() const;
    bool saveToFile (const juce::File& file) const;
    static ReferenceProfile fromJsonString (const juce::String& text);
    static ReferenceProfile loadFromFile (const juce::File& file);
};

class ReferenceAnalyzer
{
public:
    using ProgressCallback = std::function<void (float)>;
    using CancelCallback = std::function<bool()>;

    static ReferenceProfile analyzeFile (const juce::File& file,
                                         const ProgressCallback& onProgress = {},
                                         const CancelCallback& isCancelled = {});

    static juce::File getProfilesFolder();
    static juce::String getKeyName (int keyIndex);
    static juce::String getScaleName (int scaleIndex);
    static juce::String getScaleShortName (int scaleIndex);
    static juce::String getTuneStyleName (int presetIndex);
};
