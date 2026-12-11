#include "PitchView.h"
#include "Theme.h"
#include "dsp/Scales.h"

namespace v2m
{

PitchView::PitchView()
{
    pitches.fill (-1.0f);
    notes.fill (-1);
    accent = theme::melody;
}

void PitchView::push (float pitch, int note, float levelDb, float gateDb)
{
    pitches[(size_t) head] = pitch;
    notes[(size_t) head] = note;
    head = (head + 1) % kLen;
    level = levelDb;
    gate = gateDb;

    // Follow the voice vertically, gently.
    const float target = note >= 0 ? (float) note : (pitch >= 0 ? pitch : centre);
    if (std::abs (target - centre) > 7.0f)
        centre += (target - centre) * 0.25f;
    centre = juce::jlimit (20.0f, 108.0f, centre);
    repaint();
}

void PitchView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (area, 10.0f);

    auto meter = area.removeFromRight (18.0f).reduced (5.0f, 12.0f);
    auto gutter = area.removeFromLeft (44.0f);
    auto roll = area.reduced (0.0f, 10.0f);

    const float range = 26.0f;
    const float lo = std::floor (centre - range * 0.5f);
    const float rowH = roll.getHeight() / range;
    auto yFor = [&] (float p) { return roll.getBottom() - (p - lo + 0.5f) * rowH; };

    // Note rows
    for (int n = (int) lo; n < (int) (lo + range); ++n)
    {
        const float y = yFor ((float) n) - rowH * 0.5f;
        const bool inScale = scales::inScale (n, scaleKey, scaleIndex);
        const bool black = juce::MidiMessage::isMidiNoteBlack (n);

        g.setColour (inScale ? theme::panelHi.withAlpha (black ? 0.55f : 1.0f) : theme::panel.darker (0.25f));
        g.fillRect (roll.getX(), y, roll.getWidth(), rowH - 1.0f);

        if (n % 12 == 0 || rowH > 13.0f)
        {
            g.setColour (n % 12 == 0 ? theme::text : theme::dim);
            g.setFont (theme::font (std::min (11.0f, rowH * 0.9f), n % 12 == 0));
            g.drawText (scales::noteName (n), gutter.withY (y).withHeight (rowH).reduced (6.0f, 0.0f),
                        juce::Justification::centredRight);
        }
    }

    const float dx = roll.getWidth() / (float) (kLen - 1);
    auto idx = [&] (int i) { return (size_t) ((head + i) % kLen); };

    // Triggered notes as blocks
    for (int i = 0; i < kLen;)
    {
        const int n = notes[idx (i)];
        int j = i + 1;
        while (j < kLen && notes[idx (j)] == n) ++j;
        if (n >= 0 && n >= (int) lo && n < (int) (lo + range))
        {
            juce::Rectangle<float> r (roll.getX() + (float) i * dx, yFor ((float) n) - rowH * 0.5f,
                                      std::max (2.0f, (float) (j - i) * dx), rowH - 1.0f);
            g.setColour (accent.withAlpha (0.85f));
            g.fillRoundedRectangle (r, std::min (4.0f, rowH * 0.3f));
        }
        i = j;
    }

    // Raw pitch trace
    juce::Path trace;
    bool drawing = false;
    for (int i = 0; i < kLen; ++i)
    {
        const float p = pitches[idx (i)];
        if (p < 0.0f || p < lo - 1.0f || p > lo + range + 1.0f) { drawing = false; continue; }
        const float x = roll.getX() + (float) i * dx, y = yFor (p);
        if (! drawing) trace.startNewSubPath (x, y); else trace.lineTo (x, y);
        drawing = true;
    }
    g.setColour (theme::text.withAlpha (0.9f));
    g.strokePath (trace, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Current note badge
    const int current = notes[idx (kLen - 1)];
    auto badge = juce::Rectangle<float> (roll.getRight() - 104.0f, roll.getY() + 8.0f, 92.0f, 48.0f);
    g.setColour (theme::bg.withAlpha (0.85f));
    g.fillRoundedRectangle (badge, 8.0f);
    g.setColour (current >= 0 ? accent : theme::line);
    g.drawRoundedRectangle (badge, 8.0f, 1.5f);
    if (current >= 0)
    {
        g.setFont (theme::font (28.0f, true));
        g.setColour (accent);
        g.drawText (scales::noteName (current), badge, juce::Justification::centred);
    }
    else
    {
        g.setFont (theme::font (12.0f));
        g.setColour (theme::dim);
        g.drawText ("sing or hum", badge, juce::Justification::centred);
    }

    // Level meter with gate marker
    auto toY = [&] (float db) { return meter.getBottom() - juce::jmap (juce::jlimit (-80.0f, 0.0f, db), -80.0f, 0.0f, 0.0f, meter.getHeight()); };
    g.setColour (theme::line);
    g.fillRoundedRectangle (meter, 3.0f);
    const float top = toY (level);
    g.setColour (level > gate ? accent : theme::dim);
    g.fillRoundedRectangle (meter.withTop (top), 3.0f);
    g.setColour (theme::text);
    g.fillRect (meter.getX() - 3.0f, toY (gate) - 1.0f, meter.getWidth() + 6.0f, 2.0f);
}

} // namespace v2m
