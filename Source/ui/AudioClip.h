#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include "dsp/AudioAnalysis.h"

namespace v2m
{

class Vox2MidiProcessor;

// Min/max per pixel column of a buffer, for drawing a waveform quickly.
struct WavePeaks
{
    std::vector<float> lo, hi;
    float peak = 0.0f;
    void build (const juce::AudioBuffer<float>&, juce::int64 from, juce::int64 to, int columns);
    void draw (juce::Graphics&, juce::Rectangle<float>, float gain, juce::Colour) const;
};

// The loaded audio file in the footer: its waveform, which part is used
// (drag the handles at the ends), the gain, the tempo and key it seems to
// be in (click the tempo to use it), click to listen. The small button in
// the corner replaces or clears it.
class AudioClipView : public juce::Component,
                      public juce::SettableTooltipClient
{
public:
    explicit AudioClipView (Vox2MidiProcessor&);
    ~AudioClipView() override;

    void setAudio (const juce::File&, std::shared_ptr<juce::AudioBuffer<float>>, double rate);
    void clear();
    bool hasAudio() const { return audio != nullptr; }
    void setAccent (juce::Colour c) { accent = c; repaint(); }
    void tick();   // from the editor's timer: the playhead, the analysis result

    std::shared_ptr<const juce::AudioBuffer<float>> getAudio() const { return audio; }
    double getRate() const { return rate; }
    juce::int64 getFrom() const { return trimFrom; }
    juce::int64 getTo() const { return trimTo; }
    float getGain() const { return juce::Decibels::decibelsToGain (gainDb); }
    const juce::File& getFile() const { return file; }
    double getDetectedBpm() const { return bpm; }

    std::function<void()> onReplace, onClear;
    std::function<void (const juce::String&)> onStatus;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    juce::Rectangle<float> waveArea() const;
    juce::Rectangle<float> tempoArea() const;
    juce::Rectangle<float> gainArea() const;
    float sampleToX (juce::int64) const;
    juce::int64 xToSample (float) const;
    void analyse();
    void play (juce::int64 from);

    Vox2MidiProcessor& proc;
    juce::File file;
    std::shared_ptr<juce::AudioBuffer<float>> audio;
    double rate = 44100.0;
    juce::int64 trimFrom = 0, trimTo = 0;
    float gainDb = 0.0f;
    WavePeaks peaks;
    juce::Colour accent;

    // Analysis (on a worker thread)
    struct Analysis { double bpm = 0.0, confidence = 0.0; analysis::KeyGuess key; std::atomic<bool> done { false }; };
    std::shared_ptr<Analysis> pending;
    double bpm = 0.0;
    juce::String keyText;
    bool analysing = false;

    enum class Drag { None, TrimStart, TrimEnd, Gain };
    Drag drag = Drag::None;
    float dragGainStart = 0.0f;
    juce::TextButton menuButton { "..." };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AudioClipView)
};

// In the file browser: the selected file's waveform, played as soon as it's picked.
class AudioFilePreview : public juce::FilePreviewComponent
{
public:
    explicit AudioFilePreview (Vox2MidiProcessor&);
    ~AudioFilePreview() override;
    void selectedFileChanged (const juce::File&) override;
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    Vox2MidiProcessor& proc;
    juce::File file;
    std::shared_ptr<juce::AudioBuffer<float>> audio;
    double rate = 44100.0, seconds = 0.0;
    WavePeaks peaks;
};

} // namespace v2m
