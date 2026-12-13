#include "TempoBar.h"
#include "Theme.h"
#include "PluginProcessor.h"

namespace v2m
{

// ---------------------------------------------------------------------------
// BpmBox
// ---------------------------------------------------------------------------
BpmBox::BpmBox()
{
    setEditable (false, true, false);   // double-click to type
    setJustificationType (juce::Justification::centred);
    setColour (juce::Label::textColourId, theme::text);
    setColour (juce::Label::backgroundColourId, theme::panelHi);
    setColour (juce::Label::outlineColourId, theme::line);
    setColour (juce::Label::backgroundWhenEditingColourId, theme::bg);
    setColour (juce::Label::textWhenEditingColourId, theme::text);
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    setFont (theme::font (15.0f, true));
    setValue (120.0, juce::dontSendNotification);
}

juce::String BpmBox::format (double v)
{
    const double r = std::round (v);
    return std::abs (v - r) < 0.005 ? juce::String ((int) r) : juce::String (v, 2);
}

void BpmBox::setValue (double v, juce::NotificationType n)
{
    v = juce::jlimit (20.0, 300.0, std::round (v * 100.0) / 100.0);
    const bool changed = v != value;
    value = v;
    if (! isBeingEdited())
        setText (format (v), juce::dontSendNotification);
    if (changed && n != juce::dontSendNotification && onValueChange)
        onValueChange();
}

void BpmBox::setLocked (bool l)
{
    if (l == locked) return;
    locked = l;
    setEditable (false, ! l, false);
    setMouseCursor (l ? juce::MouseCursor::NormalCursor : juce::MouseCursor::UpDownResizeCursor);
    setColour (juce::Label::textColourId, l ? theme::dim : theme::text);
    repaint();
}

void BpmBox::mouseDown (const juce::MouseEvent& e)
{
    dragStart = value;
    anchorY = e.position.y;
    if (! locked && e.mods.isAltDown())
        setValue (120.0);
}

void BpmBox::mouseDrag (const juce::MouseEvent& e)
{
    if (locked || e.mods.isAltDown()) return;
    const double perPixel = e.mods.isCtrlDown() ? 0.02 : 0.5;
    setValue (dragStart + (anchorY - e.position.y) * perPixel);
    dragStart = value;   // re-anchor so switching Ctrl mid-drag doesn't jump
    anchorY = e.position.y;
}

void BpmBox::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! locked) juce::Label::mouseDoubleClick (e);
}

void BpmBox::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (locked) return;
    const float d = std::abs (w.deltaY) > std::abs (w.deltaX) ? w.deltaY : -w.deltaX;
    if (d == 0.0f) return;
    const double step = e.mods.isCtrlDown() ? 0.1 : 1.0;
    setValue (value + (d > 0 ? step : -step));
}

void BpmBox::textWasEdited()
{
    const auto t = getText().retainCharacters ("0123456789.,").replaceCharacter (',', '.');
    if (t.isNotEmpty()) setValue (t.getDoubleValue());
    else setValue (value, juce::dontSendNotification);
    setText (format (value), juce::dontSendNotification);
}

void BpmBox::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (findColour (juce::Label::backgroundColourId));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (findColour (juce::Label::outlineColourId));
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    if (! isBeingEdited())
    {
        g.setColour (findColour (juce::Label::textColourId));
        g.setFont (getFont());
        g.drawText (getText(), getLocalBounds().withTrimmedRight (10), juce::Justification::centred);
    }

    if (! locked)
    {
        // Small up/down arrows: it can be dragged.
        auto a = getLocalBounds().toFloat().removeFromRight (14.0f).reduced (3.0f, 9.0f);
        juce::Path p;
        p.addTriangle (a.getCentreX(), a.getY(), a.getRight(), a.getCentreY() - 1.0f, a.getX(), a.getCentreY() - 1.0f);
        p.addTriangle (a.getX(), a.getCentreY() + 1.0f, a.getRight(), a.getCentreY() + 1.0f, a.getCentreX(), a.getBottom());
        g.setColour (theme::dim);
        g.fillPath (p);
    }
}

// ---------------------------------------------------------------------------
// TransportButton
// ---------------------------------------------------------------------------
void TransportButton::setState (bool isRunning, bool hostInCharge)
{
    if (isRunning == runningNow && hostInCharge == host) return;
    runningNow = isRunning;
    host = hostInCharge;
    setTooltip (host ? juce::String ("The DAW's transport is in charge: the clock runs while the DAW plays")
                     : runningNow ? juce::String ("Stop the clock: nothing is recorded into the take or the loop while stopped\n(the live MIDI still goes out)")
                                  : juce::String ("Play: start the clock (from the top of the loop)"));
    repaint();
}

void TransportButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (runningNow ? accent.withAlpha (host ? 0.15f : 0.25f) : theme::panelHi.brighter (over ? 0.1f : 0.0f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (runningNow ? accent.withAlpha (host ? 0.5f : 0.9f) : theme::line);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);

    auto icon = r.withSizeKeepingCentre (11.0f, 11.0f).translated (down ? 0.5f : 0.0f, down ? 0.5f : 0.0f);
    g.setColour (host ? theme::dim : theme::text);
    if (runningNow)
        g.fillRoundedRectangle (icon.reduced (0.5f), 1.5f);   // stop
    else
    {
        juce::Path p;
        p.addTriangle (icon.getX() + 1.0f, icon.getY(), icon.getRight(), icon.getCentreY(), icon.getX() + 1.0f, icon.getBottom());
        g.fillPath (p);
    }
}

