#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <vector>
#include <array>
#include <cmath>
#include <cstdint>
#include <unordered_set>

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
    uint32_t id = 0;                  // unique in the take; newer notes have higher ids

    bool isHeld() const { return end < 0.0; }
};

// Where a detected chord starts (chord -1 = no chord from here on).
struct ChordMark { double beat; int chord; int bassPc; uint32_t id = 0; };

// A pitch-bend value (0..16383, 8192 = centre) from this beat on (melody).
struct BendPoint { double beat; int value; int channel; uint32_t id = 0; };

// What the audio thread sends to the take (through a FIFO).
struct TakeEvent
{
    enum Type : int { NoteOn = 0, NoteOff = 1, Chord = 2, Bend = 3 };
    double beat = 0.0;
    int type = NoteOn, kind = 0, channel = 1, note = 0, velocity = 0, lane = -1, chord = -1, bassPc = -1, value = 8192;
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
// it can be switched on and off at any time (moving or resizing notes with
// Quantize on puts them on the grid for real).
//
// Each mode (kind) has its own undo history. An undo brings back that mode's
// notes as they were, but keeps what has been recorded since, so undoing an
// edit while still playing never throws away new notes.
class Take
{
public:
    void apply (const TakeEvent&);
    void clear();             // everything (no undo)
    void clear (NoteKind);    // one kind only

    std::vector<TakeNote>& notes()                   { return list; }
    const std::vector<TakeNote>& notes() const       { return list; }
    const std::vector<ChordMark>& chordMarks() const { return marks; }
    std::vector<BendPoint>& bends()                  { return bendList; }
    const std::vector<BendPoint>& bends() const      { return bendList; }

    int count (NoteKind, bool selectedOnly) const;
    void selectAll (NoteKind, bool select);
    void deleteSelected (NoteKind);

    // ---- Editing (call checkpoint() first to make it undoable) ---------------
    void checkpoint (NoteKind);
    bool canUndo (NoteKind k) const { return ! undoStack[idx (k)].empty(); }
    bool canRedo (NoteKind k) const { return ! redoStack[idx (k)].empty(); }
    bool undo (NoteKind);
    bool redo (NoteKind);

    // An id for something an edit makes (a copy, a drawn bend, imported notes).
    // Undo takes those away; it keeps only what was recorded since.
    uint32_t newId() { const auto i = nextId++; edited.insert (i); return i; }
    void sortNotes();                                   // by start (after moving notes)
    int duplicateSelected (NoteKind, double offset);    // copies are selected instead; returns how many
    int transposeSelected (NoteKind, int semitones);    // returns how many moved (stays within 0..127)
    // Keeps only the `kind` notes that start in [from, to), cut at `to`, and
    // moves them so `from` lands on `newStart`. Bends and chord names go along.
    void crop (NoteKind, double from, double to, double newStart);
    void insert (const std::vector<TakeNote>&, const std::vector<ChordMark>& = {}, const std::vector<BendPoint>& = {});

    // The beat range [first start, last end] of the kind's notes (selected
    // only, or all); false when there are none.
    bool range (NoteKind, bool selectedOnly, const Quantize&, double liveBeat, double& from, double& to) const;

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
    // names are added as marker events, pitch bends as pitch-wheel events.
    juce::MidiMessageSequence toSequence (NoteKind, bool selectedOnly, const Quantize&, double liveBeat) const;

    static constexpr size_t kMaxNotes = 200000, kMaxBends = 400000, kMaxUndo = 64;

private:
    struct Snapshot
    {
        std::vector<TakeNote> notes;
        std::vector<ChordMark> marks;
        std::vector<BendPoint> bends;
        uint32_t idMark = 0;   // anything with an id >= this came later
    };
    static size_t idx (NoteKind k) { return (size_t) juce::jlimit (0, 2, (int) k); }
    Snapshot snapshot (NoteKind) const;
    void restore (NoteKind, const Snapshot&);
    void recomputeOrigin();
    bool recordedSince (uint32_t id, const Snapshot& s) const { return id >= s.idMark && edited.count (id) == 0; }

    std::vector<TakeNote> list;
    std::vector<ChordMark> marks;
    std::vector<BendPoint> bendList;
    std::array<std::vector<Snapshot>, 3> undoStack, redoStack;
    double origin = -1.0;
    uint32_t nextId = 1;
    std::unordered_set<uint32_t> edited;   // ids made by edits, not recorded
    int version = 0;
};

} // namespace v2m
