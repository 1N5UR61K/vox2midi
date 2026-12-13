#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "PluginProcessor.h"
#include "ui/Theme.h"
#include "ui/DrumPad.h"
#include "ui/BeatSequencer.h"
#include "ui/TakeView.h"
#include "ui/TempoBar.h"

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

// A tile you drag into a DAW (or onto the desktop) to drop a .mid file.
// The file is made when the drag starts, so it always has the latest notes.
class MidiDragTile : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    std::function<juce::File()> makeFile;

    void setText (const juce::String& main, const juce::String& sub, bool ready);
    void setAccent (juce::Colour c) { accent = c; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { dragging = false; }

private:
    juce::String mainText, subText;
    bool ready = false, dragging = false;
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
    void updateTakeTools();
    void loadAudio();
    void convert();
    void saveFile (const juce::File& source);
    void clearTake();
    void setStatus (const juce::String&, bool error = false);
    int sidePanelWidth() const;

    static constexpr int kMinWidth = 1000, kMinHeight = 700, kMaxWidth = 2400, kMaxHeight = 1600;
    static constexpr const char* kWidthProp  = "editorWidth";
    static constexpr const char* kHeightProp = "editorHeight";

    Vox2MidiProcessor& proc;
    theme::LookAndFeel lnf;
    juce::TooltipWindow tooltips { this, 600 };
    Mode shownMode = Mode::Melody;

    // Header
    juce::TextButton melodyButton { "MELODY" }, chordButton { "CHORD" }, beatButton { "BEAT" };
    juce::Slider melodyChannel, chordChannel, beatChannel;
    juce::Label channelLabel;
    juce::ToggleButton passThrough { "Monitor audio" };
    std::unique_ptr<SliderAttachment> melodyChannelAtt, chordChannelAtt, beatChannelAtt;
    std::unique_ptr<ButtonAttachment> passThroughAtt;

    // Tempo strip + the take's tools
    TempoBar tempoBar;
    juce::TextButton clearTakeButton { "Clear" }, saveTakeButton { "Save .mid..." };
    MidiDragTile takeTile;
    juce::ComboBox takeLimitBox;
    std::unique_ptr<ComboAttachment> takeLimitAtt;
    int shownTakeCount = -1, shownTakeSelected = -1, shownAutoSaves = 0;

    // The take (all modes)
    TakeView takeView;

    // Melody settings
    Knob mGate, mConf, mStability, mRelease, mOctave, mBendRange;
    juce::ToggleButton bendToggle { "Pitch bend" };
    std::unique_ptr<ButtonAttachment> bendAtt;

    // Chord settings
    Knob cGate, cMatch, cStability, cRelease, cOctave;
    juce::Label chordHint;

    // Beat page
    std::vector<std::unique_ptr<DrumPad>> pads;
    BeatSequencer sequencer;
    Knob bGate, bSens, bRetrigger, bLength;
    juce::TextButton clearAllButton { "Clear all training" };
    juce::Label beatHint;
    std::array<int, kNumDrumSlots> seenHits {};

    // Shared
    juce::ToggleButton dynVelToggle { "Dynamic velocity" }, dynVelToggleChord { "Dynamic velocity" }, dynVelToggleBeat { "Dynamic velocity" };
    Knob velocityKnob, velocityKnobChord, velocityKnobBeat;
    std::unique_ptr<ButtonAttachment> dynVelAtt, dynVelAttChord, dynVelAttBeat;

    // Footer: audio file -> MIDI
    juce::TextButton loadButton { "Load audio..." }, convertButton { "Convert" }, saveButton { "Save .mid..." };
    juce::Label fileLabel, statusLabel, headAudio;
    MidiDragTile dragTile;
    juce::File audioFile, convertedFile;
    std::unique_ptr<juce::FileChooser> chooser;
    std::shared_ptr<std::atomic<float>> convertProgress;
    bool converting = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Vox2MidiEditor)
};

} // namespace v2m
