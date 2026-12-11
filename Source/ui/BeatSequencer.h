#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <deque>

namespace v2m
{

// Looping 2-bar drum grid that shows the beat notes as they are played.
// One lane per pad, 16th-note grid, a playhead, and hits placed where they
// actually landed (louder = brighter). The previous pass stays as a ghost.
class BeatSequencer : public juce::Component
{
public:
    static constexpr int kBars = 2, kBeatsPerBar = 4, kStepsPerBeat = 4;
    static constexpr double kLoopBeats = kBars * kBeatsPerBar;

    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void addHit (int slot, float velocity01, double beat);
    void setClock (double beatPosition, double bpm);   // call from the UI timer
    void clear() { hits.clear(); repaint(); }

    void paint (juce::Graphics&) override;

private:
    struct Hit { int slot; float velocity; double beat; };
    std::deque<Hit> hits;
    double clock = 0.0, tempo = 120.0;
    juce::Colour accent { 0xffff8a3d };
};

} // namespace v2m