// ---------------------------------------------------------------------------
// TempoBar
// ---------------------------------------------------------------------------
TempoBar::TempoBar (Vox2MidiProcessor& p) : proc (p)
{
    accent = theme::melody;

    transport.onClick = [this]
    {
        if (proc.isHostControlled())
        {
            if (onStatus) onStatus ("The DAW is in charge: the clock runs while the DAW plays");
            return;
        }
        proc.setRunning (! proc.isRunning());
    };
    addAndMakeVisible (transport);

    bpmBox.setTooltip ("Tempo in BPM. Drag up/down or scroll to change it (hold Ctrl for fine steps).\n"
                       "Double-click to type a value, Alt-click for 120.\n"
                       "In a DAW with Sync on, this follows the DAW's tempo.");
    bpmBox.setValue (proc.getBpm(), juce::dontSendNotification);
    bpmBox.onValueChange = [this] { proc.setBpm (bpmBox.getValue()); };
    addAndMakeVisible (bpmBox);

    tapButton.setTooltip ("Tap tempo: click in time, at least twice. A pause of 2 seconds starts over.");
    tapButton.onClick = [this] { tap(); };
    addAndMakeVisible (tapButton);

    clickButton.setClickingTogglesState (true);
    clickButton.setTooltip ("Metronome: a woodblock click on every beat (beat 1 of the bar a little higher).\n"
                            "Only for listening: it's never part of the MIDI. Use headphones,\n"
                            "or the microphone may hear the click as a hit.");
    clickAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::click, clickButton);
    addAndMakeVisible (clickButton);

    syncButton.setClickingTogglesState (true);
    syncButton.setTooltip ("Follow the DAW: its tempo, and its bars for the grid and the click.");
    syncAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::sync, syncButton);
    addChildComponent (syncButton);

    quantizeButton.setClickingTogglesState (true);
    quantizeButton.setTooltip ("Snap the notes you've played to the grid, in the view and in the exported MIDI.\n"
                               "It never changes what was played: switch it off to get the original timing back.");
    quantizeAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::quantize, quantizeButton);
    addAndMakeVisible (quantizeButton);

    gridBox.addItemList (notelengths::names(), 1);
    gridBox.setTooltip ("Quantize grid: 1/16 = sixteenth notes, T = triplets, D = dotted.");
    gridAtt = std::make_unique<juce::AudioProcessorValueTreeState::ComboBoxAttachment> (proc.apvts, ParamIDs::qGrid, gridBox);
    addAndMakeVisible (gridBox);
}

TempoBar::~TempoBar() = default;

void TempoBar::setAccent (juce::Colour c)
{
    accent = c;
    transport.setAccent (c);
    repaint();
}

void TempoBar::refresh()
{
    transport.setState (proc.isRunning(), proc.isHostControlled());
    const bool synced = proc.isSyncedToHost();
    if (! bpmBox.isBeingEdited())
        bpmBox.setValue (proc.getBpm(), juce::dontSendNotification);
    bpmBox.setLocked (synced);

    if (proc.hostHasTempo() != showSync)
    {
        showSync = proc.hostHasTempo();
        syncButton.setVisible (showSync);
        resized();
    }

    if (tapGlow > 0.0f)
    {
        tapGlow = std::max (0.0f, tapGlow - 0.12f);
        tapButton.setColour (juce::TextButton::buttonColourId, theme::panelHi.interpolatedWith (accent, tapGlow * 0.6f));
    }
}

void TempoBar::tap()
{
    tapGlow = 1.0f;
    if (proc.isSyncedToHost())
    {
        if (onStatus) onStatus ("The tempo follows the DAW. Turn Sync off to tap your own.");
        return;
    }

    // The tempo from the average gap between the last few taps; a pause of 2 s starts over.
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (! tapTimes.empty() && now - tapTimes.back() > 2000.0) tapTimes.clear();
    tapTimes.push_back (now);
    if (tapTimes.size() > 6) tapTimes.erase (tapTimes.begin());
    if (tapTimes.size() < 2) return;
    const double gap = (tapTimes.back() - tapTimes.front()) / (double) (tapTimes.size() - 1);
    if (gap <= 0.0) return;
    bpmBox.setValue (std::round (60000.0 / gap * 10.0) / 10.0);
}

void TempoBar::paint (juce::Graphics& g)
{
    g.setColour (theme::dim);
    g.setFont (theme::font (11.0f, true));
    g.drawText ("TEMPO", getLocalBounds().removeFromLeft (52), juce::Justification::centredLeft);

    // Divider before Quantize
    const int x = quantizeButton.getX() - 9;
    g.setColour (theme::line);
    g.fillRect (x, 8, 1, getHeight() - 16);
}

void TempoBar::resized()
{
    auto r = getLocalBounds().reduced (0, 4);
    r.removeFromLeft (52);
    transport.setBounds (r.removeFromLeft (32));
    r.removeFromLeft (6);
    bpmBox.setBounds (r.removeFromLeft (74));
    r.removeFromLeft (6);
    tapButton.setBounds (r.removeFromLeft (46));
    r.removeFromLeft (6);
    clickButton.setBounds (r.removeFromLeft (54));
    if (showSync)
    {
        r.removeFromLeft (6);
        syncButton.setBounds (r.removeFromLeft (54));
    }
    r.removeFromLeft (18);
    quantizeButton.setBounds (r.removeFromLeft (84));
    r.removeFromLeft (6);
    gridBox.setBounds (r.removeFromLeft (72));
}

} // namespace v2m
