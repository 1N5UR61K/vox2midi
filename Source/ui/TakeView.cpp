#include "TakeView.h"
#include "Theme.h"
#include "PluginProcessor.h"
#include "MidiFileUtils.h"
#include "dsp/Chords.h"
#include <unordered_map>

namespace v2m
{

namespace
{
constexpr float kLeadIn = 0.92f;          // live edge sits at 92% of the width
constexpr size_t kMaxTrace = 60000;       // ~33 minutes of pitch trace at 30 Hz
constexpr double kLongestNote = 64.0;     // beats; for finding the notes in view quickly
constexpr float kEdgePx = 5.0f;           // grab a note's end this close to resize it

const char* kindName (NoteKind k)
{
    return k == NoteKind::Beat ? "Beat" : k == NoteKind::Chord ? "Chords" : "Melody";
}

juce::String plural (int n, const char* what) { return juce::String (n) + " " + what + (n == 1 ? "" : "s"); }
}

TakeView::TakeView (Vox2MidiProcessor& p) : proc (p), take (p.getTake())
{
    accent = theme::melody;
    setWantsKeyboardFocus (true);
    laneRow.fill (-1);

    scrollBar.setAutoHide (false);
    scrollBar.addListener (this);
    scrollBar.setColour (juce::ScrollBar::thumbColourId, theme::line.brighter (0.25f));
    scrollBar.setWantsKeyboardFocus (false);
    addAndMakeVisible (scrollBar);

    liveButton.setTooltip ("Jump back to what you're playing now");
    liveButton.setWantsKeyboardFocus (false);
    liveButton.onClick = [this] { setFollow (true); };
    addChildComponent (liveButton);
}

TakeView::~TakeView()
{
    scrollBar.removeListener (this);
}

void TakeView::setKind (NoteKind k)
{
    if (k == kind) return;
    kind = k;
    span = k == NoteKind::Beat ? 16.0 : 12.0;
    barLock = 0;
    drag = Drag::None;
    updateLanes();
    setFollow (true);
    resized();
    repaint();
}

void TakeView::setAccent (juce::Colour c)
{
    accent = c;
    liveButton.setColour (juce::TextButton::buttonColourId, c.withAlpha (0.25f));
    repaint();
}

// ---------------------------------------------------------------------------
// Geometry
// ---------------------------------------------------------------------------
juce::Rectangle<float> TakeView::rollArea() const
{
    auto r = getLocalBounds().toFloat().reduced (8.0f, 6.0f);
    r.removeFromBottom (14.0f);   // scroll bar
    if (hasLane())
        r.removeFromBottom (juce::jlimit (44.0f, 84.0f, r.getHeight() * 0.2f) + 6.0f);
    r.removeFromTop (rulerHeight());   // bar ruler (+ chord names)
    r.removeFromLeft (isPitch() ? 40.0f : 56.0f);
    if (isPitch()) r.removeFromRight (18.0f);   // level meter
    else           r.removeFromRight (8.0f);    // the lane scroll bar
    return r;
}

juce::Rectangle<float> TakeView::laneArea() const
{
    if (! hasLane()) return {};
    auto r = getLocalBounds().toFloat().reduced (8.0f, 6.0f);
    r.removeFromBottom (14.0f);
    const auto roll = rollArea();
    const float h = juce::jlimit (44.0f, 84.0f, (r.getHeight()) * 0.2f);
    return { roll.getX(), r.getBottom() - h, roll.getWidth(), h };
}

juce::Rectangle<float> TakeView::rulerArea() const
{
    auto roll = rollArea();
    return { roll.getX(), roll.getY() - rulerHeight(), roll.getWidth(), rulerHeight() - 2.0f };
}

double TakeView::liveStart() const
{
    if (barLock > 0)
        return std::floor (clock / 4.0) * 4.0 + 4.0 - span;   // whole bars, the live bar last
    return clock - span * kLeadIn;
}

double TakeView::viewStart() const
{
    return follow ? liveStart() : start;
}

double TakeView::xToBeat (float x) const
{
    const auto roll = rollArea();
    return viewStart() + (double) ((x - roll.getX()) / std::max (1.0f, roll.getWidth())) * span;
}

float TakeView::beatToX (double beat) const
{
    const auto roll = rollArea();
    return roll.getX() + (float) ((beat - viewStart()) / span) * roll.getWidth();
}

float TakeView::rowHeight() const
{
    const auto roll = rollArea();
    const float range = juce::jlimit (12.0f, 48.0f, std::floor (roll.getHeight() / 13.0f));
    return roll.getHeight() / range;
}

int TakeView::visibleRows() const
{
    return (int) std::lround (rollArea().getHeight() / rowHeight());
}

float TakeView::pitchToY (float pitch) const
{
    const auto roll = rollArea();
    const float range = roll.getHeight() / rowHeight();
    const float lo = std::floor (centre - range * 0.5f);
    return roll.getBottom() - (pitch - lo + 0.5f) * rowHeight();
}

float TakeView::laneRowHeight() const
{
    return rollArea().getHeight() / (float) kPadsPerSet;   // four lanes on screen
}

juce::Rectangle<float> TakeView::noteRect (const TakeNote& n, const Quantize& q) const
{
    double s, e;
    Take::placed (n, q, clock, s, e);
    const float x1 = beatToX (s), x2 = beatToX (e);

    if (isPitch())
    {
        const float rowH = rowHeight();
        return { x1, pitchToY ((float) n.note) - rowH * 0.5f, std::max (3.0f, x2 - x1), rowH - 1.0f };
    }

    const int lane = juce::jlimit (0, kNumDrumSlots - 1, n.lane);
    const int row = laneRow[(size_t) lane];
    if (row < 0) return {};
    const auto roll = rollArea();
    const float laneH = laneRowHeight();
    const juce::Rectangle<float> r { x1, roll.getY() + ((float) row - laneScroll) * laneH + 2.0f, std::max (5.0f, x2 - x1), std::max (2.0f, laneH - 4.0f) };
    return r.getIntersection (roll.withX (r.getX()).withWidth (r.getWidth()));   // lanes scrolled out of view: empty
}

void TakeView::visibleBars (double& from, double& to) const
{
    const double s = viewStart(), e = s + span;
    from = std::ceil (s / 4.0 - 1.0e-6) * 4.0;
    to = std::floor (e / 4.0 + 1.0e-6) * 4.0;
    if (to - from < 4.0 - 1.0e-6)
    {
        // Less than one whole bar in view: the bar under the middle.
        from = std::floor ((s + span * 0.5) / 4.0) * 4.0;
        to = from + 4.0;
    }
}

// ---------------------------------------------------------------------------
// Live update
// ---------------------------------------------------------------------------
void TakeView::update (float pitch, float levelDb, float gateDb, const juce::String& badge)
{
    clock = proc.getBeatClock();
    const bool wasRunning = running;
    running = proc.isRunning();
    if (running && ! wasRunning && drag == Drag::None)
        setFollow (true);   // playing again: show what's being played

    level = levelDb;
    gate = gateDb;
    badgeText = badge;

    // Sound coming in but under the gate for a while: say so on the badge.
    if (badge.isEmpty() && level > gate - 30.0f && level <= gate) ++quietFrames;
    else quietFrames = 0;

    if (kind == NoteKind::Melody && running)
    {
        trace.push_back ({ clock, pitch });
        if (trace.size() > kMaxTrace)
            trace.pop_front();
    }

    if (take.getVersion() != lastVersion)
    {
        lastVersion = take.getVersion();
        if (onSelectionChanged) onSelectionChanged();
    }

    updateLanes();
    updatePitchRange();
    updateScrollBar();
    repaint();
}

void TakeView::updateLanes()
{
    if (isPitch()) return;
    if ((int) lanes.size() != kNumDrumSlots)
    {
        lanes.clear();
        laneRow.fill (-1);
        for (int lane = 0; lane < kNumDrumSlots; ++lane)
        {
            laneRow[(size_t) lane] = lane;
            lanes.push_back (lane);
        }
    }
    const int set = proc.getPadSet();
    if (set != shownSet)
    {
        shownSet = set;   // a new pad set: show its lanes
        laneScroll = juce::jlimit (0.0f, (float) (kNumDrumSlots - kPadsPerSet), (float) (set * kPadsPerSet));
    }
}

void TakeView::scrollLanes (float by)
{
    laneScroll = juce::jlimit (0.0f, (float) (kNumDrumSlots - kPadsPerSet), laneScroll + by);
    repaint();
}

// The piano roll only moves up or down on its own to keep the note being
// sung in view, while following live, and never after you've scrolled it.
void TakeView::updatePitchRange()
{
    if (! isPitch() || manualPitch || ! follow || ! running)
        return;

    float target = -1.0f;
    for (auto it = take.notes().rbegin(); it != take.notes().rend(); ++it)
    {
        if (it->kind != kind) continue;
        if (it->isHeld()) { target = (float) it->note; }
        break;
    }
    if (target < 0.0f && ! trace.empty() && trace.back().pitch >= 0.0f)
        target = trace.back().pitch;
    if (target < 0.0f)
        return;

    const float half = (float) visibleRows() * 0.5f;
    const float margin = std::min (3.0f, half - 1.0f);
    if (target > centre + half - margin)      centre = target - half + margin;
    else if (target < centre - half + margin) centre = target + half - margin;
    centre = juce::jlimit (12.0f, 115.0f, centre);
}

// ---------------------------------------------------------------------------
// Scrolling
// ---------------------------------------------------------------------------
void TakeView::setFollow (bool f)
{
    if (! f && follow)
        start = liveStart();
    follow = f;
    if (f) manualPitch = false;
    liveButton.setVisible (! f);
    repaint();
}

void TakeView::scrollTo (double newStart)
{
    if (barLock > 0)
        newStart = std::round (newStart / 4.0) * 4.0;

    double first = clock - span;
    for (auto& n : take.notes())
        if (n.kind == kind) { first = std::min (first, n.start); break; }
    const double minStart = (barLock > 0 ? std::floor (first / 4.0) * 4.0 : first - span * 0.1);

    if (newStart >= liveStart() - 1.0e-6)
        setFollow (true);
    else
    {
        follow = false;
        liveButton.setVisible (true);
        start = std::max (newStart, std::min (minStart, liveStart()));
    }
    updateScrollBar();
    repaint();
}

void TakeView::scrollPitch (float rows)
{
    centre = juce::jlimit (12.0f, 115.0f, centre + rows);
    manualPitch = true;
    repaint();
}

void TakeView::updateScrollBar()
{
    double first = clock - span;
    for (auto& n : take.notes())
        if (n.kind == kind) { first = std::min (first, n.start); break; }

    const double lo = std::min (first - span * 0.1, viewStart()), hi = std::max (clock + span * (1.0 - kLeadIn), viewStart() + span);
    updatingScrollBar = true;
    scrollBar.setRangeLimits (lo, std::max (hi, lo + span));
    scrollBar.setCurrentRange (viewStart(), span, juce::dontSendNotification);
    scrollBar.setSingleStepSize (span * 0.05);
    updatingScrollBar = false;
}

void TakeView::scrollBarMoved (juce::ScrollBar*, double newRangeStart)
{
    if (! updatingScrollBar)
        scrollTo (newRangeStart);
}

void TakeView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCtrlDown() || e.mods.isCommandDown())
    {
        // Zoom around the mouse (while following a running take: around the live edge).
        barLock = 0;
        const double newSpan = juce::jlimit (1.0, 4096.0, span * std::exp (-(double) w.deltaY * 2.5));
        if (follow && running)
            span = newSpan;
        else
        {
            const double anchorBeat = xToBeat (e.position.x);
            const double frac = (anchorBeat - viewStart()) / span;
            setFollow (false);
            span = newSpan;
            start = anchorBeat - frac * span;
        }
        updateScrollBar();
        repaint();
        return;
    }

    const bool horizontal = std::abs (w.deltaX) > std::abs (w.deltaY);
    if (! e.mods.isShiftDown() && ! horizontal)
    {
        if (isPitch()) scrollPitch (w.deltaY * 24.0f);   // the wheel: up/down through the notes
        else           scrollLanes (-w.deltaY * 6.0f);   // or the drum lanes (about one per notch)
        return;
    }

    // Shift + wheel: back and forth in time.
    const double d = horizontal ? -w.deltaX : w.deltaY;
    scrollTo (viewStart() - d * span * (barLock > 0 ? 1.0 : 0.6));
}

