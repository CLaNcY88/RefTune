#include "PluginProcessor.h"
#ifndef REFTUNE_TEST_NO_EDITOR
#include "PluginEditor.h"
#endif

namespace
{
    struct BuiltinPreset
    {
        float retune, correction, formant, warmth, air, comp;
    };

    // Keep in sync with getPresetNames() order:
    // 0 Natural, 1 Pop, 2 R&B, 3 Trap — Hard, 4 Soft, 5 Robot
    const BuiltinPreset kBuiltinPresets[] = {
        { 65.0f,  85.0f,  0.0f, 10.0f, 15.0f, 15.0f }, // Natural
        { 30.0f, 100.0f,  0.0f, 20.0f, 25.0f, 25.0f }, // Pop
        { 20.0f, 100.0f,  0.0f, 30.0f, 20.0f, 30.0f }, // R&B
        {  2.0f, 100.0f,  0.0f, 25.0f, 20.0f, 25.0f }, // Trap — Hard
        { 45.0f,  90.0f, -1.0f, 40.0f, 15.0f, 20.0f }, // Soft
        {  0.0f, 100.0f,  0.0f, 15.0f, 10.0f, 20.0f }, // Robot
    };

    const char* const kKnobIds[] = { refid::retune, refid::correction, refid::formant,
                                     refid::warmth, refid::air, refid::comp };
}

// ---------------------------------------------------------------------------
juce::String RefTuneAudioProcessor::getBuiltinPresetName (int index)
{
    return getPresetNames()[juce::jlimit (0, presetCustomIndex, index)];
}

juce::StringArray RefTuneAudioProcessor::getKeyNames()
{
    return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

juce::StringArray RefTuneAudioProcessor::getScaleNames()
{
    return { "Chromatic", "Major", "Natural Minor", "Harmonic Minor", "Dorian",
             "Phrygian", "Lydian", "Mixolydian", "Pentatonic Minor",
             "Pentatonic Major", "Blues" };
}

juce::StringArray RefTuneAudioProcessor::getPresetNames()
{
    juce::StringArray names { "Natural", "Pop", "R&B", "Trap - Hard", "Soft", "Robot", "Custom" };
    names.set (3, juce::String::fromUTF8 ("Trap — Hard"));
    return names;
}

juce::AudioProcessorValueTreeState::ParameterLayout RefTuneAudioProcessor::createParameterLayout()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    auto pid = [] (const char* id) { return juce::ParameterID { id, 1 }; };

    // Value displayed by the host is the raw value; the editor shows pretty units.
    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::retune), "Retune", juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f), 2.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::correction), "Correction", juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f), 100.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::formant), "Formant", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.01f), 0.0f,
        juce::AudioParameterFloatAttributes().withLabel ("st")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::warmth), "Warmth", juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f), 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::air), "Air", juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f), 20.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterFloat> (
        pid (refid::comp), "Comp", juce::NormalisableRange<float> (0.0f, 100.0f, 0.01f), 25.0f,
        juce::AudioParameterFloatAttributes().withLabel ("%")));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        pid (refid::key), "Key", getKeyNames(), 0));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        pid (refid::scale), "Scale", getScaleNames(), 2));

    params.push_back (std::make_unique<juce::AudioParameterBool> (
        pid (refid::autoKey), "Auto key from reference", true));

    params.push_back (std::make_unique<juce::AudioParameterChoice> (
        pid (refid::preset), "Preset", getPresetNames(), 3));

    return { params.begin(), params.end() };
}

// ---------------------------------------------------------------------------
RefTuneAudioProcessor::RefTuneAudioProcessor()
    : AudioProcessor (BusesProperties().withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                       .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "PARAMETERS", createParameterLayout())
{
    for (auto* id : kKnobIds)
        apvts.addParameterListener (id, this);
    apvts.addParameterListener (refid::preset, this);

    pRetune     = apvts.getRawParameterValue (refid::retune);
    pCorrection = apvts.getRawParameterValue (refid::correction);
    pFormant    = apvts.getRawParameterValue (refid::formant);
    pWarmth     = apvts.getRawParameterValue (refid::warmth);
    pAir        = apvts.getRawParameterValue (refid::air);
    pComp       = apvts.getRawParameterValue (refid::comp);
    pKey        = apvts.getRawParameterValue (refid::key);
    pScale      = apvts.getRawParameterValue (refid::scale);
}

RefTuneAudioProcessor::~RefTuneAudioProcessor()
{
    apvts.removeParameterListener (refid::preset, this);
    for (auto* id : kKnobIds)
        apvts.removeParameterListener (id, this);
}

