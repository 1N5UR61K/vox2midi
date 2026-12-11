#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/PitchView.h"
#include "ui/DrumPad.h"
#include "ui/BeatSequencer.h"

namespace v2m
{

using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;

// Rotary knob with a caption, bound to a parameter.
class Knob : public juce::Component
{
public:
    Knob (juce::AudioProcessorValueTreeState&, const juce::String& paramID, const juce::String& caption, const juce::String& tooltip);
    void setAccent (juce::Colour);
    void resized() override;

    juce::Slider slider;
private:
    juce::Label label;
    std::unique_ptr<SliderAttachment> attachment;
};

// A tile you can drag into a DAW to drop the generated .mid file.
class MidiDragTile : public juce::Component
{
public:
    void setFile (const juce::File&);
    juce::File getFile() const { return file; }
    void setAccent (juce::Colour c) { accent = c; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

private:
    juce::File file;
    bool dragging = false;
    juce::Colour accent = theme::melody;
};

class Vox2MidiEditor : public juce::AudioProcessorEditor,
                       private juce::Timer
{
public:
    explicit Vox2MidiEditor (Vox2MidiProcessor&);
    ~Vox2MidiEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void updateMode();
    void loadAudio();
    void convert();
    void toggleRecording();
    void saveMidiAs();
    void setStatus (const juce::String&, bool error = false);
    int sidePanelWidth() const;

    static constexpr int kMinWidth = 920, kMinHeight = 620, kMaxWidth = 2400, kMaxHeight = 1600;
    static constexpr const char* kWidthProp  = "editorWidth";
    static constexpr const char* kHeightProp = "editorHeight";

    Vox2MidiProcessor& proc;
    theme::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };
    Mode shownMode = Mode::Melody;

    // Header
    juce::TextButton melodyButton { "MELODY" }, beatButton { "BEAT" };
    juce::Slider melodyChannel, beatChannel;
    juce::Label channelLabel;
    juce::ToggleButton passThrough { "Monitor audio" };
    std::unique_ptr<SliderAttachment> melodyChannelAtt, beatChannelAtt;
    std::unique_ptr<ButtonAttachment> passThroughAtt;

    // Melody page
    PitchView pitchView;
    Knob mGate, mConf, mStability, mRelease, mOctave, mBendRange;
    juce::ComboBox keyBox, scaleBox;
    juce::Label keyLabel, scaleLabel;
    juce::ToggleButton bendToggle { "Pitch bend" };
    std::unique_ptr<ComboAttachment> keyAtt, scaleAtt;
    std::unique_ptr<ButtonAttachment> bendAtt;

    // Beat page
    std::vector<std::unique_ptr<DrumPad>> pads;
    BeatSequencer sequencer;
    Knob bGate, bSens, bRetrigger, bLength;
    juce::TextButton clearAllButton { "Clear all training" };
    juce::Label beatHint;
    std::array<int, kNumDrumSlots> seenHits {};

    // Shared
    juce::ToggleButton dynVelToggle { "Dynamic velocity" }, dynVelToggleBeat { "Dynamic velocity" };
    Knob velocityKnob, velocityKnobBeat;
    std::unique_ptr<ButtonAttachment> dynVelAtt, dynVelAttBeat;

    // Footer: file conversion + recording
    juce::TextButton loadButton { "Load audio..." }, convertButton { "Convert to MIDI" };
    juce::TextButton recordButton { "Record" }, saveButton { "Save .mid..." };
    juce::Label fileLabel, statusLabel, headAudio, headLive, headResult;
    MidiDragTile dragTile;
    juce::File audioFile;
    std::unique_ptr<juce::FileChooser> chooser;
    std::shared_ptr<std::atomic<float>> convertProgress;
    bool converting = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Vox2MidiEditor)
};

} // namespace v2m
