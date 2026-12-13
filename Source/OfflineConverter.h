#pragma once

#include <juce_audio_formats/juce_audio_formats.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
#include "dsp/ChordEngine.h"
#include "Take.h"

namespace v2m
{

struct ConversionRequest
{
    juce::File audioFile;               // read from here when `audio` is empty
    std::shared_ptr<const juce::AudioBuffer<float>> audio;
    double audioRate = 44100.0;
    juce::int64 from = 0, to = -1;      // trim, in samples of `audio` (to < 0 = the end)
    float gain = 1.0f;

    NoteKind kind = NoteKind::Melody;   // which engine to run
    MelodySettings melody;
    ChordSettings chord;
    BeatSettings beat;
    DrumModelData drumModel;
    ChordTimbreData chordTimbre;
    double bpm = 120.0;
};

struct ConversionResult
{
    bool ok = false;
    juce::String message;
    juce::File midiFile;
    int numNotes = 0;
    double seconds = 0.0;

    // The same notes for the take, in beats from 0 (at the request's tempo).
    std::vector<TakeNote> notes;
    std::vector<ChordMark> marks;
    std::vector<BendPoint> bends;
};

// Runs the same engines as the live plugin over a whole file. Blocking: call
// it from a background thread. `progress` (0..1) is optional.
ConversionResult convertAudioFile (const ConversionRequest&, std::atomic<float>* progress = nullptr);

// Audio file extensions the converter can open.
juce::String supportedAudioWildcard();

// Reads a whole file (at most `maxSeconds`) into memory; nullptr if it can't.
std::shared_ptr<juce::AudioBuffer<float>> readAudioFile (const juce::File&, double& rate, double maxSeconds = 900.0);

} // namespace v2m
