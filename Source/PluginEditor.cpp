#include "PluginEditor.h"

#include <cmath>

namespace
{
    // JUCE's String(const char*) treats bytes as ASCII, so UTF-8 literals must be converted explicitly.
    juce::String utf8 (const char* text)
    {
        return juce::String::fromUTF8 (text);
    }

    constexpr int kEditorW = 960;
    constexpr int kEditorH = 660;
    constexpr int kTopH    = 54;
    constexpr int kBottomH = 46;
    constexpr int kSplitX  = 510;

    void drawCaption (juce::Graphics& g, const juce::String& text, int x, int y, int w = 300)
    {
        g.setColour (refui::muted);
        g.setFont (refui::font (10.5f, true));
        g.drawText (text, x, y, w, 14, juce::Justification::centredLeft, false);
    }

    void fillRounded (juce::Graphics& g, juce::Rectangle<float> r, float radius,
                      juce::Colour fill, juce::Colour border)
    {
        g.setColour (fill);
        g.fillRoundedRectangle (r, radius);
        g.setColour (border);
        g.drawRoundedRectangle (r, radius, 1.0f);
    }

    bool isAudioFileExtension (const juce::String& ext)
    {
        const auto e = ext.toLowerCase();
        return e == ".wav" || e == ".mp3" || e == ".flac" || e == ".ogg"
            || e == ".aiff" || e == ".aif" || e == ".m4a";
    }

    juce::String midiNoteName (int midi)
    {
        static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
        const int pc = ((midi % 12) + 12) % 12;
        return juce::String (names[pc]) + juce::String (midi / 12 - 1);
    }
}

