#pragma once

#include "PluginProcessor.h"
#include "RefTuneLookAndFeel.h"

class RefTuneAudioProcessorEditor : public juce::AudioProcessorEditor,
                                    public juce::FileDragAndDropTarget,
                                    private juce::Timer
{
public:
    explicit RefTuneAudioProcessorEditor (RefTuneAudioProcessor&);
    ~RefTuneAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseUp (const juce::MouseEvent&) override;

    bool isInterestedInFileDrag (const juce::StringArray& files) override;
    void filesDropped (const juce::StringArray& files, int x, int y) override;
    void fileDragEnter (const juce::StringArray& files, int x, int y) override;
    void fileDragExit (const juce::StringArray& files) override;

private:
    void timerCallback() override;

    void selectReferenceFile (const juce::File& file);
    void savePresetFile();
    void refreshUserPresets();
    void loadUserPreset (int userIndex);
    int currentPresetIndex() const;
    void setPresetParam (int index);

    void paintTopBar (juce::Graphics&);
    void paintLeftCaptions (juce::Graphics&);
    void paintReferencePanel (juce::Graphics&);
    void paintBottomBar (juce::Graphics&);

    RefTuneAudioProcessor& proc;
    RefTuneLookAndFeel lnf;

    // top bar
    juce::ComboBox presetBox;
    juce::TextButton saveButton { juce::String::fromUTF8 ("Сохранить") };
    juce::TextButton libraryButton { juce::String::fromUTF8 ("Библиотека") };

    // left column
    std::array<std::unique_ptr<juce::TextButton>, 6> chipButtons;
    juce::TextButton addPresetButton { juce::String::fromUTF8 ("+ свой") };

    std::array<juce::Slider, 6> knobs;
    std::array<std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>, 6> knobAttachments;
    std::array<juce::Label, 6> knobValueLabels;

    juce::ComboBox keyBox, scaleBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> keyAttachment, scaleAttachment;
    juce::ToggleButton autoKeyToggle { juce::String::fromUTF8 ("Авто из референса") };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> autoKeyAttachment;

    // right column
    juce::TextButton applyButton { juce::String::fromUTF8 ("Применить профиль к голосу") };
    juce::Rectangle<int> dropZoneRect;

    std::unique_ptr<juce::FileChooser> chooser;
    juce::String referenceName;
    bool dragging = false;

    int activeUserPreset = -1;
    juce::StringArray userPresetFiles;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (RefTuneAudioProcessorEditor)
};