void TakeView::showBars (int bars)
{
    barLock = bars;
    span = 4.0 * bars;
    if (! follow)
        start = std::round (start / 4.0) * 4.0;
    updateScrollBar();
    repaint();
}

void TakeView::showRange (double from, double to)
{
    if (to <= from) to = from + 1.0;
    const bool onBars = std::abs (from / 4.0 - std::round (from / 4.0)) < 1.0e-6 && std::abs (to / 4.0 - std::round (to / 4.0)) < 1.0e-6;
    barLock = onBars ? (int) std::lround ((to - from) / 4.0) : 0;
    span = to - from;
    follow = false;
    start = from;
    liveButton.setVisible (true);
    updateScrollBar();
    repaint();
}

bool TakeView::snapToSelection()
{
    double from = 0, to = 0;
    if (! take.range (kind, true, proc.getQuantize(), clock, from, to))
        return false;
    showRange (from, std::max (to, from + 0.25));
    barLock = 0;

    if (isPitch())
    {
        int lo = 128, hi = -1;
        for (auto& n : take.notes())
            if (n.kind == kind && n.selected) { lo = std::min (lo, n.note); hi = std::max (hi, n.note); }
        if (hi >= 0)
        {
            centre = (float) (lo + hi) * 0.5f + 0.5f;
            manualPitch = true;
        }
    }
    repaint();
    return true;
}

