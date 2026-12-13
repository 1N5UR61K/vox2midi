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
        marks.push_back ({ e.beat, e.chord, e.bassPc });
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
    origin = -1.0;
    ++version;
}

void Take::clear (NoteKind kind)
{
    list.erase (std::remove_if (list.begin(), list.end(), [kind] (const TakeNote& t) { return t.kind == kind && ! t.isHeld(); }),
                list.end());
    if (kind == NoteKind::Chord)
        marks.clear();
    if (list.empty())
        origin = -1.0;
    ++version;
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
        marksAfter.insert (marksAfter.begin(), { cut, lastBefore->chord, lastBefore->bassPc });   // the chord carries on

    before.origin = origin;
    list = std::move (after);
    marks = std::move (marksAfter);
    origin = list.empty() ? -1.0 : cut;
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

    if (kind == NoteKind::Chord)
    {
        const double first = notesOut.front().start;
        for (auto& m : marks)
            if (m.chord >= 0 && q.snap (m.beat) >= first - 1.0e-6 && q.snap (m.beat) <= lastBeat)
                seq.addEvent (juce::MidiMessage::textMetaEvent (6, chords::name (m.chord, m.bassPc)), q.snap (m.beat) - barZero);
    }

    seq.sort();
    seq.updateMatchedPairs();
    return seq;
}

} // namespace v2m
