#include "Take.h"
#include "dsp/Chords.h"
#include <algorithm>
#include <map>

namespace v2m
{

void Take::apply (const TakeEvent& e)
{
    if (e.type == TakeEvent::Chord)
    {
        marks.push_back ({ e.beat, e.chord, e.bassPc, nextId++ });
        ++version;
        return;
    }

    if (e.type == TakeEvent::Bend)
    {
        if (bendList.size() >= kMaxBends)
            bendList.erase (bendList.begin(), bendList.begin() + (std::ptrdiff_t) (kMaxBends / 10));
        bendList.push_back ({ e.beat, juce::jlimit (0, 16383, e.value), e.channel, nextId++ });
        ++version;
        return;
    }

    if (e.type == TakeEvent::NoteOn && e.velocity > 0)
    {
        if (list.size() >= kMaxNotes)
            list.erase (list.begin(), list.begin() + (std::ptrdiff_t) (kMaxNotes / 10));

        if (origin < 0.0)
            origin = e.beat;

        TakeNote n;
        n.start = e.beat;
        n.note = e.note;
        n.velocity = e.velocity;
        n.channel = e.channel;
        n.lane = e.lane;
        n.kind = (NoteKind) e.kind;
        n.id = nextId++;

        // Keep the list sorted by start (edits may have put notes later on).
        if (! list.empty() && list.back().start > n.start)
        {
            auto it = std::upper_bound (list.begin(), list.end(), n.start,
                                        [] (double b, const TakeNote& t) { return b < t.start; });
            list.insert (it, n);
        }
        else
            list.push_back (n);
        ++version;
        return;
    }

    // Note-off: close the most recent held note with this channel and pitch.
    for (auto it = list.rbegin(); it != list.rend(); ++it)
        if (it->isHeld() && it->channel == e.channel && it->note == e.note)
        {
            it->end = std::max (e.beat, it->start);
            ++version;
            return;
        }
}

void Take::clear()
{
    list.clear();
    marks.clear();
    bendList.clear();
    for (auto& s : undoStack) s.clear();
    for (auto& s : redoStack) s.clear();
    edited.clear();
    origin = -1.0;
    ++version;
}

void Take::clear (NoteKind kind)
{
    list.erase (std::remove_if (list.begin(), list.end(), [kind] (const TakeNote& t) { return t.kind == kind && ! t.isHeld(); }),
                list.end());
    if (kind == NoteKind::Chord)
        marks.clear();
    if (kind == NoteKind::Melody)
        bendList.clear();
    recomputeOrigin();
    ++version;
}

void Take::recomputeOrigin()
{
    origin = -1.0;
    for (auto& n : list)
        if (origin < 0.0 || n.start < origin)
            origin = n.start;
}

// ---------------------------------------------------------------------------
// Undo
// ---------------------------------------------------------------------------
Take::Snapshot Take::snapshot (NoteKind kind) const
{
    Snapshot s;
    s.idMark = nextId;
    for (auto& n : list)
        if (n.kind == kind)
            s.notes.push_back (n);
    if (kind == NoteKind::Chord) s.marks = marks;
    if (kind == NoteKind::Melody) s.bends = bendList;
    return s;
}

void Take::restore (NoteKind kind, const Snapshot& s)
{
    // The snapshot's notes, plus whatever of this kind was recorded after it.
    // A note that was still being held when the snapshot was taken keeps the
    // end it has now (its note-off has come since).
    std::map<uint32_t, double> endNow;
    std::vector<TakeNote> out;
    out.reserve (list.size());
    for (auto& n : list)
    {
        if (n.kind != kind || recordedSince (n.id, s))
            out.push_back (n);
        else
            endNow[n.id] = n.end;
    }
    for (auto n : s.notes)
    {
        n.selected = false;
        if (n.isHeld())
            if (auto it = endNow.find (n.id); it != endNow.end())
                n.end = it->second;
        out.push_back (n);
    }
    list = std::move (out);
    sortNotes();

    if (kind == NoteKind::Chord)
    {
        std::vector<ChordMark> m = s.marks;
        for (auto& c : marks) if (recordedSince (c.id, s)) m.push_back (c);
        std::stable_sort (m.begin(), m.end(), [] (const ChordMark& a, const ChordMark& b) { return a.beat < b.beat; });
        marks = std::move (m);
    }
    if (kind == NoteKind::Melody)
    {
        std::vector<BendPoint> b = s.bends;
        for (auto& p : bendList) if (recordedSince (p.id, s)) b.push_back (p);
        std::stable_sort (b.begin(), b.end(), [] (const BendPoint& x, const BendPoint& y) { return x.beat < y.beat; });
        bendList = std::move (b);
    }
    recomputeOrigin();
    ++version;
}

void Take::checkpoint (NoteKind kind)
{
    auto& u = undoStack[idx (kind)];
    u.push_back (snapshot (kind));
    if (u.size() > kMaxUndo)
        u.erase (u.begin());
    redoStack[idx (kind)].clear();
}

bool Take::undo (NoteKind kind)
{
    auto& u = undoStack[idx (kind)];
    if (u.empty()) return false;
    auto s = std::move (u.back());
    u.pop_back();
    redoStack[idx (kind)].push_back (snapshot (kind));
    restore (kind, s);
    return true;
}

bool Take::redo (NoteKind kind)
{
    auto& r = redoStack[idx (kind)];
    if (r.empty()) return false;
    auto s = std::move (r.back());
    r.pop_back();
    undoStack[idx (kind)].push_back (snapshot (kind));
    restore (kind, s);
    return true;
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------
void Take::sortNotes()
{
    std::stable_sort (list.begin(), list.end(), [] (const TakeNote& a, const TakeNote& b) { return a.start < b.start; });
    ++version;
}

int Take::duplicateSelected (NoteKind kind, double offset)
{
    std::vector<TakeNote> copies;
    for (auto& n : list)
        if (n.kind == kind && n.selected && ! n.isHeld())
        {
            auto c = n;
            c.start += offset;
            c.end += offset;
            c.id = newId();
            copies.push_back (c);
            n.selected = false;
        }
    for (auto& c : copies)
        list.push_back (c);
    sortNotes();
    return (int) copies.size();
}

int Take::transposeSelected (NoteKind kind, int semis)
{
    int moved = 0;
    for (auto& n : list)
        if (n.kind == kind && n.selected && n.note + semis >= 0 && n.note + semis <= 127)
        {
            n.note += semis;
            ++moved;
        }
    ++version;
    return moved;
}

void Take::crop (NoteKind kind, double from, double to, double newStart)
{
    const double shift = newStart - from;
    std::vector<TakeNote> out;
    out.reserve (list.size());
    for (auto n : list)
    {
        if (n.kind != kind) { out.push_back (n); continue; }
        if (n.start < from - 1.0e-9 || n.start >= to - 1.0e-9) continue;
        n.end = n.isHeld() ? to : std::min (n.end, to);
        n.start += shift;
        n.end += shift;
        n.selected = false;
        out.push_back (n);
    }
    list = std::move (out);
    sortNotes();

    if (kind == NoteKind::Chord)
    {
        std::vector<ChordMark> m;
        const ChordMark* before = nullptr;
        for (auto& c : marks)
        {
            if (c.beat < from - 1.0e-9) { before = &c; continue; }
            if (c.beat >= to - 1.0e-9) continue;
            auto moved = c;
            moved.beat += shift;
            m.push_back (moved);
        }
        if (before != nullptr && before->chord >= 0 && (m.empty() || m.front().beat > newStart + 1.0e-9))
            m.insert (m.begin(), { newStart, before->chord, before->bassPc, newId() });   // the chord that was sounding
        if (! m.empty() && m.back().chord >= 0)
            m.push_back ({ to + shift, -1, -1, newId() });                                  // ...and its end
        marks = std::move (m);
    }
    if (kind == NoteKind::Melody)
    {
        std::vector<BendPoint> b;
        for (auto p : bendList)
            if (p.beat >= from - 1.0e-9 && p.beat < to - 1.0e-9)
            {
                p.beat += shift;
                b.push_back (p);
            }
        bendList = std::move (b);
    }
    recomputeOrigin();
    ++version;
}

void Take::insert (const std::vector<TakeNote>& notesIn, const std::vector<ChordMark>& marksIn, const std::vector<BendPoint>& bendsIn)
{
    for (auto n : notesIn)
    {
        n.id = newId();
        list.push_back (n);
    }
    sortNotes();
    for (auto m : marksIn) { m.id = newId(); marks.push_back (m); }
    std::stable_sort (marks.begin(), marks.end(), [] (const ChordMark& a, const ChordMark& b) { return a.beat < b.beat; });
    for (auto p : bendsIn) { p.id = newId(); bendList.push_back (p); }
    std::stable_sort (bendList.begin(), bendList.end(), [] (const BendPoint& a, const BendPoint& b) { return a.beat < b.beat; });
    recomputeOrigin();
    ++version;
}

bool Take::range (NoteKind kind, bool selectedOnly, const Quantize& q, double liveBeat, double& from, double& to) const
{
    bool any = false;
    for (auto& n : list)
    {
        if (n.kind != kind || (selectedOnly && ! n.selected)) continue;
        double s, e;
        placed (n, q, liveBeat, s, e);
        if (! any) { from = s; to = e; any = true; }
        else { from = std::min (from, s); to = std::max (to, e); }
    }
    return any;
}

Take Take::splitBefore (double cut)
{
    Take before;
    std::vector<TakeNote> after;
    for (auto& n : list)
    {
        if (n.start < cut)
        {
            auto copy = n;
            if (copy.isHeld()) copy.end = std::max (cut, copy.start);
            copy.selected = false;
            before.list.push_back (copy);
        }
        else
            after.push_back (n);
    }

    std::vector<ChordMark> marksAfter;
    const ChordMark* lastBefore = nullptr;
    for (auto& m : marks)
    {
        if (m.beat < cut) { before.marks.push_back (m); lastBefore = &m; }
        else marksAfter.push_back (m);
    }
    if (lastBefore != nullptr && lastBefore->chord >= 0 && (marksAfter.empty() || marksAfter.front().beat > cut))
        marksAfter.insert (marksAfter.begin(), { cut, lastBefore->chord, lastBefore->bassPc, nextId++ });   // the chord carries on

    std::vector<BendPoint> bendsAfter;
    for (auto& p : bendList)
        (p.beat < cut ? before.bendList : bendsAfter).push_back (p);

    before.origin = origin;
    list = std::move (after);
    marks = std::move (marksAfter);
    bendList = std::move (bendsAfter);
    origin = list.empty() ? -1.0 : cut;
    for (auto& s : undoStack) s.clear();   // the old notes are gone: nothing to undo into
    edited.clear();
    for (auto& s : redoStack) s.clear();
    ++version;
    return before;
}

int Take::count (NoteKind kind, bool selectedOnly) const
{
    int n = 0;
    for (auto& t : list)
        n += (t.kind == kind && (! selectedOnly || t.selected)) ? 1 : 0;
    return n;
}

void Take::selectAll (NoteKind kind, bool select)
{
    for (auto& t : list)
        if (t.kind == kind)
            t.selected = select;
    ++version;
}

void Take::deleteSelected (NoteKind kind)
{
    list.erase (std::remove_if (list.begin(), list.end(),
                                [kind] (const TakeNote& t) { return t.kind == kind && t.selected && ! t.isHeld(); }),
                list.end());
    recomputeOrigin();
    ++version;
}

void Take::placed (const TakeNote& n, const Quantize& q, double liveBeat, double& start, double& end)
{
    const double rawEnd = n.isHeld() ? std::max (liveBeat, n.start) : n.end;
    start = q.snap (n.start);

    if (! q.on)
    {
        end = rawEnd;
        return;
    }

    if (n.kind == NoteKind::Beat)
    {
        end = start + (rawEnd - n.start);   // drum hits keep their length
        return;
    }

    end = q.snap (rawEnd);
    if (end <= start + 1.0e-9)
        end = start + q.grid;
}

juce::MidiMessageSequence Take::toSequence (NoteKind kind, bool selectedOnly, const Quantize& q, double liveBeat) const
{
    struct Placed { double start, end; int note, velocity, channel; };
    std::vector<Placed> notesOut;
    for (auto& n : list)
    {
        if (n.kind != kind || (selectedOnly && ! n.selected))
            continue;
        Placed p { 0, 0, n.note, n.velocity, n.channel };
        placed (n, q, liveBeat, p.start, p.end);
        notesOut.push_back (p);
    }

    juce::MidiMessageSequence seq;
    if (notesOut.empty())
        return seq;

    std::stable_sort (notesOut.begin(), notesOut.end(), [] (const Placed& a, const Placed& b) { return a.start < b.start; });

    // Same pitch overlapping itself (e.g. two notes snapped together): the
    // earlier one ends where the later one starts; exact duplicates go.
    std::map<int, size_t> last;
    std::vector<bool> keep (notesOut.size(), true);
    for (size_t i = 0; i < notesOut.size(); ++i)
    {
        const int key = notesOut[i].channel * 128 + notesOut[i].note;
        auto it = last.find (key);
        if (it != last.end())
        {
            auto& prev = notesOut[it->second];
            if (notesOut[i].start <= prev.start + 1.0e-9) { keep[i] = false; continue; }
            if (prev.end > notesOut[i].start) prev.end = notesOut[i].start;
        }
        last[key] = i;
    }

    const double barZero = std::floor (notesOut.front().start / 4.0) * 4.0;
    double lastBeat = 0.0;
    for (size_t i = 0; i < notesOut.size(); ++i)
    {
        if (! keep[i]) continue;
        const auto& p = notesOut[i];
        seq.addEvent (juce::MidiMessage::noteOn (p.channel, p.note, (juce::uint8) juce::jlimit (1, 127, p.velocity)), p.start - barZero);
        seq.addEvent (juce::MidiMessage::noteOff (p.channel, p.note), p.end - barZero);
        lastBeat = std::max (lastBeat, p.end);
    }

    const double first = notesOut.front().start;
    if (kind == NoteKind::Chord)
    {
        for (auto& m : marks)
            if (m.chord >= 0 && q.snap (m.beat) >= first - 1.0e-6 && q.snap (m.beat) <= lastBeat)
                seq.addEvent (juce::MidiMessage::textMetaEvent (6, chords::name (m.chord, m.bassPc)), q.snap (m.beat) - barZero);
    }

    if (kind == NoteKind::Melody && ! bendList.empty())
    {
        // The bends inside the notes' time span; the wheel is centred again at the end.
        bool sent = false;
        int lastChannel = notesOut.front().channel;
        for (auto& b : bendList)
            if (b.beat >= first - 1.0e-6 && b.beat <= lastBeat)
            {
                seq.addEvent (juce::MidiMessage::pitchWheel (b.channel, b.value), b.beat - barZero);
                sent = true;
                lastChannel = b.channel;
            }
        if (sent)
            seq.addEvent (juce::MidiMessage::pitchWheel (lastChannel, 8192), lastBeat - barZero);
    }

    seq.sort();
    seq.updateMatchedPairs();
    return seq;
}

} // namespace v2m