void TakeView::snapToVisible()
{
    double from, to;
    visibleBars (from, to);
    if (follow && running)
    {
        barLock = (int) std::lround ((to - from) / 4.0);
        span = to - from;
        updateScrollBar();
        repaint();
        return;
    }
    showRange (from, to);
}

juce::String TakeView::cropToVisible()
{
    if (numNotes() == 0)
        return "Nothing to crop yet";
    double from, to;
    visibleBars (from, to);
    const int bars = (int) std::lround ((to - from) / 4.0);
    const auto firstBar = (long long) std::floor (from / 4.0) + 1;

    int kept = 0;
    for (auto& n : take.notes())
        kept += (n.kind == kind && n.start >= from - 1.0e-9 && n.start < to - 1.0e-9) ? 1 : 0;

    // The cropped take ends where recording goes on, so new notes follow it.
    const double resume = proc.getResumeBeat();
    take.checkpoint (kind);
    take.crop (kind, from, to, resume - (to - from));
    trace.clear();
    showRange (resume - (to - from), resume);
    selectionChanged();
    return "Cropped to " + plural (bars, "bar") + " (bars " + juce::String (firstBar) + "-" + juce::String (firstBar + bars - 1)
           + "): " + plural (kept, kind == NoteKind::Beat ? "hit" : "note") + " kept. Ctrl+Z undoes it.";
}

// ---------------------------------------------------------------------------
// Selection and editing
// ---------------------------------------------------------------------------
int TakeView::numNotes() const    { return take.count (kind, false); }
int TakeView::numSelected() const { return take.count (kind, true); }

void TakeView::selectionChanged()
{
    take.touch();
    if (onSelectionChanged) onSelectionChanged();
    repaint();
}

void TakeView::selectNone()
{
    take.selectAll (kind, false);
    selectionChanged();
}

bool TakeView::undo()
{
    if (! take.undo (kind)) return false;
    selectionChanged();
    return true;
}

bool TakeView::redo()
{
    if (! take.redo (kind)) return false;
    selectionChanged();
    return true;
}

int TakeView::noteAt (juce::Point<float> p, Edge* edge) const
{
    const auto q = proc.getQuantize();
    const auto& notes = take.notes();
    for (int i = (int) notes.size(); --i >= 0;)
    {
        const auto& n = notes[(size_t) i];
        if (n.kind != kind) continue;
        const auto r = noteRect (n, q);
        if (! r.expanded (1.0f, 0.0f).contains (p)) continue;
        if (edge != nullptr)
        {
            *edge = Edge::None;
            if (r.getWidth() >= kEdgePx * 3.0f)
            {
                if (p.x >= r.getRight() - kEdgePx) *edge = Edge::Right;
                else if (p.x <= r.getX() + kEdgePx) *edge = Edge::Left;
            }
        }
        return i;
    }
    return -1;
}

void TakeView::selectInRect (juce::Rectangle<float> r, bool additive)
{
    const auto q = proc.getQuantize();
    auto& notes = take.notes();
    for (size_t i = 0; i < notes.size(); ++i)
    {
        auto& n = notes[i];
        if (n.kind != kind) continue;
        const bool before = additive && i < selectionBeforeDrag.size() && selectionBeforeDrag[i] != 0;
        n.selected = before || noteRect (n, q).intersects (r);
    }
}

void TakeView::selectInBeats (double from, double to, bool additive)
{
    if (to < from) std::swap (from, to);
    const auto q = proc.getQuantize();
    auto& notes = take.notes();
    for (size_t i = 0; i < notes.size(); ++i)
    {
        auto& n = notes[i];
        if (n.kind != kind) continue;
        double s, e;
        Take::placed (n, q, clock, s, e);
        const bool before = additive && i < selectionBeforeDrag.size() && selectionBeforeDrag[i] != 0;
        n.selected = before || (s >= from && s < to);
    }
}

void TakeView::deleteSelected()
{
    const int n = numSelected();
    if (n == 0) return;
    take.checkpoint (kind);
    take.deleteSelected (kind);
    selectionChanged();
    if (onStatus) onStatus ("Deleted " + plural (n, "note") + ". Ctrl+Z brings them back.");
}

void TakeView::duplicateSelected()
{
    const auto q = proc.getQuantize();
    double from = 0, to = 0;
    if (! take.range (kind, true, q, clock, from, to))
    {
        if (onStatus) onStatus ("Select some notes first, then Ctrl+D duplicates them");
        return;
    }
    // Right after the selection (a whole number of grid steps when quantizing).
    double len = to - from;
    if (q.on && q.grid > 0.0) len = std::max (q.grid, std::ceil (len / q.grid - 1.0e-6) * q.grid);
    if (len <= 1.0e-6) len = q.on ? q.grid : 1.0;

    take.checkpoint (kind);
    const int n = take.duplicateSelected (kind, len);
    selectionChanged();
    if (onStatus) onStatus ("Duplicated " + plural (n, "note"));
}