// ---------------------------------------------------------------------------
RefTuneAudioProcessorEditor::RefTuneAudioProcessorEditor (RefTuneAudioProcessor& p)
    : juce::AudioProcessorEditor (&p), proc (p)
{
    setOpaque (true);
    setWantsKeyboardFocus (false);
    setLookAndFeel (&lnf);

    if (proc.getReferenceFilePath().isNotEmpty())
        referenceName = juce::File (proc.getReferenceFilePath()).getFileName();

    // ---- top bar -----------------------------------------------------------
    presetBox.setColour (juce::ComboBox::backgroundColourId, refui::panel2);
    presetBox.setColour (juce::ComboBox::textColourId, refui::accent);
    presetBox.setColour (juce::ComboBox::outlineColourId, refui::line);
    presetBox.setColour (juce::ComboBox::arrowColourId, refui::muted);
    presetBox.setJustificationType (juce::Justification::centredLeft);
    presetBox.onChange = [this]
    {
        const int id = presetBox.getSelectedId();
        if (id >= 1 && id <= 7)
        {
            activeUserPreset = -1;
            setPresetParam (id - 1);
        }
        else if (id >= 101)
        {
            loadUserPreset (id - 101);
        }
    };
    addAndMakeVisible (presetBox);

    saveButton.setColour (juce::TextButton::buttonColourId, refui::panel2);
    saveButton.setColour (juce::TextButton::textColourOffId, refui::text);
    saveButton.onClick = [this] { savePresetFile(); };
    addAndMakeVisible (saveButton);

    libraryButton.setColour (juce::TextButton::buttonColourId, refui::panel2);
    libraryButton.setColour (juce::TextButton::textColourOffId, refui::text);
    libraryButton.onClick = [this]
    {
        auto folder = proc.getPresetsFolder();
        folder.createDirectory();
        folder.revealToUser();
    };
    addAndMakeVisible (libraryButton);

    // ---- preset chips ------------------------------------------------------
    static const char* const chipNames[] = { "Natural", "Pop", "R&B", "Trap — Hard", "Soft", "Robot" };
    for (int i = 0; i < 6; ++i)
    {
        auto b = std::make_unique<juce::TextButton> (juce::String (juce::CharPointer_UTF8 (chipNames[i])));
        b->setColour (juce::TextButton::buttonColourId, juce::Colour (0xff121824));
        b->setColour (juce::TextButton::buttonOnColourId, juce::Colour (0xff16302f));
        b->setColour (juce::TextButton::textColourOffId, juce::Colour (0xffb9c6d8));
        b->setColour (juce::TextButton::textColourOnId, refui::accent);
        b->getProperties().set ("corner", 15.0);
        b->setClickingTogglesState (true);
        b->setRadioGroupId (777);
        b->onClick = [this, i] { activeUserPreset = -1; setPresetParam (i); };
        addAndMakeVisible (*b);
        chipButtons[(size_t) i] = std::move (b);
    }

    addPresetButton.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff121824));
    addPresetButton.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffb9c6d8));
    addPresetButton.getProperties().set ("corner", 15.0);
    addPresetButton.setTooltip (utf8 ("Сохранить текущие настройки ручек как свой пресет"));
    addPresetButton.onClick = [this] { savePresetFile(); };
    addAndMakeVisible (addPresetButton);

    // ---- knobs -------------------------------------------------------------
    const juce::String knobNames[] { "Retune", utf8 ("Коррекция"), utf8 ("Формант"), utf8 ("Тепло"), utf8 ("Воздух"), utf8 ("Компресс") };
    const juce::Colour knobColours[] = { refui::accent, refui::accent, refui::amber,
                                         refui::amber, refui::blue, refui::blue };
    const char* const knobIds[] = { refid::retune, refid::correction, refid::formant,
                                    refid::warmth, refid::air, refid::comp };

    for (int i = 0; i < 6; ++i)
    {
        auto& k = knobs[(size_t) i];
        k.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
        k.setRotaryParameters (juce::MathConstants<float>::pi * 1.25f,
                               juce::MathConstants<float>::pi * 2.75f, true);
        k.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        k.setColour (juce::Slider::rotarySliderFillColourId, knobColours[i]);
        k.setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colour (0xff222b3c));
        k.setName (knobNames[i]);
        k.setVelocityBasedMode (false);
        k.setMouseDragSensitivity (180);
        addAndMakeVisible (k);

        knobAttachments[(size_t) i] =
            std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, knobIds[i], k);

        auto& lab = knobValueLabels[(size_t) i];
        lab.setJustificationType (juce::Justification::centred);
        lab.setColour (juce::Label::textColourId, refui::muted);
        lab.setFont (refui::font (10.5f, false));
        lab.setInterceptsMouseClicks (false, false);
        addAndMakeVisible (lab);
    }

    // pretty value strings (the slider text box is hidden; labels under the knobs show these)
    knobs[0].textFromValueFunction = [] (double v)
    {
        return juce::String (juce::roundToInt (2.0 + (v / 100.0) * (v / 100.0) * 300.0)) + utf8 (" мс");
    };
    knobs[1].textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + "%"; };
    knobs[2].textFromValueFunction = [] (double v)
    {
        const int n = juce::roundToInt (v);
        return n > 0 ? "+" + juce::String (n) + " st" : (n < 0 ? juce::String (n) + " st" : juce::String ("0"));
    };
    for (int i = 3; i < 6; ++i)
        knobs[(size_t) i].textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v)) + "%"; };

    // ---- key / scale / auto ------------------------------------------------
    keyBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff111826));
    keyBox.setColour (juce::ComboBox::textColourId, refui::text);
    keyBox.getProperties().set ("bigFont", true);
    keyBox.getProperties().set ("corner", 11.0);
    keyBox.addItemList (RefTuneAudioProcessor::getKeyNames(), 1);
    addAndMakeVisible (keyBox);
    keyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, refid::key, keyBox);

    scaleBox.setColour (juce::ComboBox::backgroundColourId, juce::Colour (0xff111826));
    scaleBox.setColour (juce::ComboBox::textColourId, refui::text);
    scaleBox.getProperties().set ("bigFont", true);
    scaleBox.getProperties().set ("corner", 11.0);
    scaleBox.addItemList (RefTuneAudioProcessor::getScaleNames(), 1);
    addAndMakeVisible (scaleBox);
    scaleAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, refid::scale, scaleBox);

    addAndMakeVisible (autoKeyToggle);
    autoKeyAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, refid::autoKey, autoKeyToggle);

    // ---- right column: apply button ----------------------------------------
    applyButton.getProperties().set ("accent", true);
    applyButton.setColour (juce::TextButton::buttonColourId, refui::accent);
    applyButton.setColour (juce::TextButton::textColourOffId, refui::accentInk);
    applyButton.onClick = [this]
    {
        juce::AlertWindow::showMessageBoxAsync (juce::MessageBoxIconType::InfoIcon, "RefTune",
            utf8 ("Анализ песни и MatchEQ появятся на этапе 4. Сейчас это каркас интерфейса (этап 1)."),
            utf8 ("Ок"), this);
    };
    addAndMakeVisible (applyButton);

    // ---- preset combo items -------------------------------------------------
    refreshUserPresets();

    setSize (kEditorW, kEditorH);
    startTimerHz (10);
}

