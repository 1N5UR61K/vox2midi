#include "DrumPad.h"
#include "Theme.h"
#include "PluginProcessor.h"

namespace v2m
{

DrumPad::DrumPad (int slotIndex, juce::AudioProcessorValueTreeState& apvts) : slot (slotIndex)
{
    noteSlider.setSliderStyle (juce::Slider::IncDecButtons);
    noteSlider.setTextBoxStyle (juce::Slider::TextBoxLeft, false, 40, 22);
    noteSlider.setTooltip ("MIDI note this sound plays");
    addAndMakeVisible (noteSlider);
    noteAttachment = std::make_unique<juce::AudioProcessorValueTreeState::SliderAttachment> (apvts, ParamIDs::bNote (slot), noteSlider);
    noteParam = apvts.getParameter (ParamIDs::bNote (slot));

    trainButton.setClickingTogglesState (false);
    trainButton.setTooltip ("Click, then make this sound 5-10 times. Click again to stop.");
    trainButton.onClick = [this] { if (onTrain) onTrain (slot, ! training); };
    addAndMakeVisible (trainButton);

    clearButton.setTooltip ("Forget the examples recorded for this pad");
    clearButton.onClick = [this] { if (onClear) onClear (slot); };
    addAndMakeVisible (clearButton);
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
    g.setColour (training ? theme::rec : (glow > 0.0f ? theme::beat.withAlpha (0.6f + 0.4f * glow) : theme::line));
    g.drawRoundedRectangle (r, 10.0f, training ? 2.0f : 1.0f);

    auto content = r.reduced (14.0f, 10.0f);
    auto header = content.removeFromTop (28.0f);
    g.setColour (theme::text);
    g.setFont (theme::font (20.0f, true));
    g.drawText (drumSlotName (slot), header, juce::Justification::centredLeft);

    g.setFont (theme::font (12.0f));
    g.setColour (training ? theme::rec : theme::dim);
    const juce::String status = training ? "Listening... make the sound"
                              : examples > 0 ? juce::String (examples) + " example" + (examples == 1 ? "" : "s")
                              : slot == 3 ? juce::String ("train me")
                                          : juce::String ("built-in");
    g.drawText (status, header, juce::Justification::centredRight);

    // Big note name in the middle of the pad
    auto middle = content.withTrimmedBottom (64.0f);
    if (shownNote >= 0 && middle.getHeight() > 30.0f)
    {
        g.setFont (theme::font (std::min (40.0f, middle.getHeight() * 0.6f), true));
        g.setColour (glow > 0.0f ? theme::text : theme::dim.withAlpha (0.55f));
        g.drawText (juce::MidiMessage::getMidiNoteName (shownNote, true, true, 4), middle, juce::Justification::centred);
    }
}

void DrumPad::resized()
{
    auto r = getLocalBounds().reduced (14, 10);
    r.removeFromTop (34);
    auto bottom = r.removeFromBottom (28);
    clearButton.setBounds (bottom.removeFromRight (60));
    bottom.removeFromRight (6);
    trainButton.setBounds (bottom.removeFromRight (70));
    bottom.removeFromRight (8);
    const int w = std::min (bottom.getWidth(), 110);
    noteSlider.setBounds (bottom.removeFromLeft (w).withSizeKeepingCentre (w, 26));
}

} // namespace v2m
