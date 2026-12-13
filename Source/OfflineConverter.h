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
    juce::File audioFile;
    NoteKind kind = NoteKind::Melody;   // which engine to run
    MelodySettings melody;
    ChordSettings chord;
    BeatSettings beat;
    DrumModelData drumModel;
    double bpm = 120.0;
};

struct ConversionResult
{
    bool ok = false;
    juce::String message;
    juce::File midiFile;
    int numNotes = 0;
    double seconds = 0.0;
};

// Runs the same engines as the live plugin over a whole file. Blocking: call
// it from a background thread. `progress` (0..1) is optional.
ConversionResult convertAudioFile (const ConversionRequest&, std::atomic<float>* progress = nullptr);

// Audio file extensions the converter can open.
juce::String supportedAudioWildcard();

} // namespace v2m
