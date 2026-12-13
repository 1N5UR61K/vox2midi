#include "DrumPad.h"
#include "Theme.h"
#include "PluginProcessor.h"

namespace v2m
{

DrumPad::DrumPad (int slotIndex, Vox2MidiProcessor& p) : slot (slotIndex), proc (p)
{
    nameLabel.setText (proc.getPadName (slot), juce::dontSendNotification);
    nameLabel.setFont (theme::font (20.0f, true));
    nameLabel.setColour (juce::Label::textColourId, theme::text);
    nameLabel.setColour (juce::Label::backgroundWhenEditingColourId, theme::bg);
    nameLabel.setColour (juce::Label::textWhenEditingColourId, theme::text);
    nameLabel.setColour (juce::Label::outlineWhenEditingColourId, theme::line);
    nameLabel.setBorderSize ({});
    nameLabel.setEditable (true, false, false);   // click to rename
    nameLabel.setMouseCursor (juce::MouseCursor::IBeamCursor);
    nameLabel.setTooltip ("Click to rename this pad");
    nameLabel.onTextChange = [this]
    {
        proc.setPadName (slot, nameLabel.getText());
        nameLabel.setText (proc.getPadName (slot), juce::dontSendNotification);
        repaint();
    };
    addAndMakeVisible (nameLabel);

    noteSlider.setSliderStyle (juce::Slider::IncDecButtons);
    noteSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 40, 22);
    noteSlider.setTooltip ("MIDI note this sound plays");
    addAndMakeVisible (noteSlider);
    noteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (proc.apvts, ParamIDs::bNote (slot), noteSlider);
    noteParam = proc.apvts.getParameter (ParamIDs::bNote (slot));

    trainButton.setClickingTogglesState (false);
    trainButton.setTooltip ("Click, then make this sound 5-10 times. Click again to stop.");
    trainButton.onClick = [this] { if (onTrain) onTrain (slot, ! training); };
    addAndMakeVisible (trainButton);

    clearButton.setTooltip ("Forget the examples recorded for this pad");
    clearButton.onClick = [this] { if (onClear) onClear (slot); };
    addAndMakeVisible (clearButton);

    anyButton.setClickingTogglesState (false);
    anyButton.setTooltip ("Any sound plays this pad: every hit goes here and the other pads stop listening.\n"
                          "What they already recorded in the loop keeps playing.\n"
                          "For sounds that won't train, or just for fun. Click again to switch it off.");
    anyButton.onClick = [this] { if (onAny) onAny (slot, anyPad != slot); };
    addAndMakeVisible (anyButton);

    inputButton.setClickingTogglesState (false);
    inputButton.setTooltip ("This pad's input. Off: it takes no hits at all (a sound it would have\n"
                            "taken goes to the next closest pad). Handy when a pad picks up sounds\n"
                            "that aren't meant for it. What it already recorded keeps playing.");
    inputButton.onClick = [this]
    {
        const bool on = ! proc.isPadInputOn (slot);
        proc.setPadInputOn (slot, on);
        updateInputButton();
        if (onStatus) onStatus (proc.getPadName (slot) + (on ? ": input on" : ": input off, it takes no hits"));
    };
    addAndMakeVisible (inputButton);
    updateInputButton();
}

void DrumPad::updateInputButton()
{
    inputOn = proc.isPadInputOn (slot);
    inputButton.setButtonText (inputOn ? "In" : "Off");
    inputButton.setToggleState (! inputOn, juce::dontSendNotification);
    repaint();
}

void DrumPad::setAnyPad (int a)
{
    if (a == anyPad) return;
    anyPad = a;
    anyButton.setToggleState (a == slot, juce::dontSendNotification);
    repaint();
}

void DrumPad::flash (float velocity01)
{
    glow = std::max (glow, 0.35f + 0.65f * velocity01);
    repaint();
}