RefTuneAudioProcessorEditor::~RefTuneAudioProcessorEditor()
{
    stopTimer();
    setLookAndFeel (nullptr);
}

// ---------------------------------------------------------------------------
void RefTuneAudioProcessorEditor::resized()
{
    // top bar
    libraryButton.setBounds (kEditorW - 18 - 104, 12, 104, 30);
    saveButton.setBounds (libraryButton.getX() - 8 - 96, 12, 96, 30);
    presetBox.setBounds (saveButton.getX() - 8 - 190, 12, 190, 30);

    // left column
    chipButtons[0]->setBounds (22, 88, 78, 30);
    chipButtons[1]->setBounds (108, 88, 62, 30);
    chipButtons[2]->setBounds (178, 88, 64, 30);
    chipButtons[3]->setBounds (250, 88, 104, 30);
    chipButtons[4]->setBounds (22, 126, 66, 30);
    chipButtons[5]->setBounds (96, 126, 70, 30);
    addPresetButton.setBounds (174, 126, 78, 30);

    for (int i = 0; i < 6; ++i)
    {
        const int x = 26 + i * 76;
        knobs[(size_t) i].setBounds (x, 192, 60, 60);
        knobValueLabels[(size_t) i].setBounds (x - 9, 268, 78, 16);
    }

    keyBox.setBounds (22, 338, 140, 40);
    scaleBox.setBounds (172, 338, 150, 40);
    autoKeyToggle.setBounds (332, 338, 156, 40);

    // right column
    dropZoneRect = { 530, 86, 410, 108 };
    applyButton.setBounds (530, 402, 410, 36);
}

// ---------------------------------------------------------------------------
void RefTuneAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (refui::panel);

    // right column: faint blue wash at the top
    {
        juce::ColourGradient wash (refui::blue.withAlpha (0.04f), 0.0f, (float) kTopH,
                                   refui::blue.withAlpha (0.0f), 0.0f, (float) (kTopH + 260), false);
        g.setGradientFill (wash);
        g.fillRect (kSplitX + 1, kTopH, kEditorW - kSplitX - 1, 260);
    }

    paintTopBar (g);
    paintLeftCaptions (g);
    paintReferencePanel (g);
    paintBottomBar (g);

    // divider between columns
    g.setColour (refui::line);
    g.fillRect (kSplitX, kTopH, 1, kEditorH - kTopH - kBottomH);
}

void RefTuneAudioProcessorEditor::paintTopBar (juce::Graphics& g)
{
    const juce::Rectangle<int> bar (0, 0, kEditorW, kTopH);
    juce::ColourGradient grad (juce::Colour (0xff182031), 0.0f, 0.0f,
                               juce::Colour (0xff131925), 0.0f, (float) kTopH, false);
    g.setGradientFill (grad);
    g.fillRect (bar);
    g.setColour (refui::line);
    g.fillRect (0, kTopH - 1, kEditorW, 1);

    // logo dot + glow
    g.setColour (refui::accent.withAlpha (0.16f));
    g.fillEllipse (16.0f, 16.0f, 22.0f, 22.0f);
    g.setColour (refui::accent);
    g.fillEllipse (22.0f, 22.0f, 10.0f, 10.0f);

    g.setColour (refui::text);
    g.setFont (refui::font (15.0f, true));
    g.drawText ("REFTUNE", 40, 0, 96, kTopH, juce::Justification::centredLeft, false);

    g.setColour (refui::muted);
    g.setFont (refui::font (11.0f, false));
    g.drawText (utf8 ("vocal tuner  ·  reference match"), 134, 0, 240, kTopH, juce::Justification::centredLeft, false);

    g.setFont (refui::font (10.5f, true));
    g.drawText (utf8 ("ПРЕСЕТ"), 466, 0, 62, kTopH, juce::Justification::centredRight, false);
}

void RefTuneAudioProcessorEditor::paintLeftCaptions (juce::Graphics& g)
{
    drawCaption (g, utf8 ("СТИЛЬ АВТОТЮНА"), 22, 66);
    drawCaption (g, utf8 ("РУЧКИ"), 22, 170);
    drawCaption (g, utf8 ("НОТЫ"), 22, 298);
    drawCaption (g, utf8 ("ТОНАЛЬНОСТЬ"), 22, 320);
    drawCaption (g, utf8 ("ГАММА"), 172, 320);

    // knob names
    const juce::String knobNames[] { "Retune", utf8 ("Коррекция"), utf8 ("Формант"), utf8 ("Тепло"), utf8 ("Воздух"), utf8 ("Компресс") };
    for (int i = 0; i < 6; ++i)
    {
        const int x = 26 + i * 76;
        g.setColour (juce::Colour (0xffc7d3e3));
        g.setFont (refui::font (11.5f, true));
        g.drawText (knobNames[i], x - 10, 252, 80, 16, juce::Justification::centred, false);
    }

    g.setColour (refui::muted);
    g.setFont (refui::font (11.0f, false));
    g.drawText (utf8 ("v0.3  ·  автотюн + тембр (формант/тепло/воздух/компресс)  ·  анализ песни — этап 4"),
                22, 398, 490, 16, juce::Justification::centredLeft, false);
}

