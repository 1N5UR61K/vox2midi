#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <deque>
#include "Take.h"

namespace v2m
{

class Vox2MidiProcessor;

// The take as a scrolling timeline: a piano roll (melody, chords) or drum
// lanes (beat). It follows the live notes, but nothing is thrown away.
//   - Wheel: up/down through the notes (piano roll) or the 8 drum lanes (4 fit
//     at a time; switching the pad set scrolls to its lanes), Shift + wheel:
//     back and forth in time, Ctrl + wheel: zoom around the mouse.
//   - Click a note to select it, Ctrl + click adds/removes, drag on empty space
//     to select a box (in the bar ruler: a stretch of time).
//   - Drag notes to move them, drag their ends to resize (on the grid when
//     Quantize is on). Ctrl+D duplicates, Shift+Up/Down = an octave,
//     Del deletes, Ctrl+A selects all, Esc selects none.
//   - Melody: a velocity / pitch-bend lane under the roll; draw in it to change
//     the values (hold Ctrl for steps of 10).
//   - Snap (to the selection or to whole bars) and Crop (to the bars in view).
class TakeView : public juce::Component,
                 private juce::ScrollBar::Listener
{
public:
    explicit TakeView (Vox2MidiProcessor&);
    ~TakeView() override;

    void setKind (NoteKind);
    NoteKind getKind() const { return kind; }
    void setAccent (juce::Colour);

    // From the editor's timer (~30 Hz).
    void update (float pitch, float levelDb, float gateDb, const juce::String& badge);

    int numNotes() const;
    int numSelected() const;
    juce::File exportMidi();   // the selection, or everything; an invalid File if there are no notes
    void selectNone();

    // Take tools
    bool undo();
    bool redo();
    bool snapToSelection();               // false when nothing is selected
    void snapToVisible();
    juce::String cropToVisible();         // a message for the status line
    void clearTrace() { trace.clear(); repaint(); }
    void showRange (double from, double to);   // e.g. after loading converted notes
    // The whole bars in view: [from, to) on bar lines (at least one bar).
    void visibleBars (double& from, double& to) const;

    std::function<void()> onSelectionChanged;
    std::function<void (const juce::String&)> onStatus;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct TracePoint { double beat; float pitch; };
    enum class Drag { None, Band, Ruler, Move, ResizeLeft, ResizeRight, Lane };
    enum class Edge { None, Left, Right };
    struct Orig { uint32_t id; double start, end, placedStart, placedEnd; int note, lane; };

    bool isPitch() const { return kind != NoteKind::Beat; }
    bool hasLane() const { return kind == NoteKind::Melody; }
    juce::Rectangle<float> rollArea() const;
    juce::Rectangle<float> rulerArea() const;
    juce::Rectangle<float> laneArea() const;      // velocity / bend (melody)
    float rulerHeight() const { return kind == NoteKind::Chord ? 36.0f : 20.0f; }
    double viewStart() const;
    double liveStart() const;
    double xToBeat (float x) const;
    float beatToX (double beat) const;
    float pitchToY (float pitch) const;   // centre of the row
    float rowHeight() const;
    int visibleRows() const;
    float laneRowHeight() const;
    juce::Rectangle<float> noteRect (const TakeNote&, const Quantize&) const;
    int noteAt (juce::Point<float>, Edge* edge = nullptr) const;
    void selectInRect (juce::Rectangle<float>, bool additive);
    void selectInBeats (double from, double to, bool additive);
    void deleteSelected();
    void duplicateSelected();
    void transposeSelected (int semis);
    void setFollow (bool);
    void scrollTo (double newStart);
    void scrollPitch (float rows);
    void scrollLanes (float lanes);
    void updateScrollBar();
    void updatePitchRange();
    void updateLanes();
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void showMenu();
    void showBars (int bars);
    void selectionChanged();
    void beginEdit();
    void applyMove (const juce::MouseEvent&);
    void applyResize (const juce::MouseEvent&, bool left);
    void drawInLane (juce::Point<float> from, juce::Point<float> to, bool stepped);

    Vox2MidiProcessor& proc;
    Take& take;
    NoteKind kind = NoteKind::Melody;
    juce::Colour accent;

    double clock = 0.0;            // live position (beats)
    double span = 12.0;            // beats across the view
    double start = 0.0;            // left edge when not following
    bool follow = true;
    int barLock = 0;               // > 0: the view shows exactly this many whole bars
    float centre = 60.0f;          // pitch in the middle of the view
    bool manualPitch = false;
    std::deque<TracePoint> trace;
    float level = -100.0f, gate = -45.0f;
    juce::String badgeText;
    int quietFrames = 0;           // signal there, but under the gate
    bool running = true;
    int lastVersion = -1;

    // Drum lanes: one per pad, four on screen at a time.
    std::vector<int> lanes;
    std::array<int, 16> laneRow {};
    float laneScroll = 0.0f;   // the top lane on screen (can be between two lanes)
    int shownSet = -1;

    // Velocity / bend lane
    bool laneShowsBend = false;

    // Mouse
    Drag drag = Drag::None;
    juce::Point<float> dragFrom, lastDrawPoint;
    juce::Rectangle<float> band;
    std::vector<char> selectionBeforeDrag;
    std::vector<Orig> orig;
    Orig anchor {};
    bool editStarted = false;

    juce::ScrollBar scrollBar { false };
    juce::TextButton liveButton { "Back to live" };
    bool updatingScrollBar = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TakeView)
};

} // namespace v2m