void TakeView::transposeSelected (int semis)
{
    if (numSelected() == 0) return;
    if (! isPitch())
    {
        if (onStatus) onStatus ("Drum hits have no octave: drag them up or down to another pad");
        return;
    }
    take.checkpoint (kind);
    const int n = take.transposeSelected (kind, semis);
    selectionChanged();
    if (onStatus) onStatus (plural (n, "note") + (semis > 0 ? " up" : " down") + " an octave");
}

void TakeView::beginEdit()
{
    if (editStarted) return;
    take.checkpoint (kind);
    editStarted = true;
}

void TakeView::applyMove (const juce::MouseEvent& e)
{
    if (! editStarted && e.position.getDistanceFrom (dragFrom) < 3.0f)
        return;

    const auto q = proc.getQuantize();
    const double dB = xToBeat (e.position.x) - xToBeat (dragFrom.x);
    const double d = q.on ? q.snap (anchor.placedStart + dB) - anchor.placedStart : dB;
    int dp = 0, dr = 0;
    if (isPitch()) dp = (int) std::lround ((dragFrom.y - e.position.y) / rowHeight());
    else           dr = (int) std::lround ((e.position.y - dragFrom.y) / laneRowHeight());

    beginEdit();
    std::unordered_map<uint32_t, size_t> where;
    auto& notes = take.notes();
    for (size_t i = 0; i < notes.size(); ++i) where[notes[i].id] = i;
    const auto settings = proc.getBeatSettings();

    for (auto& o : orig)
    {
        auto it = where.find (o.id);
        if (it == where.end()) continue;
        auto& n = notes[it->second];
        if (q.on)
        {
            n.start = o.placedStart + d;
            n.end = kind == NoteKind::Beat ? n.start + (o.end - o.start) : o.placedEnd + d;
        }
        else
        {
            n.start = o.start + d;
            n.end = o.end + d;
        }
        if (isPitch())
            n.note = juce::jlimit (0, 127, o.note + dp);
        else if (! lanes.empty())
        {
            const int row0 = laneRow[(size_t) juce::jlimit (0, kNumDrumSlots - 1, o.lane)];
            const int row = juce::jlimit (0, (int) lanes.size() - 1, std::max (0, row0) + dr);
            n.lane = lanes[(size_t) row];
            n.note = settings.notes[(size_t) n.lane];
        }
    }
    take.touch();
    repaint();
}

void TakeView::applyResize (const juce::MouseEvent& e, bool left)
{
    if (! editStarted && std::abs (e.position.x - dragFrom.x) < 2.0f)
        return;

    const auto q = proc.getQuantize();
    const double dB = xToBeat (e.position.x) - xToBeat (dragFrom.x);
    const double shortest = q.on ? q.grid : 1.0 / 32.0;

    beginEdit();
    std::unordered_map<uint32_t, size_t> where;
    auto& notes = take.notes();
    for (size_t i = 0; i < notes.size(); ++i) where[notes[i].id] = i;

    for (auto& o : orig)
    {
        auto it = where.find (o.id);
        if (it == where.end()) continue;
        auto& n = notes[it->second];
        const double s0 = q.on ? o.placedStart : o.start;
        const double e0 = q.on ? o.placedEnd : o.end;
        if (left)
        {
            const double s = q.on ? q.snap (o.placedStart + dB) : o.start + dB;
            n.start = std::min (s, e0 - shortest);
            n.end = e0;
        }
        else
        {
            const double en = q.on ? q.snap (o.placedEnd + dB) : o.end + dB;
            n.start = s0;
            n.end = std::max (en, s0 + shortest);
        }
    }
    take.touch();
    repaint();
}

void TakeView::drawInLane (juce::Point<float> p0, juce::Point<float> p1, bool stepped)
{
    const auto lane = laneArea();
    if (lane.isEmpty()) return;
    beginEdit();

    auto valueAt = [&] (float y)
    {
        return juce::jlimit (0.0f, 1.0f, 1.0f - (y - lane.getY()) / lane.getHeight());
    };
    auto yAt = [&] (float x)
    {
        if (std::abs (p1.x - p0.x) < 0.5f) return p1.y;
        const float t = juce::jlimit (0.0f, 1.0f, (x - p0.x) / (p1.x - p0.x));
        return p0.y + t * (p1.y - p0.y);
    };
    const float x0 = std::min (p0.x, p1.x), x1 = std::max (p0.x, p1.x);

    if (! laneShowsBend)
    {
        const auto q = proc.getQuantize();
        const bool onlySelected = numSelected() > 0;
        for (auto& n : take.notes())
        {
            if (n.kind != kind || (onlySelected && ! n.selected)) continue;
            double s, e;
            Take::placed (n, q, clock, s, e);
            const float x = beatToX (s);
            if (x < x0 - 3.0f || x > x1 + 3.0f) continue;
            int v = 1 + (int) std::lround (valueAt (yAt (x)) * 126.0f);
            if (stepped) v = (int) std::lround (v / 10.0) * 10;
            n.velocity = juce::jlimit (1, 127, v);
        }
    }
    else
    {
        // Replace the bends under the stroke with the drawn line.
        auto& bends = take.bends();
        const double b0 = xToBeat (x0 - 1.0f), b1 = xToBeat (x1 + 1.0f);
        bends.erase (std::remove_if (bends.begin(), bends.end(), [&] (const BendPoint& b) { return b.beat >= b0 && b.beat <= b1; }),
                     bends.end());
        const int channel = proc.getMelodySettings().channel;
        for (float x = x0;; x += 3.0f)
        {
            const float xx = std::min (x, x1);
            float t = valueAt (yAt (xx)) * 2.0f - 1.0f;   // -1..1
            if (stepped) t = std::round (t * 10.0f) / 10.0f;
            const int value = juce::jlimit (0, 16383, 8192 + (int) std::lround (t * 8191.0f));
            bends.push_back ({ xToBeat (xx), value, channel, take.newId() });
            if (xx >= x1) break;
        }
        std::stable_sort (bends.begin(), bends.end(), [] (const BendPoint& a, const BendPoint& b) { return a.beat < b.beat; });
    }
    take.touch();
    repaint();
}

