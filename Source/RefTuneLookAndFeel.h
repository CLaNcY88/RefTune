#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

namespace refui
{
    inline const juce::Colour bg        { 0xff0b0e13 };
    inline const juce::Colour panel     { 0xff141922 };
    inline const juce::Colour panel2    { 0xff1a2130 };
    inline const juce::Colour line      { 0xff263042 };
    inline const juce::Colour text      { 0xffe7eef7 };
    inline const juce::Colour muted     { 0xff8d9bb0 };
    inline const juce::Colour accent    { 0xff5eead4 };
    inline const juce::Colour amber     { 0xfff59e0b };
    inline const juce::Colour blue      { 0xff60a5fa };
    inline const juce::Colour accentInk { 0xff04221e };

    inline juce::Font font (float height, bool bold = false)
    {
        auto opts = juce::FontOptions (height);
        if (bold)
            opts = opts.withStyle ("Bold");
        return juce::Font (opts);
    }
}

// ---------------------------------------------------------------------------
class RefTuneLookAndFeel : public juce::LookAndFeel_V4
{
public:
    RefTuneLookAndFeel()
    {
        setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xff161c28));
        setColour (juce::PopupMenu::textColourId, refui::text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, juce::Colour (0xff22324a));
        setColour (juce::PopupMenu::highlightedTextColourId, refui::accent);
        setColour (juce::PopupMenu::headerTextColourId, refui::muted);
        setColour (juce::AlertWindow::backgroundColourId, juce::Colour (0xff161c28));
        setColour (juce::AlertWindow::textColourId, refui::text);
        setColour (juce::AlertWindow::outlineColourId, refui::line);
    }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height,
                           float sliderPos, float rotaryStartAngle, float rotaryEndAngle,
                           juce::Slider& slider) override
    {
        auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) width, (float) height).reduced (2.0f);
        const auto radius = juce::jmin (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto centre = bounds.getCentre();
        const auto angle  = rotaryStartAngle + sliderPos * (rotaryEndAngle - rotaryStartAngle);

        const auto trackColour = slider.findColour (juce::Slider::rotarySliderOutlineColourId);
        const auto fillColour  = slider.findColour (juce::Slider::rotarySliderFillColourId);

        // track arc
        juce::Path track;
        track.addCentredArc (centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f,
                             rotaryStartAngle, rotaryEndAngle, true);
        g.setColour (trackColour);
        g.strokePath (track, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // value arc
        if (sliderPos > 0.002f)
        {
            juce::Path valueArc;
            valueArc.addCentredArc (centre.x, centre.y, radius - 3.0f, radius - 3.0f, 0.0f,
                                    rotaryStartAngle, angle, true);
            g.setColour (fillColour);
            g.strokePath (valueArc, juce::PathStrokeType (4.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // cap
        const auto capR = radius - 6.5f;
        if (capR > 2.0f)
        {
            juce::ColourGradient grad (juce::Colour (0xff2a3549), centre.x - capR * 0.5f, centre.y - capR * 0.6f,
                                       juce::Colour (0xff141a26), centre.x + capR * 0.55f, centre.y + capR * 0.65f, false);
            g.setGradientFill (grad);
            g.fillEllipse (juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (centre));

            g.setColour (juce::Colours::white.withAlpha (0.05f));
            g.drawEllipse (juce::Rectangle<float> (capR * 2.0f, capR * 2.0f).withCentre (centre), 1.0f);

            // pointer
            const auto dx = std::sin (angle);
            const auto dy = -std::cos (angle);
            const juce::Point<float> p1 (centre.x + dx * capR * 0.30f, centre.y + dy * capR * 0.30f);
            const juce::Point<float> p2 (centre.x + dx * capR * 0.86f, centre.y + dy * capR * 0.86f);
            g.setColour (juce::Colours::white.withAlpha (0.92f));
            g.drawLine (juce::Line<float> (p1, p2), 2.2f);
        }
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& button, const juce::Colour& backgroundColour,
                               bool shouldDrawButtonAsHighlighted, bool shouldDrawButtonAsDown) override
    {
        auto bounds = button.getLocalBounds().toFloat().reduced (0.5f);
        const auto corner = (float) (double) button.getProperties().getWithDefault ("corner", 10.0);
        const bool on = button.getToggleState();
        const bool isAccent = (bool) button.getProperties().getWithDefault ("accent", false);

        auto base = backgroundColour;
        if (shouldDrawButtonAsDown)      base = base.darker (0.15f);
        else if (shouldDrawButtonAsHighlighted) base = base.brighter (0.07f);

        g.setColour (base);
        g.fillRoundedRectangle (bounds, corner);

        const auto border = isAccent ? refui::accent.darker (0.15f)
                                     : (on ? refui::accent.withAlpha (0.75f) : refui::line);
        g.setColour (border);
        g.drawRoundedRectangle (bounds, corner, 1.0f);
    }

    juce::Font getTextButtonFont (juce::TextButton&, int) override
    {
        return refui::font (12.5f, true);
    }

    void drawComboBox (juce::Graphics& g, int width, int height, bool /*isButtonDown*/,
                       int /*buttonX*/, int /*buttonY*/, int /*buttonW*/, int /*buttonH*/,
                       juce::ComboBox& box) override
    {
        auto b = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (0.5f);
        const auto corner = (float) (double) box.getProperties().getWithDefault ("corner", 9.0);
        g.setColour (box.findColour (juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle (b, corner);
        g.setColour (refui::line);
        g.drawRoundedRectangle (b, corner, 1.0f);

        const auto cx = (float) width - 16.0f;
        const auto cy = (float) height * 0.5f;
        juce::Path arrow;
        arrow.startNewSubPath (cx - 4.5f, cy - 2.5f);
        arrow.lineTo (cx, cy + 2.5f);
        arrow.lineTo (cx + 4.5f, cy - 2.5f);
        g.setColour (refui::muted);
        g.strokePath (arrow, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    juce::Font getComboBoxFont (juce::ComboBox& box) override
    {
        const bool big = (bool) box.getProperties().getWithDefault ("bigFont", false);
        return refui::font (big ? 16.0f : 13.0f, true);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& button,
                           bool /*shouldDrawButtonAsHighlighted*/, bool /*shouldDrawButtonAsDown*/) override
    {
        auto b = button.getLocalBounds().toFloat().reduced (0.5f);
        const bool on = button.getToggleState();

        g.setColour (juce::Colour (0xff122624));
        g.fillRoundedRectangle (b, 9.0f);
        g.setColour (juce::Colour (0xff2b6f68));
        g.drawRoundedRectangle (b, 9.0f, 1.0f);

        // switch
        auto sw = juce::Rectangle<float> (10.0f, b.getCentreY() - 6.0f, 22.0f, 12.0f);
        g.setColour (on ? refui::accent : juce::Colour (0xff2a3648));
        g.fillRoundedRectangle (sw, 6.0f);
        g.setColour (on ? juce::Colour (0xff0c3a35) : juce::Colour (0xff8d9bb0));
        g.fillEllipse ((on ? sw.getRight() - 11.0f : sw.getX() + 1.0f), sw.getY() + 1.0f, 10.0f, 10.0f);

        g.setColour (on ? refui::accent : refui::muted);
        g.setFont (refui::font (11.5f, true));
        g.drawText (button.getButtonText(),
                    juce::Rectangle<int> (38, 0, button.getWidth() - 40, button.getHeight()),
                    juce::Justification::centredLeft, true);
    }
};
