#include "TakeView.h"
#include "Theme.h"
#include "PluginProcessor.h"
#include "MidiFileUtils.h"
#include "dsp/Chords.h"

namespace v2m
{

namespace
{
constexpr float kLeadIn = 0.92f;          // live edge sits at 92% of the width
constexpr size_t kMaxTrace = 60000;       // ~33 minutes of pitch trace at 30 Hz
constexpr double kLongestNote = 64.0;     // beats; for finding the notes in view quickly

const char* kindName (NoteKind k)
{
    return k == NoteKind::Beat ? "Beat" : k == NoteKind::Chord ? "Chords" : "Melody";
}
}

TakeView::TakeView (Vox2MidiProcessor& p) : proc (p), take (p.getTake())
{
    accent = theme::melody;
    setWantsKeyboardFocus (true);

    scrollBar.setAutoHide (false);
    scrollBar.addListener (this);
    scrollBar.setColour (juce::ScrollBar::thumbColourId, theme::line.brighter (0.25f));
    addAndMakeVisible (scrollBar);

    liveButton.setTooltip ("Jump back to what you're playing now");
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
    r.removeFromTop (rulerHeight());   // bar ruler (+ chord names)
    r.removeFromLeft (isPitch() ? 40.0f : 56.0f);
    if (isPitch()) r.removeFromRight (18.0f);   // level meter
    return r;
}

juce::Rectangle<float> TakeView::rulerArea() const
{
    auto roll = rollArea();
    return { roll.getX(), roll.getY() - rulerHeight(), roll.getWidth(), rulerHeight() - 2.0f };
}

double TakeView::viewStart() const
{
    return follow ? clock - span * kLeadIn : start;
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

float TakeView::pitchToY (float pitch) const
{
    const auto roll = rollArea();
    const float range = roll.getHeight() / rowHeight();
    const float lo = std::floor (centre - range * 0.5f);
    return roll.getBottom() - (pitch - lo + 0.5f) * rowHeight();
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

    const auto roll = rollArea();
    const float laneH = roll.getHeight() / (float) kNumDrumSlots;
    const int lane = juce::jlimit (0, kNumDrumSlots - 1, n.lane);
    return { x1, roll.getY() + (float) lane * laneH + 3.0f, std::max (5.0f, x2 - x1), laneH - 6.0f };
}

// ---------------------------------------------------------------------------
// Live update
// ---------------------------------------------------------------------------
void TakeView::update (float pitch, float levelDb, float gateDb, const juce::String& badge)
{
    clock = proc.getBeatClock();
    running = proc.isRunning();
    level = levelDb;
    gate = gateDb;
    badgeText = badge;

    // Sound coming in but under the gate for a while: say so on the badge.
    if (badge.isEmpty() && level > gate - 30.0f && level <= gate) ++quietFrames;
    else quietFrames = 0;

    if (kind == NoteKind::Melody)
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

    updatePitchRange();
    updateScrollBar();
    repaint();
}

void TakeView::updatePitchRange()
{
    if (! isPitch() || manualPitch)
        return;

    const float range = rollArea().getHeight() / rowHeight();
    float target = centre;

    if (follow)
    {
        // Follow what's playing: the held notes, else the sung pitch.
        float sum = 0.0f;
        int held = 0;
        for (auto it = take.notes().rbegin(); it != take.notes().rend() && held < 8; ++it)
        {
            if (it->kind != kind) continue;
            if (! it->isHeld()) break;
            sum += (float) it->note;
            ++held;
        }
        if (held > 0) target = sum / (float) held;
        else if (! trace.empty() && trace.back().pitch >= 0.0f) target = trace.back().pitch;

        if (std::abs (target - centre) > range * 0.3f)
            centre += (target - centre) * 0.25f;
    }
    else
    {
        // Looking back: fit the notes in view.
        int lo = 128, hi = -1;
        const double from = viewStart(), to = from + span;
        for (auto& n : take.notes())
            if (n.kind == kind && n.start < to && (n.isHeld() || n.end > from))
            {
                lo = std::min (lo, n.note);
                hi = std::max (hi, n.note);
            }
        if (hi >= 0)
            centre += ((float) (lo + hi) * 0.5f - centre) * 0.35f;
    }
    centre = juce::jlimit (20.0f, 108.0f, centre);
}

// ---------------------------------------------------------------------------
// Scrolling
// ---------------------------------------------------------------------------
void TakeView::setFollow (bool f)
{
    follow = f;
    if (f) manualPitch = false;
    liveButton.setVisible (! f);
    repaint();
}

void TakeView::scrollTo (double newStart)
{
    double first = clock - span;
    for (auto& n : take.notes())
        if (n.kind == kind) { first = std::min (first, n.start); break; }
    const double minStart = first - span * 0.1;
    const double liveStart = clock - span * kLeadIn;

    if (newStart >= liveStart - 1.0e-6)
        setFollow (true);
    else
    {
        start = std::max (newStart, minStart);
        setFollow (false);
    }
    updateScrollBar();
    repaint();
}

void TakeView::updateScrollBar()
{
    double first = clock - span;
    for (auto& n : take.notes())
        if (n.kind == kind) { first = std::min (first, n.start); break; }

    const double lo = first - span * 0.1, hi = clock + span * (1.0 - kLeadIn);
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
        // Zoom around the mouse.
        const double anchor = xToBeat (e.position.x);
        const double frac = (anchor - viewStart()) / span;
        span = juce::jlimit (1.0, 1024.0, span * std::exp (-(double) w.deltaY * 2.5));
        if (! follow)
            start = anchor - frac * span;
        updateScrollBar();
        repaint();
        return;
    }

    if (e.mods.isShiftDown() && isPitch())
    {
        centre = juce::jlimit (20.0f, 108.0f, centre + w.deltaY * 24.0f);
        manualPitch = true;
        repaint();
        return;
    }

    const double d = std::abs (w.deltaX) > std::abs (w.deltaY) ? -w.deltaX : w.deltaY;
    scrollTo (viewStart() - d * span * 0.6);
}

// ---------------------------------------------------------------------------
// Selection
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

int TakeView::noteAt (juce::Point<float> p) const
{
    const auto q = proc.getQuantize();
    const auto& notes = take.notes();
    for (int i = (int) notes.size(); --i >= 0;)
        if (notes[(size_t) i].kind == kind && noteRect (notes[(size_t) i], q).expanded (1.0f, 0.0f).contains (p))
            return i;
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
    take.deleteSelected (kind);
    selectionChanged();
    if (onStatus) onStatus ("Deleted " + juce::String (n) + " note" + (n == 1 ? "" : "s"));
}

void TakeView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();

