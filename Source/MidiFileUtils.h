#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

namespace v2m::midifile
{

// Folder where exported/dragged .mid files are written.
juce::File outputFolder();

// Writes a single-track MIDI file. `sequence` timestamps are in seconds.
// Returns the written file, or an invalid File on failure.
juce::File write (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName);

// Same, with sequence timestamps in quarter-note beats.
juce::File writeBeats (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName);

int countNotes (const juce::MidiMessageSequence& sequence);

} // namespace v2m::midifile