void TakeView::mouseMove (const juce::MouseEvent& e)
{
    if (hasLane() && laneArea().expanded (0.0f, 2.0f).contains (e.position))
    {
        setMouseCursor (juce::MouseCursor::CrosshairCursor);
        return;
    }
    Edge edge = Edge::None;
    const int hit = rollArea().contains (e.position) ? noteAt (e.position, &edge) : -1;
    setMouseCursor (hit >= 0 && edge != Edge::None ? juce::MouseCursor::LeftRightResizeCursor
                    : hit >= 0 ? juce::MouseCursor::DraggingHandCursor
                               : juce::MouseCursor::NormalCursor);
}

void TakeView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    editStarted = false;
    orig.clear();

    if (e.mods.isPopupMenu())
    {
        showMenu();
        return;
    }

    const bool additive = e.mods.isCtrlDown() || e.mods.isCommandDown();
    selectionBeforeDrag.clear();
    for (auto& n : take.notes())
        selectionBeforeDrag.push_back (n.selected ? 1 : 0);

    dragFrom = e.position;
    band = {};

    // Velocity / bend lane
    if (hasLane())
    {
        const auto lane = laneArea();
        const auto tabs = juce::Rectangle<float> (lane.getX() - 40.0f, lane.getY(), 38.0f, lane.getHeight());
        if (tabs.contains (e.position))
        {
            laneShowsBend = e.position.y > tabs.getCentreY();
            repaint();
            return;
        }
        if (lane.expanded (0.0f, 2.0f).contains (e.position))
        {
            drag = Drag::Lane;
            lastDrawPoint = e.position;
            drawInLane (e.position, e.position, additive);
            return;
        }
    }

    if (rulerArea().expanded (0.0f, 2.0f).contains (e.position))
    {
        drag = Drag::Ruler;
        if (! additive) take.selectAll (kind, false);
        selectionChanged();
        return;
    }

    if (! rollArea().contains (e.position))
        return;

    Edge edge = Edge::None;
    const int hit = noteAt (e.position, &edge);
    if (hit >= 0)
    {
        auto& n = take.notes()[(size_t) hit];
        if (additive)
            n.selected = ! n.selected;
        else if (! n.selected)
        {
            take.selectAll (kind, false);
            n.selected = true;
        }
        selectionChanged();

        drag = Drag::None;
        if (! n.selected || n.isHeld())
            return;

        // Get ready to move or resize everything selected.
        const auto q = proc.getQuantize();
        for (auto& t : take.notes())
            if (t.kind == kind && t.selected && ! t.isHeld())
            {
                Orig o { t.id, t.start, t.end, 0.0, 0.0, t.note, t.lane };
                Take::placed (t, q, clock, o.placedStart, o.placedEnd);
                orig.push_back (o);
                if (t.id == n.id) anchor = o;
            }
        drag = edge == Edge::Left ? Drag::ResizeLeft : edge == Edge::Right ? Drag::ResizeRight : Drag::Move;
        return;
    }

    drag = Drag::Band;
    if (! additive) take.selectAll (kind, false);
    selectionChanged();
}

void TakeView::mouseDrag (const juce::MouseEvent& e)
{
    const bool additive = e.mods.isCtrlDown() || e.mods.isCommandDown();
    switch (drag)
    {
        case Drag::Move:        applyMove (e); break;
        case Drag::ResizeLeft:  applyResize (e, true); break;
        case Drag::ResizeRight: applyResize (e, false); break;
        case Drag::Lane:
            drawInLane (lastDrawPoint, e.position, additive);
            lastDrawPoint = e.position;
            break;
        case Drag::Band:
            band = juce::Rectangle<float> (dragFrom, e.position).getIntersection (rollArea());
            selectInRect (band, additive);
            selectionChanged();
            break;
        case Drag::Ruler:
        {
            const auto roll = rollArea();
            const float x1 = juce::jlimit (roll.getX(), roll.getRight(), dragFrom.x);
            const float x2 = juce::jlimit (roll.getX(), roll.getRight(), e.position.x);
            band = { std::min (x1, x2), roll.getY(), std::abs (x2 - x1), roll.getHeight() };
            selectInBeats (xToBeat (x1), xToBeat (x2), additive);
            selectionChanged();
            break;
        }
        case Drag::None:
        default: break;
    }
}

void TakeView::mouseUp (const juce::MouseEvent&)
{
    if (editStarted)
    {
        take.sortNotes();
        selectionChanged();
    }
    editStarted = false;
    drag = Drag::None;
    band = {};
    orig.clear();
    repaint();
}

bool TakeView::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
    {
        take.selectAll (kind, true);
        selectionChanged();
        return true;
    }
    if (k == juce::KeyPress ('d', juce::ModifierKeys::commandModifier, 0))
    {
        duplicateSelected();
        return true;
    }
    if (mods.isShiftDown() && ! mods.isCommandDown() && (k.getKeyCode() == juce::KeyPress::upKey || k.getKeyCode() == juce::KeyPress::downKey))
    {
        transposeSelected (k.getKeyCode() == juce::KeyPress::upKey ? 12 : -12);
        return true;
    }
    if (k == juce::KeyPress::deleteKey || k == juce::KeyPress::backspaceKey)
    {
        deleteSelected();
        return true;
    }
    if (k == juce::KeyPress::escapeKey)
    {
        selectNone();
        return true;
    }
    return false;
}