void RefTuneAudioProcessor::parameterChanged (const juce::String& parameterID, float newValue)
{
    if (applyingPreset.load())
        return;

    if (parameterID == refid::preset)
    {
        const int index = (int) std::lround (newValue);
        if (index >= 0 && index < numBuiltinPresets)
            juce::MessageManager::callAsync ([this, index]
            {
                if (! applyingPreset.load())
                    applyPreset (index);
            });
    }
    else
    {
        // Any manual knob move switches the preset selector to "Custom".
        auto* p = apvts.getParameter (refid::preset);
        if (p != nullptr
            && std::abs (p->getValue() - p->convertTo0to1 ((float) presetCustomIndex)) > 0.001f)
            juce::MessageManager::callAsync ([this]
            {
                if (applyingPreset.load())
                    return;
                if (auto* p2 = apvts.getParameter (refid::preset))
                    p2->setValueNotifyingHost (p2->convertTo0to1 ((float) presetCustomIndex));
            });
    }
}

void RefTuneAudioProcessor::applyPreset (int presetIndex)
{
    if (presetIndex < 0 || presetIndex >= numBuiltinPresets)
        return;

    applyingPreset.store (true);

    const auto& p = kBuiltinPresets[presetIndex];
    const float values[] = { p.retune, p.correction, p.formant, p.warmth, p.air, p.comp };

    for (int i = 0; i < 6; ++i)
        if (auto* param = apvts.getParameter (kKnobIds[i]))
            param->setValueNotifyingHost (param->convertTo0to1 (values[i]));

    if (auto* presetParam = apvts.getParameter (refid::preset))
    {
        const float norm = presetParam->convertTo0to1 ((float) presetIndex);
        if (std::abs (presetParam->getValue() - norm) > 0.001f)
            presetParam->setValueNotifyingHost (norm);
    }

    applyingPreset.store (false);
}

juce::File RefTuneAudioProcessor::getPresetsFolder() const
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
               .getChildFile ("RefTune")
               .getChildFile ("presets");
}

juce::String RefTuneAudioProcessor::getReferenceFilePath() const
{
    const juce::ScopedLock sl (profileLock);
    return referenceFilePath;
}

void RefTuneAudioProcessor::setReferenceFilePath (const juce::String& path)
{
    {
        const juce::ScopedLock sl (profileLock);
        referenceFilePath = path;
    }
    apvts.state.setProperty ("referenceFilePath", path, nullptr);
}

ReferenceProfile RefTuneAudioProcessor::getReferenceProfile() const
{
    const juce::ScopedLock sl (profileLock);
    return referenceProfile;
}

void RefTuneAudioProcessor::setReferenceProfile (const ReferenceProfile& profile, bool enableMatchEq)
{
    if (! profile.valid)
        return;

    {
        const juce::ScopedLock sl (profileLock);
        referenceProfile = profile;
        if (profile.sourcePath.isNotEmpty())
            referenceFilePath = profile.sourcePath;
    }

    for (int b = 0; b < refbands::kNumBands; ++b)
        voiceFx.setMatchEqBandDb (b, profile.eq[(size_t) b]);

    matchEqOn.store (enableMatchEq, std::memory_order_relaxed);
    voiceFx.setMatchEqEnabled (enableMatchEq);

    apvts.state.setProperty ("profileJson", profile.toJsonString(), nullptr);
    apvts.state.setProperty ("matchEqOn", enableMatchEq, nullptr);
    if (profile.sourcePath.isNotEmpty())
        apvts.state.setProperty ("referenceFilePath", profile.sourcePath, nullptr);
}

void RefTuneAudioProcessor::setMatchEqEnabled (bool shouldBeEnabled)
{
    if (shouldBeEnabled && ! getReferenceProfile().valid)
        shouldBeEnabled = false;

    matchEqOn.store (shouldBeEnabled, std::memory_order_relaxed);
    voiceFx.setMatchEqEnabled (shouldBeEnabled);
    apvts.state.setProperty ("matchEqOn", shouldBeEnabled, nullptr);
}

