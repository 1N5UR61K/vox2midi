#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>

namespace v2m
{

class Vox2MidiProcessor;

// One beat pad: flashes on hits, picks its MIDI note, can be trained, can
// take every sound (Any), and its input can be switched off. Click its name
// to rename it.
class DrumPad : public juce::Component
{
public:
    DrumPad (int slotIndex, Vox2MidiProcessor&);

    void flash (float velocity01);
    void tick();                         // call from the UI timer
    void setExampleCount (int n);
    void setTraining (bool);
    void setAnyPad (int anySlot);        // which pad (if any) takes every hit
    int getSlot() const { return slot; }

    std::function<void (int slot, bool start)> onTrain;
    std::function<void (int slot)> onClear;
    std::function<void (int slot, bool on)> onAny;
    std::function<void (const juce::String&)> onStatus;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    void updateInputButton();

    int slot;
    Vox2MidiProcessor& proc;
    float glow = 0.0f;
    int examples = 0;
    bool training = false, inputOn = true;
    int anyPad = -1;

    juce::RangedAudioParameter* noteParam = nullptr;
    int shownNote = -1;
    juce::Label nameLabel;
    juce::Slider noteSlider;
    juce::TextButton trainButton { "Train" }, clearButton { "Clear" }, anyButton { "Any" }, inputButton { "In" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> noteAttachment;
};

} // namespace v2m