void TakeView::showMenu()
{
    const int sel = numSelected();
    juce::PopupMenu m;
    m.addItem (1, "Select all  (Ctrl+A)", numNotes() > 0);
    m.addItem (2, "Select none  (Esc)", sel > 0);
    m.addItem (3, "Delete " + plural (sel, "selected note") + "  (Del)", sel > 0);
    m.addItem (5, "Duplicate  (Ctrl+D)", sel > 0);
    m.addItem (6, "Octave up  (Shift+Up)", sel > 0 && isPitch());
    m.addItem (7, "Octave down  (Shift+Down)", sel > 0 && isPitch());
    m.addSeparator();
    m.addItem (8, "Undo  (Ctrl+Z)", take.canUndo (kind));
    m.addItem (9, "Redo  (Ctrl+Y)", take.canRedo (kind));
    m.addSeparator();
    m.addItem (4, "Back to live", ! follow);
    juce::PopupMenu show;
    const int bars[] { 1, 2, 4, 8, 16, 32, 64 };
    for (int i = 0; i < 7; ++i)
        show.addItem (10 + i, plural (bars[i], "bar"), true, barLock == bars[i]);
    show.addItem (20, "The whole take", numNotes() > 0);
    m.addSubMenu ("Show", show);
    m.addItem (21, "Snap to selection", sel > 0);
    m.addItem (22, "Snap to whole bars");
    m.addItem (23, "Crop to the bars in view", numNotes() > 0);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe = juce::Component::SafePointer<TakeView> (this), bars] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& v = *safe;
                         if (r == 1) { v.take.selectAll (v.kind, true); v.selectionChanged(); }
                         if (r == 2) v.selectNone();
                         if (r == 3) v.deleteSelected();
                         if (r == 4) v.setFollow (true);
                         if (r == 5) v.duplicateSelected();
                         if (r == 6) v.transposeSelected (12);
                         if (r == 7) v.transposeSelected (-12);
                         if (r == 8) v.undo();
                         if (r == 9) v.redo();
                         if (r >= 10 && r <= 16) v.showBars (bars[r - 10]);
                         if (r == 20)
                         {
                             double from = 0, to = 0;
                             if (v.take.range (v.kind, false, v.proc.getQuantize(), v.clock, from, to))
                                 v.showRange (std::floor (from / 4.0) * 4.0, std::ceil (to / 4.0) * 4.0);
                         }
                         if (r == 21) v.snapToSelection();
                         if (r == 22) v.snapToVisible();
                         if (r == 23 && v.onStatus) v.onStatus (v.cropToVisible());
                     });
}

// ---------------------------------------------------------------------------
// Export
// ---------------------------------------------------------------------------
juce::File TakeView::exportMidi()
{
    const bool selectedOnly = numSelected() > 0;
    const auto seq = take.toSequence (kind, selectedOnly, proc.getQuantize(), proc.getBeatClock());
    if (seq.getNumEvents() == 0)
        return {};
    const auto name = juce::String ("Vox2Midi ") + kindName (kind) + (selectedOnly ? " selection " : " take ")
                      + juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    return midifile::writeBeats (seq, proc.getBpm(), name);
}

// ---------------------------------------------------------------------------
// Painting
// ---------------------------------------------------------------------------
void TakeView::resized()
{
    auto r = getLocalBounds().reduced (8, 6);
    const auto roll = rollArea().toNearestInt();
    scrollBar.setBounds (roll.getX(), r.getBottom() - 10, roll.getWidth(), 10);
    liveButton.setBounds (roll.getRight() - 110, roll.getBottom() - 32, 104, 26);
}

