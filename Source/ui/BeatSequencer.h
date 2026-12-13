#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include "dsp/LoopSequencer.h"

namespace v2m
{

class Vox2MidiProcessor;

// The beat loop: 2 or 4 bars of 16th-note steps, one lane per pad. The hits
// you play are recorded into it and play back on every pass (see
// LoopSequencer for Overdub and Refresh). Two bars are shown at a time; with
// 4 bars, the "1-2" / "3-4" buttons pick the page and the other page's notes
// show as faint ghosts. Notes from this pass are bright, older ones dimmer.
class BeatSequencer : public juce::Component
{
public:
    explicit BeatSequencer (Vox2MidiProcessor&);
    ~BeatSequencer() override;

    void setAccent (juce::Colour);
    void refresh();   // from the editor's timer

    std::function<void (const juce::String&)> onStatus;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    juce::Rectangle<float> gridArea() const;
    void setBars (int bars);
    void updateButtons();

    Vox2MidiProcessor& proc;
    SeqPattern pattern;
    double clock = 0.0;
    bool running = true;
    int page = 0;
    juce::Colour accent { 0xffff8a3d };

    juce::TextButton bars2 { "2 bars" }, bars4 { "4 bars" }, page1 { "1-2" }, page2 { "3-4" };
    juce::TextButton overdubButton { "Overdub" }, refreshButton { "Refresh" }, playButton { "Play loop" }, eraseButton { "Erase" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> overdubAtt, refreshAtt, playAtt;
};

} // namespace v2m
