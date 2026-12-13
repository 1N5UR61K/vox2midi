#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <cmath>

namespace v2m
{

// Same numbers as the Mode parameter.
enum class NoteKind : int { Melody = 0, Beat = 1, Chord = 2 };

// One note of the take. Times are quarter-note beats on the take clock (the
// DAW's bar grid while it plays, otherwise a free-running clock at the tempo).
struct TakeNote
{
    double start = 0.0, end = -1.0;   // end < 0 while the note is still held
    int note = 60, velocity = 100, channel = 1;
    int lane = -1;                    // drum pad, for beat notes
    NoteKind kind = NoteKind::Melody;
    bool selected = false;

    bool isHeld() const { return end < 0.0; }
};

// Where a detected chord starts (chord -1 = no chord from here on).
struct ChordMark { double beat; int chord; int bassPc; };

// What the audio thread sends to the take (through a FIFO).
struct TakeEvent
{
    enum Type : int { NoteOn = 0, NoteOff = 1, Chord = 2 };
    double beat = 0.0;
    int type = NoteOn, kind = 0, channel = 1, note = 0, velocity = 0, lane = -1, chord = -1, bassPc = -1;
};

struct Quantize
{
    bool on = false;
    double grid = 0.25;   // in beats

    double snap (double beat) const
    {
        return on && grid > 0.0 ? std::round (beat / grid) * grid : beat;
    }
};

// Every note played since the take was cleared. Lives in the processor, so
// it survives closing the plugin window. Used on the message thread only.
// Quantize is applied when the notes are shown or exported, never stored, so
// it can be switched on and off at any time.
class Take
{
public:
    void apply (const TakeEvent&);
    void clear();             // everything
    void clear (NoteKind);    // one kind only

    std::vector<TakeNote>& notes()                   { return list; }
    const std::vector<TakeNote>& notes() const       { return list; }
    const std::vector<ChordMark>& chordMarks() const { return marks; }

    int count (NoteKind, bool selectedOnly) const;
    void selectAll (NoteKind, bool select);
    void deleteSelected (NoteKind);

    // Where the take started: its first note since it was cleared (< 0 = empty).
    double getOrigin() const { return origin; }

    // Splits the take at cut: returns everything that started before it
    // (notes still held end at cut) and keeps the rest, which becomes a new
    // take starting at cut.
    Take splitBefore (double cut);

    // Bumped on every change, so views know when to redraw.
    int getVersion() const { return version; }
    void touch() { ++version; }

    // Where a note sits once quantized (a held note ends at `liveBeat`).
    static void placed (const TakeNote&, const Quantize&, double liveBeat, double& start, double& end);

    // The notes of one kind (all of them, or only the selected ones), with
    // timestamps in beats from the bar line before the first note. Chord
    // names are added as marker events.
    juce::MidiMessageSequence toSequence (NoteKind, bool selectedOnly, const Quantize&, double liveBeat) const;

    static constexpr size_t kMaxNotes = 200000;

private:
    std::vector<TakeNote> list;
    std::vector<ChordMark> marks;
    double origin = -1.0;
    int version = 0;
};

} // namespace v2m