    if (e.mods.isPopupMenu())
    {
        showMenu();
        return;
    }

    const bool additive = e.mods.isShiftDown();
    selectionBeforeDrag.clear();
    for (auto& n : take.notes())
        selectionBeforeDrag.push_back (n.selected ? 1 : 0);

    dragFrom = e.position;
    band = {};

    if (rulerArea().expanded (0.0f, 2.0f).contains (e.position))
    {
        drag = Drag::Ruler;
        if (! additive) take.selectAll (kind, false);
        selectionChanged();
        return;
    }

    if (! rollArea().contains (e.position))
        return;

    const int hit = noteAt (e.position);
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
        drag = Drag::None;
        selectionChanged();
        return;
    }

    drag = Drag::Band;
    if (! additive) take.selectAll (kind, false);
    selectionChanged();
}

void TakeView::mouseDrag (const juce::MouseEvent& e)
{
    const bool additive = e.mods.isShiftDown();
    if (drag == Drag::Band)
    {
        band = juce::Rectangle<float> (dragFrom, e.position).getIntersection (rollArea());
        selectInRect (band, additive);
        selectionChanged();
    }
    else if (drag == Drag::Ruler)
    {
        const auto roll = rollArea();
        const float x1 = juce::jlimit (roll.getX(), roll.getRight(), dragFrom.x);
        const float x2 = juce::jlimit (roll.getX(), roll.getRight(), e.position.x);
        band = { std::min (x1, x2), roll.getY(), std::abs (x2 - x1), roll.getHeight() };
        selectInBeats (xToBeat (x1), xToBeat (x2), additive);
        selectionChanged();
    }
}

