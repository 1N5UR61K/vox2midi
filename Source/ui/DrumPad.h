#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>

namespace v2m
{

// One of the four beat slots: flashes on hits, picks its MIDI note, and can be
// put into training mode.
class DrumPad : public juce::Component
{
public:
    DrumPad (int slotIndex, juce::AudioProcessorValueTreeState& apvts);

    void flash (float velocity01);
    void tick();                         // call from the UI timer
    void setExampleCount (int n);
    void setTraining (bool);
    void setAnyPad (int anySlot);        // which pad (if any) takes every hit

    std::function<void (int slot, bool start)> onTrain;
    std::function<void (int slot)> onClear;
    std::function<void (int slot, bool on)> onAny;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    int slot;
    float glow = 0.0f;
    int examples = 0;
    bool training = false;
    int anyPad = -1;

    juce::RangedAudioParameter* noteParam = nullptr;
    int shownNote = -1;
    juce::Slider noteSlider;
    juce::TextButton trainButton { "Train" }, clearButton { "Clear" }, anyButton { "Any" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment> noteAttachment;
};

} // namespace v2m