void TakeView::paint (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRoundedRectangle (getLocalBounds().toFloat(), 10.0f);

    const auto roll = rollArea();
    const auto ruler = rulerArea();
    const auto q = proc.getQuantize();
    const double from = viewStart(), to = from + span;
    const float pxPerBeat = roll.getWidth() / (float) span;

    // ---- Background rows / lanes
    if (isPitch())
    {
        const float rowH = rowHeight();
        const float range = roll.getHeight() / rowH;
        const float lo = std::floor (centre - range * 0.5f);
        auto gutter = juce::Rectangle<float> (roll.getX() - 40.0f, roll.getY(), 38.0f, roll.getHeight());
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.getUnion (gutter).toNearestInt());
        for (int n = (int) lo; n <= (int) (lo + range); ++n)
        {
            const float y = pitchToY ((float) n) - rowH * 0.5f;
            const bool black = juce::MidiMessage::isMidiNoteBlack (n);
            g.setColour (black ? theme::panel.darker (0.2f) : theme::panelHi);
            g.fillRect (roll.getX(), y, roll.getWidth(), rowH - 1.0f);
            if (n >= 0 && n <= 127 && (n % 12 == 0 || rowH > 13.0f))
            {
                g.setColour (n % 12 == 0 ? theme::text : theme::dim);
                g.setFont (theme::font (std::min (11.0f, rowH * 0.9f), n % 12 == 0));
                g.drawText (juce::MidiMessage::getMidiNoteName (n, true, true, 4), gutter.withY (y).withHeight (rowH),
                            juce::Justification::centredRight);
            }
        }
    }
    else
    {
        const float laneH = laneRowHeight();
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.withLeft (roll.getX() - 56.0f).toNearestInt());
        for (size_t row = 0; row < lanes.size(); ++row)
        {
            const int lane = lanes[row];
            const float y = roll.getY() + ((float) row - laneScroll) * laneH;
            if (y + laneH < roll.getY() || y > roll.getBottom()) continue;
            g.setColour (row % 2 == 0 ? theme::panelHi : theme::panelHi.darker (0.12f));
            g.fillRect (roll.getX(), y + 1.0f, roll.getWidth(), laneH - 2.0f);
            g.setColour (lane / kPadsPerSet == proc.getPadSet() ? theme::dim : theme::dim.withAlpha (0.6f));
            g.setFont (theme::font (std::min (11.0f, laneH * 0.75f), true));
            g.drawText (proc.getPadName (lane).toUpperCase(),
                        juce::Rectangle<float> (roll.getX() - 56.0f, y, 52.0f, laneH), juce::Justification::centredLeft, true);
        }
    }
    if (! isPitch())
    {
        // The lane scroll bar: where the four lanes on screen are among the 8.
        const auto track = juce::Rectangle<float> (roll.getRight() + 3.0f, roll.getY(), 4.0f, roll.getHeight());
        g.setColour (theme::panelHi);
        g.fillRoundedRectangle (track, 2.0f);
        g.setColour (theme::line.brighter (0.35f));
        g.fillRoundedRectangle (track.withHeight (track.getHeight() * (float) kPadsPerSet / (float) kNumDrumSlots)
                                     .withY (track.getY() + track.getHeight() * laneScroll / (float) kNumDrumSlots), 2.0f);
    }

    // ---- Grid: quantize lines, beats, bars
    auto drawGrid = [&] (juce::Rectangle<float> area)
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (area.toNearestInt());

        if (q.on && q.grid * pxPerBeat >= 6.0f)
        {
            g.setColour (accent.withAlpha (0.08f));
            for (double b = std::ceil (from / q.grid) * q.grid; b < to; b += q.grid)
                g.fillRect (beatToX (b), area.getY(), 1.0f, area.getHeight());
        }
        if (pxPerBeat >= 8.0f)
        {
            g.setColour (theme::line.withAlpha (0.55f));
            for (double b = std::ceil (from); b < to; b += 1.0)
                g.fillRect (beatToX (b), area.getY(), 1.0f, area.getHeight());
        }
        const double barStep = pxPerBeat * 4.0f >= 6.0f ? 4.0 : 16.0;
        g.setColour (theme::line.brighter (0.35f));
        for (double b = std::ceil (from / barStep - 1.0e-9) * barStep; b <= to + 1.0e-9; b += barStep)
            g.fillRect (beatToX (b) - 0.5f, area.getY(), 1.5f, area.getHeight());
    };
    drawGrid (roll);

    const auto& notes = take.notes();
    const bool editing = drag == Drag::Move || drag == Drag::ResizeLeft || drag == Drag::ResizeRight;
    auto firstInView = [&] (double beat)
    {
        if (editing) return notes.begin();   // notes may be out of order while dragging
        return std::lower_bound (notes.begin(), notes.end(), beat - kLongestNote,
                                 [] (const TakeNote& n, double b) { return n.start < b; });
    };

    // ---- Notes
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.toNearestInt());

        for (auto it = firstInView (from); it != notes.end(); ++it)
        {
            const auto& n = *it;
            if (n.kind != kind || (! editing && n.start - 1.0 > to)) continue;
            const auto r = noteRect (n, q);
            if (r.isEmpty() || r.getRight() < roll.getX() || r.getX() > roll.getRight()) continue;

            const float alpha = kind == NoteKind::Beat ? 0.4f + 0.6f * (float) n.velocity / 127.0f : 0.85f;
            g.setColour (n.selected ? accent.brighter (0.35f) : accent.withAlpha (alpha));
            g.fillRoundedRectangle (r, std::min (4.0f, r.getHeight() * 0.3f));
            if (n.selected)
            {
                g.setColour (theme::text);
                g.drawRoundedRectangle (r.reduced (0.5f), std::min (4.0f, r.getHeight() * 0.3f), 1.5f);
            }
        }

        // Pitch trace (melody): the pitch you sang, as heard.
        if (kind == NoteKind::Melody && ! trace.empty())
        {
            auto it = std::lower_bound (trace.begin(), trace.end(), from,
                                        [] (const TracePoint& t, double b) { return t.beat < b; });
            juce::Path path;
            bool drawing = false;
            double lastBeat = -1.0e9;
            for (; it != trace.end() && it->beat <= to + 1.0; ++it)
            {
                if (it->pitch < 0.0f || it->beat - lastBeat > 0.75) drawing = false;
                lastBeat = it->beat;
                if (it->pitch < 0.0f) continue;
                const float x = beatToX (it->beat), y = pitchToY (it->pitch);
                if (! drawing) path.startNewSubPath (x, y); else path.lineTo (x, y);
                drawing = true;
            }
            g.setColour (theme::text.withAlpha (0.55f));
            g.strokePath (path, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Live position
        const float px = beatToX (clock);
        if (px >= roll.getX() && px <= roll.getRight())
        {
            g.setColour (theme::text.withAlpha (running ? 0.7f : 0.35f));
            g.fillRect (px - 1.0f, roll.getY(), 2.0f, roll.getHeight());
        }

        // Selection band
        if (! band.isEmpty())
        {
            g.setColour (theme::text.withAlpha (0.08f));
            g.fillRect (band);
            g.setColour (theme::text.withAlpha (0.5f));
            g.drawRect (band, 1.0f);
        }
    }

    // ---- Velocity / bend lane (melody)
    if (hasLane())
    {
        const auto lane = laneArea();
        g.setColour (theme::panelHi.darker (0.1f));
        g.fillRect (lane);
        drawGrid (lane);

        // Tabs in the gutter
        const auto tabs = juce::Rectangle<float> (lane.getX() - 40.0f, lane.getY(), 38.0f, lane.getHeight());
        g.setFont (theme::font (10.5f, true));
        g.setColour (laneShowsBend ? theme::dim : accent);
        g.drawText ("VEL", tabs.withTrimmedBottom (tabs.getHeight() * 0.5f), juce::Justification::centredRight);
        g.setColour (laneShowsBend ? accent : theme::dim);
        g.drawText ("BEND", tabs.withTrimmedTop (tabs.getHeight() * 0.5f), juce::Justification::centredRight);

        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (lane.toNearestInt());
        if (! laneShowsBend)
        {
            for (auto it = firstInView (from); it != notes.end(); ++it)
            {
                const auto& n = *it;
                if (n.kind != kind || (! editing && n.start - 1.0 > to)) continue;
                double st, en;
                Take::placed (n, q, clock, st, en);
                const float x = beatToX (st);
                if (x < lane.getX() - 4.0f || x > lane.getRight() + 4.0f) continue;
                const float y = lane.getBottom() - (float) (n.velocity - 1) / 126.0f * (lane.getHeight() - 4.0f) - 2.0f;
                g.setColour (n.selected ? accent.brighter (0.35f) : accent.withAlpha (0.8f));
                g.fillRect (x, y, 2.0f, lane.getBottom() - y);
                g.fillEllipse (x - 2.0f, y - 2.0f, 6.0f, 6.0f);
            }
        }
        else
        {
            const float mid = lane.getCentreY();
            g.setColour (theme::line);
            g.fillRect (lane.getX(), mid, lane.getWidth(), 1.0f);

            const auto& bends = take.bends();
            auto it = std::lower_bound (bends.begin(), bends.end(), from,
                                        [] (const BendPoint& b, double beat) { return b.beat < beat; });
            int value = it != bends.begin() ? std::prev (it)->value : 8192;
            auto toY = [&] (int v) { return mid - (float) (v - 8192) / 8192.0f * (lane.getHeight() * 0.5f - 2.0f); };
            juce::Path path;
            float x = lane.getX();
            path.startNewSubPath (x, toY (value));
            for (; it != bends.end() && it->beat <= to; ++it)
            {
                const float bx = beatToX (it->beat);
                path.lineTo (bx, toY (value));
                value = it->value;
                path.lineTo (bx, toY (value));
            }
            path.lineTo (lane.getRight(), toY (value));
            g.setColour (accent);
            g.strokePath (path, juce::PathStrokeType (1.5f));
        }
    }

    // ---- Ruler: bar numbers, chord names
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (ruler.toNearestInt());
        g.setFont (theme::font (10.5f, true));
        const float pxPerBar = pxPerBeat * 4.0f;
        const float numbersH = kind == NoteKind::Chord ? 14.0f : ruler.getHeight();
        const int every = pxPerBar >= 34.0f ? 1 : pxPerBar >= 17.0f ? 2 : pxPerBar >= 8.0f ? 4 : pxPerBar >= 4.0f ? 8 : 32;
        for (long long bar = (long long) std::floor (from / 4.0); bar * 4.0 < to; ++bar)
        {
            if (bar < 0 || bar % every != 0) continue;
            const float x = beatToX ((double) bar * 4.0);
            g.setColour (theme::dim);
            g.drawText (juce::String (bar + 1), juce::Rectangle<float> (x + 3.0f, ruler.getY(), 40.0f, numbersH),
                        juce::Justification::centredLeft);
        }

        if (kind == NoteKind::Chord)
        {
            const auto& marks = take.chordMarks();
            g.setFont (theme::font (12.0f, true));
            for (size_t i = 0; i < marks.size(); ++i)
            {
                const auto& m = marks[i];
                if (m.chord < 0) continue;
                const double b = q.snap (m.beat);
                const double next = i + 1 < marks.size() ? q.snap (marks[i + 1].beat) : clock;
                if (next < from || b > to) continue;
                const float x1 = std::max (beatToX (b), ruler.getX()), x2 = std::min (beatToX (next), ruler.getRight());
                const auto row = ruler.withTrimmedTop (numbersH + 1.0f);
                g.setColour (accent.withAlpha (0.18f));
                g.fillRoundedRectangle (juce::Rectangle<float> (x1, row.getY(), std::max (2.0f, x2 - x1 - 2.0f), row.getHeight()), 3.0f);
                g.setColour (accent);
                g.drawText (chords::name (m.chord, m.bassPc), juce::Rectangle<float> (x1 + 4.0f, row.getY(), std::max (0.0f, x2 - x1 - 6.0f), row.getHeight()),
                            juce::Justification::centredLeft, false);
            }
        }
    }

    // ---- Badge: current note / chord
    if (isPitch())
    {
        auto badge = juce::Rectangle<float> (roll.getRight() - 112.0f, roll.getY() + 8.0f, 104.0f, 48.0f);
        g.setColour (theme::bg.withAlpha (0.85f));
        g.fillRoundedRectangle (badge, 8.0f);
        g.setColour (badgeText.isNotEmpty() ? accent : theme::line);
        g.drawRoundedRectangle (badge, 8.0f, 1.5f);
        if (badgeText.isNotEmpty())
        {
            g.setFont (theme::font (badgeText.length() > 5 ? 22.0f : 28.0f, true));
            g.setColour (accent);
            g.drawText (badgeText, badge, juce::Justification::centred);
        }
        else if (quietFrames > 20)
        {
            // Sound is coming in, but it's quieter than the gate.
            g.setFont (theme::font (11.5f, true));
            g.setColour (theme::rec);
            g.drawText ("too quiet:", badge.withTrimmedBottom (24.0f).translated (0.0f, 4.0f), juce::Justification::centred);
            g.drawText ("turn GATE down", badge.withTrimmedTop (22.0f).translated (0.0f, -4.0f), juce::Justification::centred);
        }
        else
        {
            g.setFont (theme::font (12.0f));
            g.setColour (theme::dim);
            g.drawText (kind == NoteKind::Chord ? (proc.chordListen.load() ? "play one note" : "play a chord") : "sing or hum",
                        badge, juce::Justification::centred);
        }

        // Level meter with the gate marker
        auto meter = juce::Rectangle<float> (roll.getRight() + 5.0f, roll.getY() + 6.0f, 8.0f, roll.getHeight() - 12.0f);
        auto toY = [&] (float db) { return meter.getBottom() - juce::jmap (juce::jlimit (-80.0f, 0.0f, db), -80.0f, 0.0f, 0.0f, meter.getHeight()); };
        g.setColour (theme::line);
        g.fillRoundedRectangle (meter, 3.0f);
        g.setColour (level > gate ? accent : theme::text.withAlpha (0.45f));   // under the gate: grey but visible
        g.fillRoundedRectangle (meter.withTop (toY (level)), 3.0f);
        g.setColour (theme::text);
        g.fillRect (meter.getX() - 3.0f, toY (gate) - 1.0f, meter.getWidth() + 6.0f, 2.0f);
    }

    // ---- Stopped
    if (! running)
    {
        g.setColour (theme::dim);
        g.setFont (theme::font (11.0f, true));
        g.drawText (proc.isHostControlled() ? "STOPPED - records while the DAW plays" : "STOPPED - press Play (or Space) to record",
                    juce::Rectangle<float> (roll.getX() + 8.0f, roll.getY() + 6.0f, 360.0f, 14.0f), juce::Justification::centredLeft);
    }

    // ---- First-time hint
    if (numNotes() == 0)
    {
        const juce::String first = kind == NoteKind::Beat  ? "Beatbox: every hit you make stays here."
                                 : kind == NoteKind::Chord ? "Play chords (guitar, keys, several voices): they all stay here."
                                                           : "Sing or hum: every note you make stays here.";
        auto box = roll.withSizeKeepingCentre (std::min (roll.getWidth() - 20.0f, 560.0f), 44.0f);
        if (isPitch()) box = box.withY (roll.getBottom() - 60.0f);
        g.setColour (theme::text.withAlpha (0.75f));
        g.setFont (theme::font (13.0f, true));
        g.drawText (first, box.removeFromTop (20.0f), juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (theme::font (12.0f));
        g.drawText (isPitch() ? "Wheel: up/down, Shift+wheel: time, Ctrl+wheel: zoom. Drag notes to edit, then drag the MIDI out."
                              : "Shift+wheel or wheel: time, Ctrl+wheel: zoom. Drag hits to edit, then drag the MIDI out.",
                    box, juce::Justification::centred);
    }
}

} // namespace v2m
