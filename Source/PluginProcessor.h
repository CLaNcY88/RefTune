#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>

#include "AutoTuneEngine.h"
#include "ReferenceAnalyzer.h"
#include "VoiceFx.h"

namespace refid
{
    inline constexpr const char* retune     = "retune";
    inline constexpr const char* correction = "correction";
    inline constexpr const char* formant    = "formant";
    inline constexpr const char* warmth     = "warmth";
    inline constexpr const char* air        = "air";
    inline constexpr const char* comp       = "comp";
    inline constexpr const char* key        = "key";
    inline constexpr const char* scale      = "scale";
    inline constexpr const char* autoKey    = "autoKey";
    inline constexpr const char* preset     = "preset";
}

// ---------------------------------------------------------------------------
class RefTuneAudioProcessor : public juce::AudioProcessor,
                              private juce::AudioProcessorValueTreeState::Listener
{
public:
    RefTuneAudioProcessor();
    ~RefTuneAudioProcessor() override;

    // --- AudioProcessor -----------------------------------------------------
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "RefTune"; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // --- RefTune ------------------------------------------------------------
    static constexpr int numBuiltinPresets = 6;
    static constexpr int presetCustomIndex = 6;

    static juce::String getBuiltinPresetName (int index);
    static juce::StringArray getKeyNames();
    static juce::StringArray getScaleNames();
    static juce::StringArray getPresetNames();

    void applyPreset (int presetIndex);

    juce::String getReferenceFilePath() const;
    void setReferenceFilePath (const juce::String& path);

    // Stage 4: reference profile (key/scale, 31-band curve, brightness, density, tempo).
    ReferenceProfile getReferenceProfile() const;
    void setReferenceProfile (const ReferenceProfile& profile, bool enableMatchEq = true);
    void applyReferenceProfile();
    void setMatchEqEnabled (bool shouldBeEnabled);
    bool isMatchEqEnabled() const noexcept { return matchEqOn.load (std::memory_order_relaxed); }

    juce::File getPresetsFolder() const;

    float getDisplayPitchHz() const noexcept { return autoTune.getDisplayPitchHz(); }
    int getLatencySamples() const noexcept { return autoTune.getLatencySamples() + voiceFx.getLatencySamples(); }

    VoiceFx& getVoiceFx() noexcept { return voiceFx; }

    juce::AudioProcessorValueTreeState apvts;

private:
    void parameterChanged (const juce::String& parameterID, float newValue) override;
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

    AutoTuneEngine autoTune;
    VoiceFx voiceFx;

    std::atomic<float>* pRetune = nullptr;
    std::atomic<float>* pCorrection = nullptr;
    std::atomic<float>* pFormant = nullptr;
    std::atomic<float>* pWarmth = nullptr;
    std::atomic<float>* pAir = nullptr;
    std::atomic<float>* pComp = nullptr;
    std::atomic<float>* pKey = nullptr;
    std::atomic<float>* pScale = nullptr;

    juce::String referenceFilePath;
    mutable juce::CriticalSection profileLock;
    ReferenceProfile referenceProfile;
    std::atomic<bool> matchEqOn { false };
    std::atomic<bool> applyingPreset { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RefTuneAudioProcessor)
};