void RefTuneAudioProcessorEditor::paintReferencePanel (juce::Graphics& g)
{
    drawCaption (g, utf8 ("РЕФЕРЕНС — ГОЛОС КАК В ПЕСНЕ"), 530, 66, 410);

    // ---- drop zone ---------------------------------------------------------
    {
        const auto r = dropZoneRect.toFloat();
        juce::Path rounded;
        rounded.addRoundedRectangle (r, 13.0f);

        g.setColour (refui::blue.withAlpha (dragging ? 0.10f : 0.05f));
        g.fillPath (rounded);

        // dashed outline
        juce::Path dashed;
        const float dashes[] = { 6.0f, 4.0f };
        juce::PathStrokeType (1.5f).createDashedStroke (dashed, rounded, dashes, 2);
        g.setColour (dragging ? refui::accent : juce::Colour (0xff35506e));
        g.strokePath (dashed, juce::PathStrokeType (1.5f));

        // decorative waveform
        const auto wave = juce::Rectangle<float> ((float) dropZoneRect.getX() + 16.0f,
                                                  (float) dropZoneRect.getY() + 12.0f,
                                                  (float) dropZoneRect.getWidth() - 32.0f, 36.0f);
        const int n = 58;
        const float barStep = wave.getWidth() / (float) n;
        for (int i = 0; i < n; ++i)
        {
            const float t = (float) i / (float) (n - 1);
            const float env = 0.32f + 0.68f * std::abs (std::sin (t * 9.0f + 0.7f * std::sin (t * 23.0f))
                                                       * std::cos (t * 3.1f + 0.4f));
            const float h = juce::jmax (3.0f, env * 32.0f);
            const juce::Rectangle<float> bar (wave.getX() + (float) i * barStep + barStep * 0.25f,
                                              wave.getCentreY() - h * 0.5f, barStep * 0.5f, h);
            g.setColour (refui::blue.withAlpha (0.85f));
            g.fillRoundedRectangle (bar, 1.5f);
        }

        g.setColour (refui::accent.withAlpha (0.22f));
        g.fillRect ((float) dropZoneRect.getX() + 16.0f, wave.getCentreY(),
                    (float) dropZoneRect.getWidth() - 32.0f, 1.0f);

        // texts
        if (referenceName.isEmpty())
        {
            g.setColour (refui::text);
            g.setFont (refui::font (13.0f, true));
            g.drawText (utf8 ("Перетащи песню сюда или нажми"),
                        dropZoneRect.getX(), dropZoneRect.getY() + 55, dropZoneRect.getWidth(), 18,
                        juce::Justification::centred, true);

            g.setColour (refui::muted);
            g.setFont (refui::font (10.5f, false));
            g.drawText (utf8 ("WAV · MP3 · FLAC · OGG  ·  лучше отдельный вокал, но можно и весь трек"),
                        dropZoneRect.getX(), dropZoneRect.getY() + 74, dropZoneRect.getWidth(), 14,
                        juce::Justification::centred, true);
        }
        else
        {
            g.setColour (refui::text);
            g.setFont (refui::font (13.0f, true));
            g.drawText (referenceName, dropZoneRect.getX() + 12, dropZoneRect.getY() + 55,
                        dropZoneRect.getWidth() - 24, 18, juce::Justification::centred, true);

            g.setColour (refui::muted);
            g.setFont (refui::font (10.5f, false));
            g.drawText (utf8 ("Файл выбран  ·  анализ и кривая тембра — этап 4"),
                        dropZoneRect.getX(), dropZoneRect.getY() + 74, dropZoneRect.getWidth(), 14,
                        juce::Justification::centred, true);
        }
    }

    // ---- progress track + status ------------------------------------------
    {
        const juce::Rectangle<float> bar (530.0f, 206.0f, 410.0f, 5.0f);
        g.setColour (juce::Colour (0xff1d2637));
        g.fillRoundedRectangle (bar, 2.5f);

        g.setColour (refui::muted);
        g.setFont (refui::font (11.0f, false));
        g.drawText (referenceName.isEmpty() ? utf8 ("Анализ: ожидает файл")
                                            : utf8 ("Анализ: ") + referenceName,
                    530, 216, 300, 16, juce::Justification::centredLeft, true);
        g.drawText (referenceName.isEmpty() ? juce::String() : utf8 ("ожидает этапа 4"),
                    830, 216, 110, 16, juce::Justification::centredRight, false);
    }

    // ---- found boxes -------------------------------------------------------
    {
        struct Box { juce::Rectangle<float> r; juce::String caption; juce::String value; };
        const Box boxes[] = {
            { { 530.0f, 240.0f, 130.0f, 54.0f }, utf8 ("НАЙДЕНО"), utf8 ("—") },
            { { 668.0f, 240.0f, 130.0f, 54.0f }, utf8 ("ТЕМП"),    utf8 ("—") },
            { { 806.0f, 240.0f, 134.0f, 54.0f }, utf8 ("ЯРКОСТЬ"), utf8 ("—") },
        };
        for (const auto& b : boxes)
        {
            fillRounded (g, b.r, 11.0f, juce::Colour (0xff111826), refui::line);
            g.setColour (refui::muted);
            g.setFont (refui::font (10.0f, true));
            g.drawText (b.caption, (int) b.r.getX() + 11, (int) b.r.getY() + 8, (int) b.r.getWidth() - 20, 12,
                        juce::Justification::centredLeft, false);
            g.setColour (refui::text);
            g.setFont (refui::font (15.0f, true));
            g.drawText (b.value,
                        (int) b.r.getX() + 11, (int) b.r.getY() + 24, (int) b.r.getWidth() - 20, 20,
                        juce::Justification::centredLeft, false);
        }
    }

    // ---- EQ / tone curve box ----------------------------------------------
    {
        const juce::Rectangle<float> box (530.0f, 304.0f, 410.0f, 88.0f);
        fillRounded (g, box, 11.0f, juce::Colour (0xff101725), refui::line);

        g.setColour (refui::muted);
        g.setFont (refui::font (10.0f, true));
        g.drawText (utf8 ("КРИВАЯ ТЕМБРА ИЗ ПЕСНИ"), 542, 312, 220, 12, juce::Justification::centredLeft, false);

        // legend
        g.setFont (refui::font (10.0f, false));
        g.setColour (refui::blue);
        g.fillRoundedRectangle (787.0f, 317.0f, 10.0f, 2.0f, 1.0f);
        g.drawText (utf8 ("референс"), 800, 312, 48, 12, juce::Justification::centredLeft, false);
        g.setColour (refui::accent);
        g.fillRoundedRectangle (862.0f, 317.0f, 10.0f, 2.0f, 1.0f);
        g.setColour (refui::muted);
        g.drawText (utf8 ("твой голос"), 875, 312, 58, 12, juce::Justification::centredLeft, false);

        const juce::Rectangle<float> graph (542.0f, 336.0f, 386.0f, 46.0f);

        g.setColour (juce::Colour (0xff1d2839));
        for (int i = 1; i <= 3; ++i)
            g.fillRect (graph.getX(), graph.getY() + graph.getHeight() * (float) i / 4.0f, graph.getWidth(), 1.0f);

        auto refY = [] (float t)
        {
            return 0.58f - 0.34f * std::exp (-std::pow ((t - 0.62f) / 0.27f, 2.0f)) + 0.04f * std::sin (t * 9.0f + 1.0f);
        };
        auto myY = [] (float t)
        {
            return 0.64f - 0.28f * std::exp (-std::pow ((t - 0.68f) / 0.30f, 2.0f)) + 0.03f * std::sin (t * 9.0f + 1.3f);
        };
        auto toY = [&graph] (float v)
        {
            return graph.getY() + juce::jlimit (0.0f, 1.0f, v) * graph.getHeight();
        };

        const int steps = 64;
        juce::Path refLine, myLine;
        for (int i = 0; i <= steps; ++i)
        {
            const float t = (float) i / (float) steps;
            const float x = graph.getX() + t * graph.getWidth();
            if (i == 0) { refLine.startNewSubPath (x, toY (refY (t))); myLine.startNewSubPath (x, toY (myY (t))); }
            else        { refLine.lineTo (x, toY (refY (t)));         myLine.lineTo (x, toY (myY (t))); }
        }

        juce::Path refFill (refLine);
        refFill.lineTo (graph.getRight(), graph.getBottom());
        refFill.lineTo (graph.getX(), graph.getBottom());
        refFill.closeSubPath();
        juce::ColourGradient fillGrad (refui::blue.withAlpha (0.22f), 0.0f, graph.getY(),
                                       refui::blue.withAlpha (0.0f), 0.0f, graph.getBottom(), false);
        g.setGradientFill (fillGrad);
        g.fillPath (refFill);

        g.setColour (refui::blue.withAlpha (0.8f));
        g.strokePath (refLine, juce::PathStrokeType (1.8f));

        juce::Path dashedCurve;
        const float curveDashes[] = { 5.0f, 4.0f };
        juce::PathStrokeType (1.6f).createDashedStroke (dashedCurve, myLine, curveDashes, 2);
        g.setColour (refui::accent.withAlpha (0.8f));
        g.strokePath (dashedCurve, juce::PathStrokeType (1.6f));

        g.setColour (refui::muted.withAlpha (0.7f));
        g.setFont (refui::font (9.5f, false));
        g.drawText (utf8 ("пример графика"), 852, 362, 68, 12, juce::Justification::centredRight, false);
    }

    // ---- saved profiles ----------------------------------------------------
    drawCaption (g, utf8 ("СОХРАНЁННЫЕ ПРОФИЛИ"), 530, 452, 300);
    g.setColour (refui::muted);
    g.setFont (refui::font (11.5f, false));
    g.drawText (utf8 ("Пока пусто — профили из песен появятся на этапе 4."),
                530, 474, 410, 16, juce::Justification::centredLeft, false);

    // ---- how-it-works box --------------------------------------------------
    {
        const juce::Rectangle<float> box (530.0f, 500.0f, 410.0f, 98.0f);
        fillRounded (g, box, 11.0f, juce::Colour (0xff151c29), refui::line);

        g.setColour (refui::muted);
        g.setFont (refui::font (10.0f, true));
        g.drawText (utf8 ("ЧТО ДАЁТ АНАЛИЗ ПЕСНИ"), 542, 509, 300, 12, juce::Justification::centredLeft, false);

        g.setColour (juce::Colour (0xffb9c6d8));
        g.setFont (refui::font (11.0f, false));
        const juce::String lines[] = {
            utf8 ("• тональность и гамма  →  автотюн"),
            utf8 ("• кривая тембра  →  MatchEQ"),
            utf8 ("• яркость и плотность  →  Тепло / Воздух / Компресс"),
            utf8 ("• темп и стиль  →  характер тюна"),
        };
        int y = 526;
        for (const auto& line : lines)
        {
            g.drawText (line, 542, y, 386, 15, juce::Justification::centredLeft, false);
            y += 17;
        }
    }
}

