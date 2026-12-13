#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

namespace v2m::theme
{

inline const juce::Colour bg        { 0xff0f1117 };
inline const juce::Colour panel     { 0xff171a23 };
inline const juce::Colour panelHi   { 0xff1e2230 };
inline const juce::Colour line      { 0xff2a3040 };
inline const juce::Colour text      { 0xffe9ebf2 };
inline const juce::Colour dim       { 0xff8a90a3 };
inline const juce::Colour melody    { 0xff35e0c4 };
inline const juce::Colour beat      { 0xffff8a3d };
inline const juce::Colour chord     { 0xffb48cff };
inline const juce::Colour rec       { 0xffff4d5e };

inline juce::Font font (float size, bool bold = false)
{
    return juce::Font (juce::FontOptions (size, bold ? juce::Font::bold : juce::Font::plain));
}

class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel()
    {
        setColour (juce::ResizableWindow::backgroundColourId, bg);
        setColour (juce::Label::textColourId, text);
        setColour (juce::Slider::textBoxTextColourId, text);
        setColour (juce::Slider::textBoxOutlineColourId, juce::Colours::transparentBlack);
        setColour (juce::Slider::textBoxBackgroundColourId, juce::Colours::transparentBlack);
        setColour (juce::ComboBox::backgroundColourId, panelHi);
        setColour (juce::ComboBox::outlineColourId, line);
        setColour (juce::ComboBox::textColourId, text);
        setColour (juce::ComboBox::arrowColourId, dim);
        setColour (juce::PopupMenu::backgroundColourId, panelHi);
        setColour (juce::PopupMenu::textColourId, text);
        setColour (juce::PopupMenu::highlightedBackgroundColourId, line);
        setColour (juce::TextButton::buttonColourId, panelHi);
        setColour (juce::TextButton::textColourOffId, text);
        setColour (juce::TextButton::textColourOnId, bg);
        setColour (juce::ToggleButton::textColourId, text);
    }

    void setAccent (juce::Colour c)
    {
        accent = c;
        setColour (juce::TextButton::buttonOnColourId, c);
        setColour (juce::ToggleButton::tickColourId, c);
    }

    juce::Colour getAccent() const { return accent; }

    void drawRotarySlider (juce::Graphics& g, int x, int y, int w, int h, float pos,
                           float startAngle, float endAngle, juce::Slider& s) override
    {
        auto bounds = juce::Rectangle<float> ((float) x, (float) y, (float) w, (float) h).reduced (4.0f);
        const float radius = std::min (bounds.getWidth(), bounds.getHeight()) * 0.5f;
        const auto centre = bounds.getCentre();
        const float stroke = std::max (3.0f, radius * 0.16f);
        const float angle = startAngle + pos * (endAngle - startAngle);
        const auto colour = s.findColour (juce::Slider::rotarySliderFillColourId);

        juce::Path track;
        track.addCentredArc (centre.x, centre.y, radius - stroke, radius - stroke, 0.0f, startAngle, endAngle, true);
        g.setColour (line);
        g.strokePath (track, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        juce::Path value;
        value.addCentredArc (centre.x, centre.y, radius - stroke, radius - stroke, 0.0f, startAngle, angle, true);
        g.setColour (colour);
        g.strokePath (value, juce::PathStrokeType (stroke, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        const float inner = radius - stroke * 2.2f;
        g.setColour (panelHi);
        g.fillEllipse (centre.x - inner, centre.y - inner, inner * 2, inner * 2);

        juce::Path tick;
        tick.addRoundedRectangle (-1.5f, -inner, 3.0f, inner * 0.55f, 1.5f);
        g.setColour (text);
        g.fillPath (tick, juce::AffineTransform::rotation (angle).translated (centre));
    }

    void drawButtonBackground (juce::Graphics& g, juce::Button& b, const juce::Colour& bgColour,
                               bool highlighted, bool down) override
    {
        auto r = b.getLocalBounds().toFloat().reduced (0.5f);
        auto c = b.getToggleState() ? b.findColour (juce::TextButton::buttonOnColourId) : bgColour;
        if (highlighted) c = c.brighter (0.08f);
        if (down)        c = c.darker (0.1f);
        g.setColour (c);
        g.fillRoundedRectangle (r, 6.0f);
        if (! b.getToggleState())
        {
            g.setColour (line);
            g.drawRoundedRectangle (r, 6.0f, 1.0f);
        }
    }

    juce::Font getTextButtonFont (juce::TextButton&, int h) override
    {
        return font (std::min (14.0f, (float) h * 0.5f), true);
    }

    void drawToggleButton (juce::Graphics& g, juce::ToggleButton& b, bool highlighted, bool) override
    {
        auto r = b.getLocalBounds().toFloat();
        auto sw = r.removeFromLeft (34.0f).withSizeKeepingCentre (30.0f, 16.0f);
        const bool on = b.getToggleState();

        g.setColour (on ? accent : line);
        g.fillRoundedRectangle (sw, 8.0f);
        const float knob = 12.0f;
        const float kx = on ? sw.getRight() - knob - 2.0f : sw.getX() + 2.0f;
        g.setColour (on ? bg : (highlighted ? text : dim));
        g.fillEllipse (kx, sw.getCentreY() - knob * 0.5f, knob, knob);

        g.setColour (text);
        g.setFont (font (13.0f));
        g.drawText (b.getButtonText(), r.withTrimmedLeft (4.0f), juce::Justification::centredLeft);
    }

    juce::Font getComboBoxFont (juce::ComboBox&) override        { return font (13.0f); }
    juce::Font getPopupMenuFont() override                       { return font (13.0f); }
    juce::Font getLabelFont (juce::Label& l) override            { return l.getFont(); }

    juce::Label* createSliderTextBox (juce::Slider& s) override
    {
        auto* l = LookAndFeel_V4::createSliderTextBox (s);
        l->setFont (font (12.0f));
        l->setColour (juce::Label::textColourId, dim);
        return l;
    }

private:
    juce::Colour accent = melody;
};

} // namespace v2m::theme
