#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <deque>
#include "Take.h"

namespace v2m
{

class Vox2MidiProcessor;

// The take as a scrolling timeline: a piano roll (melody, chords) or drum
// lanes (beat). It follows the live notes at the same speed as before, but
// nothing is thrown away:
//   - mouse wheel scrolls back in time (and forward again to follow live),
//     Ctrl + wheel zooms, Shift + wheel moves the notes up/down,
//   - drag to select notes (drag in the bar ruler to select a stretch of time),
//     click a note to select it, Shift adds; Ctrl+A, Delete, Esc,
//   - the selection (or the whole take when nothing is selected) is what gets
//     exported.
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

    std::function<void()> onSelectionChanged;
    std::function<void (const juce::String&)> onStatus;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    bool keyPressed (const juce::KeyPress&) override;

private:
    struct TracePoint { double beat; float pitch; };

    bool isPitch() const { return kind != NoteKind::Beat; }
    juce::Rectangle<float> rollArea() const;
    juce::Rectangle<float> rulerArea() const;
    float rulerHeight() const { return kind == NoteKind::Chord ? 36.0f : 20.0f; }
    double viewStart() const;
    double xToBeat (float x) const;
    float beatToX (double beat) const;
    float pitchToY (float pitch) const;   // centre of the row
    float rowHeight() const;
    juce::Rectangle<float> noteRect (const TakeNote&, const Quantize&) const;
    int noteAt (juce::Point<float>) const;
    void selectInRect (juce::Rectangle<float>, bool additive);
    void selectInBeats (double from, double to, bool additive);
    void deleteSelected();
    void setFollow (bool);
    void scrollTo (double newStart);
    void updateScrollBar();
    void updatePitchRange();
    void scrollBarMoved (juce::ScrollBar*, double newRangeStart) override;
    void showMenu();
    void selectionChanged();

    Vox2MidiProcessor& proc;
    Take& take;
    NoteKind kind = NoteKind::Melody;
    juce::Colour accent;

    double clock = 0.0;            // live position (beats)
    double span = 12.0;            // beats across the view
    double start = 0.0;            // left edge when not following
    bool follow = true;
    float centre = 60.0f;          // pitch in the middle of the view
    bool manualPitch = false;
    std::deque<TracePoint> trace;
    float level = -100.0f, gate = -45.0f;
    juce::String badgeText;
    int quietFrames = 0;           // signal there, but under the gate
    bool running = true;
    int lastVersion = -1;

    // Mouse
    enum class Drag { None, Band, Ruler };
    Drag drag = Drag::None;
    juce::Point<float> dragFrom;
    juce::Rectangle<float> band;
    std::vector<char> selectionBeforeDrag;

    juce::ScrollBar scrollBar { false };
    juce::TextButton liveButton { "Back to live" };
    bool updatingScrollBar = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TakeView)
};

} // namespace v2m