void DrumPad::tick()
{
    if (noteParam != nullptr)
    {
        const int n = (int) noteParam->convertFrom0to1 (noteParam->getValue());
        if (n != shownNote) { shownNote = n; repaint(); }
    }
    if (proc.isPadInputOn (slot) != inputOn)
        updateInputButton();
    if (! nameLabel.isBeingEdited() && nameLabel.getText() != proc.getPadName (slot))
        nameLabel.setText (proc.getPadName (slot), juce::dontSendNotification);

    if (glow > 0.0f)
    {
        glow = std::max (0.0f, glow - 0.08f);
        repaint();
    }
}

void DrumPad::setExampleCount (int n)
{
    if (n != examples) { examples = n; repaint(); }
    clearButton.setEnabled (n > 0);
}

void DrumPad::setTraining (bool t)
{
    if (t == training) return;
    training = t;
    trainButton.setButtonText (t ? "Stop" : "Train");
    trainButton.setToggleState (t, juce::dontSendNotification);
    repaint();
}

void DrumPad::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    g.setColour (theme::panelHi.interpolatedWith (theme::beat, glow * 0.55f));
    g.fillRoundedRectangle (r, 10.0f);
    const bool isAny = anyPad == slot;
    const bool deaf = (anyPad >= 0 && ! isAny) || ! inputOn;   // not listening
    g.setColour (training ? theme::rec : isAny ? theme::beat : (glow > 0.0f ? theme::beat.withAlpha (0.6f + 0.4f * glow) : theme::line));
    g.drawRoundedRectangle (r, 10.0f, training || isAny ? 2.0f : 1.0f);

    auto content = r.reduced (14.0f, 10.0f);
    auto header = content.removeFromTop (28.0f);

    g.setFont (theme::font (12.0f));
    g.setColour (training ? theme::rec : theme::dim);
    const juce::String status = training ? "Listening... make the sound"
                              : isAny ? juce::String ("any sound")
                              : ! inputOn ? juce::String ("input off")
                              : anyPad >= 0 ? juce::String ("input off (Any)")
                              : examples > 0 ? juce::String (examples) + " example" + (examples == 1 ? "" : "s")
                              : slot < 3 ? juce::String ("built-in")
                                         : juce::String ("train me");
    g.drawText (status, header, juce::Justification::centredRight);

    // Big note name in the middle of the pad
    auto middle = content.withTrimmedBottom (64.0f);
    if (shownNote >= 0 && middle.getHeight() > 30.0f)
    {
        g.setFont (theme::font (std::min (40.0f, middle.getHeight() * 0.6f), true));
        g.setColour (glow > 0.0f ? theme::text : theme::dim.withAlpha (0.55f));
        g.drawText (juce::MidiMessage::getMidiNoteName (shownNote, true, true, 4), middle, juce::Justification::centred);
    }

    if (deaf)
    {
        g.setColour (theme::bg.withAlpha (0.45f));
        g.fillRoundedRectangle (r, 10.0f);
    }
}

void DrumPad::resized()
{
    auto r = getLocalBounds().reduced (14, 10);
    nameLabel.setBounds (r.removeFromTop (28).withTrimmedRight (std::max (90, r.getWidth() / 2)));
    r.removeFromTop (6);
    auto bottom = r.removeFromBottom (28);
    const int buttons = 54 + 4 + 48 + 4 + 40 + 4 + 38;
    const int w = juce::jlimit (56, 110, bottom.getWidth() - buttons - 6);
    auto right = bottom.removeFromRight (buttons);
    trainButton.setBounds (right.removeFromLeft (54));
    right.removeFromLeft (4);
    clearButton.setBounds (right.removeFromLeft (48));
    right.removeFromLeft (4);
    anyButton.setBounds (right.removeFromLeft (40));
    right.removeFromLeft (4);
    inputButton.setBounds (right);
    bottom.removeFromRight (6);
    noteSlider.setBounds (bottom.removeFromLeft (w).withSizeKeepingCentre (w, 26));
}

} // namespace v2m