void TakeView::mouseUp (const juce::MouseEvent&)
{
    drag = Drag::None;
    band = {};
    repaint();
}

bool TakeView::keyPressed (const juce::KeyPress& k)
{
    if (k == juce::KeyPress ('a', juce::ModifierKeys::commandModifier, 0))
    {
        take.selectAll (kind, true);
        selectionChanged();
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
    m.addItem (3, "Delete " + juce::String (sel) + " selected note" + (sel == 1 ? "" : "s") + "  (Del)", sel > 0);
    m.addSeparator();
    m.addItem (4, "Back to live", ! follow);
    juce::PopupMenu zoom;
    zoom.addItem (10, "1 bar");
    zoom.addItem (11, "4 bars");
    zoom.addItem (12, "8 bars");
    zoom.addItem (13, "16 bars");
    zoom.addItem (14, "The whole take", numNotes() > 0);
    m.addSubMenu ("Show", zoom);

    m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMousePosition(),
                     [safe = juce::Component::SafePointer<TakeView> (this)] (int r)
                     {
                         if (safe == nullptr || r == 0) return;
                         auto& v = *safe;
                         if (r == 1) { v.take.selectAll (v.kind, true); v.selectionChanged(); }
                         if (r == 2) v.selectNone();
                         if (r == 3) v.deleteSelected();
                         if (r == 4) v.setFollow (true);
                         if (r >= 10 && r <= 13) { v.span = 4.0 * (r == 10 ? 1 : r == 11 ? 4 : r == 12 ? 8 : 16); v.updateScrollBar(); v.repaint(); }
                         if (r == 14)
                         {
                             double first = v.clock;
                             for (auto& n : v.take.notes()) if (n.kind == v.kind) { first = n.start; break; }
                             v.span = juce::jlimit (4.0, 4096.0, (v.clock - first) * 1.08 + 1.0);
                             v.scrollTo (first - v.span * 0.02);
                         }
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
        for (int n = (int) lo; n < (int) (lo + range); ++n)
        {
            const float y = pitchToY ((float) n) - rowH * 0.5f;
            const bool black = juce::MidiMessage::isMidiNoteBlack (n);
            g.setColour (black ? theme::panel.darker (0.2f) : theme::panelHi);
            g.fillRect (roll.getX(), y, roll.getWidth(), rowH - 1.0f);
            if (n % 12 == 0 || rowH > 13.0f)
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
        const float laneH = roll.getHeight() / (float) kNumDrumSlots;
        for (int lane = 0; lane < kNumDrumSlots; ++lane)
        {
            const float y = roll.getY() + (float) lane * laneH;
            g.setColour (lane % 2 == 0 ? theme::panelHi : theme::panelHi.darker (0.12f));
            g.fillRect (roll.getX(), y + 1.0f, roll.getWidth(), laneH - 2.0f);
            g.setColour (theme::dim);
            g.setFont (theme::font (11.0f, true));
            g.drawText (juce::String (drumSlotName (lane)).toUpperCase(),
                        juce::Rectangle<float> (roll.getX() - 56.0f, y, 52.0f, laneH), juce::Justification::centredLeft);
        }
    }

    // ---- Grid: quantize lines, beats, bars
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.toNearestInt());

        if (q.on && q.grid * pxPerBeat >= 6.0f)
        {
            g.setColour (accent.withAlpha (0.08f));
            for (double b = std::ceil (from / q.grid) * q.grid; b < to; b += q.grid)
                g.fillRect (beatToX (b), roll.getY(), 1.0f, roll.getHeight());
        }
        if (pxPerBeat >= 8.0f)
        {
            g.setColour (theme::line.withAlpha (0.55f));
            for (double b = std::ceil (from); b < to; b += 1.0)
                g.fillRect (beatToX (b), roll.getY(), 1.0f, roll.getHeight());
        }
        const double barStep = pxPerBeat * 4.0f >= 6.0f ? 4.0 : 16.0;
        g.setColour (theme::line.brighter (0.35f));
        for (double b = std::ceil (from / barStep) * barStep; b < to; b += barStep)
            g.fillRect (beatToX (b) - 0.5f, roll.getY(), 1.5f, roll.getHeight());
    }

    // ---- Notes
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (roll.toNearestInt());

        const auto& notes = take.notes();
        auto first = std::lower_bound (notes.begin(), notes.end(), from - kLongestNote,
                                       [] (const TakeNote& n, double b) { return n.start < b; });
        for (auto it = first; it != notes.end(); ++it)
        {
            const auto& n = *it;
            if (n.kind != kind || n.start - 1.0 > to) continue;
            const auto r = noteRect (n, q);
            if (r.getRight() < roll.getX() || r.getX() > roll.getRight()) continue;

            const float alpha = kind == NoteKind::Beat ? 0.4f + 0.6f * (float) n.velocity / 127.0f : 0.85f;
            g.setColour (n.selected ? accent.brighter (0.35f) : accent.withAlpha (alpha));
            g.fillRoundedRectangle (r, std::min (4.0f, r.getHeight() * 0.3f));
            if (n.selected)
            {
                g.setColour (theme::text);
                g.drawRoundedRectangle (r.reduced (0.5f), std::min (4.0f, r.getHeight() * 0.3f), 1.5f);
            }
        }

        // Pitch trace (melody)
        if (kind == NoteKind::Melody && ! trace.empty())
        {
            auto it = std::lower_bound (trace.begin(), trace.end(), from,
                                        [] (const TracePoint& t, double b) { return t.beat < b; });
            juce::Path path;
            bool drawing = false;
            double lastBeat = -1.0e9;
            for (; it != trace.end(); ++it)
            {
                if (it->pitch < 0.0f || it->beat - lastBeat > 0.75) drawing = false;
                lastBeat = it->beat;
                if (it->pitch < 0.0f) continue;
                const float x = beatToX (it->beat), y = pitchToY (it->pitch);
                if (! drawing) path.startNewSubPath (x, y); else path.lineTo (x, y);
                drawing = true;
            }
            g.setColour (theme::text.withAlpha (0.8f));
            g.strokePath (path, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        // Live position
        const float px = beatToX (clock);
        if (px >= roll.getX() && px <= roll.getRight())
        {
            g.setColour (theme::text.withAlpha (0.7f));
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
            g.drawText (kind == NoteKind::Chord ? "play a chord" : "sing or hum", badge, juce::Justification::centred);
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
        g.drawText (proc.isHostControlled() ? "STOPPED - records while the DAW plays" : "STOPPED - press Play to record",
                    juce::Rectangle<float> (roll.getX() + 8.0f, roll.getY() + 6.0f, 320.0f, 14.0f), juce::Justification::centredLeft);
    }

    // ---- First-time hint
    if (numNotes() == 0)
    {
        const juce::String first = kind == NoteKind::Beat  ? "Beatbox: every hit you make stays here."
                                 : kind == NoteKind::Chord ? "Play chords (guitar, keys, several voices): they all stay here."
                                                           : "Sing or hum: every note you make stays here.";
        auto box = roll.withSizeKeepingCentre (std::min (roll.getWidth() - 20.0f, 520.0f), 44.0f);
        if (isPitch()) box = box.withY (roll.getBottom() - 60.0f);
        g.setColour (theme::text.withAlpha (0.75f));
        g.setFont (theme::font (13.0f, true));
        g.drawText (first, box.removeFromTop (20.0f), juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (theme::font (12.0f));
        g.drawText ("Scroll back with the mouse wheel, drag to select, then drag the MIDI out (top right).", box,
                    juce::Justification::centred);
    }
}

} // namespace v2m
