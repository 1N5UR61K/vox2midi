#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <array>

namespace v2m
{

// Scrolling pitch trace with the triggered notes drawn as a piano roll.
class PitchView : public juce::Component
{
public:
    PitchView();

    // Call at a steady UI rate (e.g. 30 Hz).
    void push (float pitch, int note, float levelDb, float gateDb);
    void setScale (int key, int scale) { scaleKey = key; scaleIndex = scale; }
    void setAccent (juce::Colour c) { accent = c; }

    void paint (juce::Graphics&) override;

private:
    static constexpr int kLen = 180;
    std::array<float, kLen> pitches {};
    std::array<int, kLen> notes {};
    int head = 0;
    float centre = 60.0f;
    float level = -100.0f, gate = -45.0f;
    int scaleKey = 0, scaleIndex = 0;
    juce::Colour accent;
};

} // namespace v2m
