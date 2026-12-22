#include "PluginProcessor.h"
#include "PluginEditor.h"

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

void RefTuneAudioProcessor::setReferenceFilePath (const juce::String& path)
{
    referenceFilePath = path;
    apvts.state.setProperty ("referenceFilePath", path, nullptr);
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
    auto state = apvts.copyState();
    state.setProperty ("referenceFilePath", referenceFilePath, nullptr);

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
            referenceFilePath = tree.getProperty ("referenceFilePath", "").toString();
            apvts.replaceState (tree);
        }
    }
}

// ---------------------------------------------------------------------------
juce::AudioProcessorEditor* RefTuneAudioProcessor::createEditor()
{
    return new RefTuneAudioProcessorEditor (*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new RefTuneAudioProcessor();
}