void RefTuneAudioProcessor::applyReferenceProfile()
{
    const auto profile = getReferenceProfile();
    if (! profile.valid)
        return;

    const int style = juce::jlimit (0, numBuiltinPresets - 1, profile.tuneStylePreset);
    const auto& base = kBuiltinPresets[style];

    // Brightness -> Air, density -> Compressor; dense mixes get a little less
    // extra low-end warmth than dynamic ones (relative to the chosen style).
    const float density = juce::jlimit (0.0f, 1.0f, profile.density);
    const float brightness = juce::jmax (0.0f, profile.brightnessHz);
    const float air = juce::jlimit (5.0f, 55.0f, 5.0f + (brightness - 1200.0f) / 75.0f);
    const float comp = juce::jlimit (10.0f, 60.0f, 10.0f + density * 50.0f);
    const float warmth = juce::jlimit (5.0f, 45.0f, base.warmth + (0.6f - density) * 25.0f);
    const float values[] = { base.retune, base.correction, base.formant, warmth, air, comp };

    applyingPreset.store (true);
    for (int i = 0; i < 6; ++i)
        if (auto* param = apvts.getParameter (kKnobIds[i]))
            param->setValueNotifyingHost (param->convertTo0to1 (values[i]));

    if (auto* presetParam = apvts.getParameter (refid::preset))
        presetParam->setValueNotifyingHost (presetParam->convertTo0to1 ((float) style));

    const bool autoKey = apvts.getRawParameterValue (refid::autoKey)->load() > 0.5f;
    if (autoKey)
    {
        if (auto* keyParam = apvts.getParameter (refid::key))
            keyParam->setValueNotifyingHost (keyParam->convertTo0to1 ((float) profile.keyIndex));
        if (auto* scaleParam = apvts.getParameter (refid::scale))
            scaleParam->setValueNotifyingHost (scaleParam->convertTo0to1 ((float) profile.scaleIndex));
    }
    applyingPreset.store (false);

    for (int b = 0; b < refbands::kNumBands; ++b)
        voiceFx.setMatchEqBandDb (b, profile.eq[(size_t) b]);

    matchEqOn.store (true, std::memory_order_relaxed);
    voiceFx.setMatchEqEnabled (true);
    apvts.state.setProperty ("matchEqOn", true, nullptr);
}

// ---------------------------------------------------------------------------
bool RefTuneAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto& out = layouts.getMainOutputChannelSet();
    const auto& in  = layouts.getMainInputChannelSet();

    if (out != juce::AudioChannelSet::stereo() && out != juce::AudioChannelSet::mono())
        return false;

    return in == out;
}

void RefTuneAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    const int numChannels = juce::jmin (getTotalNumInputChannels(), 2);
    autoTune.prepare (sampleRate, numChannels);
    voiceFx.prepare (sampleRate, numChannels);
    setLatencySamples (getLatencySamples());
}

void RefTuneAudioProcessor::releaseResources()
{
}

void RefTuneAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int totalNumInputChannels  = getTotalNumInputChannels();
    const int totalNumOutputChannels = getTotalNumOutputChannels();

    for (int i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear (i, 0, buffer.getNumSamples());

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (totalNumInputChannels, buffer.getNumChannels(), 2);
    if (numSamples <= 0 || numChannels <= 0)
        return;

    auto* channels = buffer.getArrayOfWritePointers();
    autoTune.process (channels, numChannels, numSamples,
                      pRetune->load(), pCorrection->load(),
                      juce::roundToInt (pKey->load()), juce::roundToInt (pScale->load()));
    voiceFx.process (channels, numChannels, numSamples,
                     pFormant->load(), pWarmth->load(), pAir->load(), pComp->load());
}

// ---------------------------------------------------------------------------
void RefTuneAudioProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    ReferenceProfile profile;
    juce::String refPath;
    {
        const juce::ScopedLock sl (profileLock);
        profile = referenceProfile;
        refPath = referenceFilePath;
    }

    auto state = apvts.copyState();
    state.setProperty ("referenceFilePath", refPath, nullptr);
    state.setProperty ("matchEqOn", matchEqOn.load (std::memory_order_relaxed), nullptr);
    if (profile.valid)
        state.setProperty ("profileJson", profile.toJsonString(), nullptr);

    if (auto xml = state.createXml())
        copyXmlToBinary (*xml, destData);
}

void RefTuneAudioProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        if (tree.isValid() && tree.hasType (apvts.state.getType()))
        {
            const auto refPath = tree.getProperty ("referenceFilePath", "").toString();
            const auto profileText = tree.getProperty ("profileJson", "").toString();
            const bool wantMatchEq = (bool) tree.getProperty ("matchEqOn", false);

            // Restoring the project must not trigger the preset -> knobs callbacks
            // (they would overwrite the saved/profile-matched values with built-in defaults).
            applyingPreset.store (true);
            apvts.replaceState (tree);
            applyingPreset.store (false);

            auto profile = profileText.isNotEmpty()
                               ? ReferenceProfile::fromJsonString (profileText)
                               : ReferenceProfile();
            {
                const juce::ScopedLock sl (profileLock);
                referenceFilePath = refPath;
                referenceProfile = profile.valid ? profile : ReferenceProfile();
            }

            if (profile.valid)
                for (int b = 0; b < refbands::kNumBands; ++b)
                    voiceFx.setMatchEqBandDb (b, profile.eq[(size_t) b]);

            const bool eqOn = profile.valid && wantMatchEq;
            matchEqOn.store (eqOn, std::memory_order_relaxed);
            voiceFx.setMatchEqEnabled (eqOn);
        }
    }
}

// ---------------------------------------------------------------------------
juce::AudioProcessorEditor* RefTuneAudioProcessor::createEditor()
{
#ifndef REFTUNE_TEST_NO_EDITOR
    return new RefTuneAudioProcessorEditor (*this);
#else
    return nullptr;
#endif
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RefTuneAudioProcessor();
}