void RefTuneAudioProcessorEditor::paintBottomBar (juce::Graphics& g)
{
    const int y = kEditorH - kBottomH;
    g.setColour (juce::Colour (0xff10151e));
    g.fillRect (0, y, kEditorW, kBottomH);
    g.setColour (refui::line);
    g.fillRect (0, y, kEditorW, 1);

    // badges
    const auto badgeFont = refui::font (11.5f, true);
    auto drawBadge = [&] (int x, const juce::String& text, const juce::String& okSuffix = {})
    {
        const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, text));
        const int okW = okSuffix.isEmpty() ? 0
                                           : (int) std::ceil (juce::GlyphArrangement::getStringWidth (badgeFont, okSuffix)) + 6;
        const int w = tw + okW + 22;
        const juce::Rectangle<float> r ((float) x, (float) y + 9.0f, (float) w, 28.0f);
        fillRounded (g, r, 14.0f, juce::Colour (0xff131b29), refui::line);
        g.setFont (badgeFont);
        g.setColour (juce::Colour (0xffb9c6d8));
        g.drawText (text, x + 11, y, tw + 2, kBottomH, juce::Justification::centredLeft, false);
        if (okSuffix.isNotEmpty())
        {
            g.setColour (refui::accent);
            g.drawText (okSuffix, x + 11 + tw + 4, y, okW, kBottomH, juce::Justification::centredLeft, false);
        }
        return x + w + 8;
    };

    int bx = 18;

    const float liveHz = proc.getDisplayPitchHz();
    if (liveHz > 20.0f)
    {
        const int midi = juce::roundToInt (69.0 + 12.0 * std::log2 ((double) liveHz / 440.0));
        bx = drawBadge (bx, utf8 ("Питч: ") + midiNoteName (midi),
                        juce::String (juce::roundToInt (liveHz)) + utf8 (" Гц"));
    }
    else
    {
        bx = drawBadge (bx, utf8 ("Питч: —"));
    }

    const double srForLatency = proc.getSampleRate() > 0.0 ? proc.getSampleRate() : 48000.0;
    const int lat = proc.getLatencySamples();
    bx = drawBadge (bx, utf8 ("Задержка: ") + juce::String (juce::roundToInt (1000.0 * (double) lat / srForLatency)) + utf8 (" мс"));

    const double sr = proc.getSampleRate();
    bx = drawBadge (bx, sr > 0.0 ? juce::String (juce::roundToInt (sr / 1000.0)) + utf8 (" кГц · стерео") : utf8 ("— кГц · стерео"));

    // chain, right aligned
    const juce::StringArray items { utf8 ("Вход"), utf8 ("Питч"), utf8 ("Тюн"), utf8 ("MatchEQ"), utf8 ("Тепло"), utf8 ("Компр"), utf8 ("Выход") };
    const int hotA = 2, hotB = 3;
    const auto chainFont = refui::font (11.5f, true);
    const float arrowW = 16.0f;
    int total = 0;
    for (int i = 0; i < items.size(); ++i)
    {
        const int tw = (int) std::ceil (juce::GlyphArrangement::getStringWidth (chainFont, items[i]));
        total += tw + 16;
        if (i < items.size() - 1)
            total += (int) arrowW;
    }

    float x = (float) (kEditorW - 18 - total);
    const auto cy = (float) y + (float) kBottomH * 0.5f;
    g.setFont (chainFont);
    for (int i = 0; i < items.size(); ++i)
    {
        const bool hot = (i == hotA || i == hotB);
        const float tw = juce::GlyphArrangement::getStringWidth (chainFont, items[i]);
        const juce::Rectangle<float> pill (x, cy - 11.0f, tw + 16.0f, 22.0f);
        fillRounded (g, pill, 7.0f,
                     hot ? juce::Colour (0xff16302f) : juce::Colour (0xff161f2e),
                     hot ? refui::accent.withAlpha (0.8f) : refui::line);
        g.setColour (hot ? refui::accent : juce::Colour (0xff9fb0c7));
        g.drawText (items[i], pill.toNearestInt(), juce::Justification::centred, false);
        x = pill.getRight();
        if (i < items.size() - 1)
        {
            g.setColour (juce::Colour (0xff4b5c74));
            g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x86\x92")),
                        (int) x, (int) cy - 8, (int) arrowW, 16, juce::Justification::centred, false);
            x += arrowW;
        }
    }
}

