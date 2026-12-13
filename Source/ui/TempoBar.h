#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace v2m
{

class Vox2MidiProcessor;

// A number you drag up/down or scroll to change, or double-click to type.
// Ctrl = fine steps, Alt-click = back to the default. (Same feel as
// Sourceweaver's BPM box.)
class BpmBox : public juce::Label
{
public:
    BpmBox();

    void setValue (double v, juce::NotificationType = juce::sendNotification);
    double getValue() const { return value; }
    void setLocked (bool);   // following the DAW: shows its tempo, can't be changed

    std::function<void()> onValueChange;

    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void paint (juce::Graphics&) override;

private:
    void textWasEdited() override;
    static juce::String format (double v);

    double value = 120.0, dragStart = 120.0;
    float anchorY = 0.0f;
    bool locked = false;
};

// Play / Stop for the clock. Draws a triangle (stopped: click to play) or a
// square (running: click to stop).
class TransportButton : public juce::Button
{
public:
    TransportButton() : juce::Button ("Play") {}
    void setState (bool isRunning, bool hostInCharge);
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void paintButton (juce::Graphics&, bool over, bool down) override;

private:
    bool runningNow = false, host = true;   // set on the first refresh
    juce::Colour accent;
};

// Tempo section: Play/Stop, BPM (or the DAW's, when synced), Tap, Click (metronome),
// Sync, and Quantize with its grid.
class TempoBar : public juce::Component
{
public:
    explicit TempoBar (Vox2MidiProcessor&);
    ~TempoBar() override;

    void refresh();   // from the editor's timer
    void setAccent (juce::Colour);
    void resized() override;
    void paint (juce::Graphics&) override;

    std::function<void (const juce::String&)> onStatus;
    void tap();   // the Tap button, or the T key

private:

    Vox2MidiProcessor& proc;
    TransportButton transport;
    BpmBox bpmBox;
    juce::TextButton tapButton { "Tap" }, clickButton { "Click" }, syncButton { "Sync" }, quantizeButton { "Quantize" };
    juce::ComboBox gridBox;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> clickAtt, syncAtt, quantizeAtt;
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> gridAtt;
    std::vector<double> tapTimes;
    float tapGlow = 0.0f;
    juce::Colour accent;
    bool showSync = false;
};

} // namespace v2m