// ---------------------------------------------------------------------------
int RefTuneAudioProcessorEditor::currentPresetIndex() const
{
    if (auto* p = dynamic_cast<juce::AudioParameterChoice*> (proc.apvts.getParameter (refid::preset)))
        return p->getIndex();
    return RefTuneAudioProcessor::presetCustomIndex;
}

void RefTuneAudioProcessorEditor::setPresetParam (int index)
{
    if (auto* p = proc.apvts.getParameter (refid::preset))
        p->setValueNotifyingHost (p->convertTo0to1 ((float) index));
}

void RefTuneAudioProcessorEditor::refreshUserPresets()
{
    presetBox.clear (juce::dontSendNotification);

    const auto names = RefTuneAudioProcessor::getPresetNames();
    for (int i = 0; i < names.size(); ++i)
        presetBox.addItem (names[i], i + 1);

    userPresetFiles.clear();
    auto folder = proc.getPresetsFolder();
    if (folder.isDirectory())
    {
        auto files = folder.findChildFiles (juce::File::findFiles, false, "*.json");
        files.sort();
        for (int i = 0; i < files.size(); ++i)
        {
            presetBox.addItem (juce::String (juce::CharPointer_UTF8 ("\xe2\x98\x85 ")) + utf8 ("Мой пресет ") + files[i].getFileNameWithoutExtension().fromLastOccurrenceOf ("_", false, false),
                               101 + i);
            userPresetFiles.add (files[i].getFullPathName());
        }
    }

    const int idx = currentPresetIndex();
    const int wantId = (idx >= 0 && idx < RefTuneAudioProcessor::numBuiltinPresets) ? idx + 1 : 7;
    presetBox.setSelectedId (wantId, juce::dontSendNotification);
}

void RefTuneAudioProcessorEditor::savePresetFile()
{
    auto folder = proc.getPresetsFolder();
    folder.createDirectory();

    int n = 1;
    juce::File f;
    do { f = folder.getChildFile ("user_" + juce::String (n) + ".json"); ++n; } while (f.existsAsFile() && n < 5000);

    auto* obj = new juce::DynamicObject();
    const char* const ids[] = { refid::retune, refid::correction, refid::formant,
                                refid::warmth, refid::air, refid::comp, refid::key, refid::scale };
    for (auto* id : ids)
        if (auto* pv = proc.apvts.getRawParameterValue (id))
            obj->setProperty (id, (double) pv->load());

    f.replaceWithText (juce::JSON::toString (juce::var (obj), true));

    setPresetParam (RefTuneAudioProcessor::presetCustomIndex);
    activeUserPreset = -1;
    refreshUserPresets();

    activeUserPreset = userPresetFiles.size() - 1;
    if (activeUserPreset >= 0)
        presetBox.setSelectedId (101 + activeUserPreset, juce::dontSendNotification);
}

void RefTuneAudioProcessorEditor::loadUserPreset (int userIndex)
{
    if (userIndex < 0 || userIndex >= userPresetFiles.size())
        return;

    const auto parsed = juce::JSON::parse (juce::File (userPresetFiles[userIndex]));
    if (auto* obj = parsed.getDynamicObject())
    {
        const char* const ids[] = { refid::retune, refid::correction, refid::formant,
                                    refid::warmth, refid::air, refid::comp, refid::key, refid::scale };
        for (auto* id : ids)
        {
            if (obj->hasProperty (id))
                if (auto* p = proc.apvts.getParameter (id))
                    p->setValueNotifyingHost (p->convertTo0to1 ((float) (double) obj->getProperty (id)));
        }

        activeUserPreset = userIndex;
        setPresetParam (RefTuneAudioProcessor::presetCustomIndex);
    }
}

// ---------------------------------------------------------------------------
void RefTuneAudioProcessorEditor::selectReferenceFile (const juce::File& file)
{
    if (! file.existsAsFile())
        return;

    proc.setReferenceFilePath (file.getFullPathName());
    referenceName = file.getFileName();
    repaint();
}

bool RefTuneAudioProcessorEditor::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (isAudioFileExtension (juce::File (f).getFileExtension()))
            return true;
    return false;
}

void RefTuneAudioProcessorEditor::filesDropped (const juce::StringArray& files, int, int)
{
    dragging = false;
    for (const auto& f : files)
    {
        const juce::File file (f);
        if (file.existsAsFile() && isAudioFileExtension (file.getFileExtension()))
        {
            selectReferenceFile (file);
            break;
        }
    }
    repaint();
}

void RefTuneAudioProcessorEditor::fileDragEnter (const juce::StringArray&, int, int)
{
    if (! dragging) { dragging = true; repaint(); }
}

void RefTuneAudioProcessorEditor::fileDragExit (const juce::StringArray&)
{
    if (dragging) { dragging = false; repaint(); }
}

void RefTuneAudioProcessorEditor::mouseUp (const juce::MouseEvent& e)
{
    if (! dropZoneRect.contains (e.getPosition()))
        return;

    chooser = std::make_unique<juce::FileChooser> (utf8 ("Выбери песню-референс"), juce::File(),
                                                   "*.wav;*.mp3;*.flac;*.ogg;*.aiff;*.aif;*.m4a");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (f.existsAsFile())
                                  selectReferenceFile (f);
                          });
}

// ---------------------------------------------------------------------------
void RefTuneAudioProcessorEditor::timerCallback()
{
    for (int i = 0; i < 6; ++i)
        knobValueLabels[(size_t) i].setText (knobs[(size_t) i].getTextFromValue (knobs[(size_t) i].getValue()),
                                             juce::dontSendNotification);

    const int idx = currentPresetIndex();

    for (int i = 0; i < 6; ++i)
        chipButtons[(size_t) i]->setToggleState (idx == i, juce::dontSendNotification);

    int wantId;
    if (idx >= 0 && idx < RefTuneAudioProcessor::presetCustomIndex)
    {
        activeUserPreset = -1;
        wantId = idx + 1;
    }
    else
    {
        wantId = activeUserPreset >= 0 ? 101 + activeUserPreset : 7;
    }

    if (presetBox.getSelectedId() != wantId)
        presetBox.setSelectedId (wantId, juce::dontSendNotification);

    // sample rate badge may change after the host prepares the plugin
    repaint (0, kEditorH - kBottomH, kEditorW, kBottomH);
}
