#include "PluginEditor.h"
#include "OfflineConverter.h"
#include "MidiFileUtils.h"
#include "dsp/Chords.h"

namespace v2m
{

// ---------------------------------------------------------------------------
// Knob
// ---------------------------------------------------------------------------
Knob::Knob (juce::AudioProcessorValueTreeState& apvts, const juce::String& id, const juce::String& caption, const juce::String& tip)
{
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::TextBoxBelow, false, 80, 16);
    slider.setTooltip (tip);
    addAndMakeVisible (slider);

    label.setText (caption, juce::dontSendNotification);
    label.setJustificationType (juce::Justification::centred);
    label.setFont (theme::font (12.0f, true));
    label.setColour (juce::Label::textColourId, theme::dim);
    addAndMakeVisible (label);

    attachment = std::make_unique<SliderAttachment> (apvts, id, slider);
}

void Knob::setAccent (juce::Colour c)
{
    slider.setColour (juce::Slider::rotarySliderFillColourId, c);
}

void Knob::resized()
{
    auto r = getLocalBounds();
    label.setBounds (r.removeFromTop (16));
    slider.setBounds (r);
}

// ---------------------------------------------------------------------------
// Drag tile
// ---------------------------------------------------------------------------
void MidiDragTile::setText (const juce::String& main, const juce::String& sub, bool isReady)
{
    if (main == mainText && sub == subText && isReady == ready)
        return;
    mainText = main;
    subText = sub;
    ready = isReady;
    setMouseCursor (ready ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void MidiDragTile::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);

    g.setColour (ready ? accent.withAlpha (0.15f) : theme::panelHi);
    g.fillRoundedRectangle (r, 8.0f);

    juce::Path border;
    border.addRoundedRectangle (r, 8.0f);
    juce::Path dashed;
    const float dashes[] { 5.0f, 4.0f };
    juce::PathStrokeType (1.5f).createDashedStroke (dashed, border, dashes, 2);
    g.setColour (ready ? accent : theme::line);
    g.fillPath (dashed);

    auto text = r.reduced (10.0f, 3.0f);
    if (subText.isNotEmpty())
    {
        g.setColour (ready ? theme::text : theme::dim);
        g.setFont (theme::font (13.0f, true));
        g.drawText (mainText, text.removeFromTop (text.getHeight() * 0.52f), juce::Justification::bottomLeft, true);
        g.setFont (theme::font (11.5f));
        g.setColour (theme::dim);
        g.drawText (subText, text, juce::Justification::topLeft, true);
    }
    else
    {
        g.setColour (ready ? theme::text : theme::dim);
        g.setFont (theme::font (13.0f, ready));
        g.drawText (mainText, text, juce::Justification::centredLeft, true);
    }
}

void MidiDragTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || ! ready || ! makeFile || e.getDistanceFromDragStart() < 4)
        return;

    const auto file = makeFile();
    if (! file.existsAsFile())
        return;

    dragging = true;
    juce::DragAndDropContainer::performExternalDragDropOfFiles ({ file.getFullPathName() }, false, this,
                                                                [safe = juce::Component::SafePointer<MidiDragTile> (this)]
                                                                { if (safe) safe->dragging = false; });
}

// ---------------------------------------------------------------------------
// IconButton
// ---------------------------------------------------------------------------
void IconButton::paintButton (juce::Graphics& g, bool over, bool down)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    if (framed)
    {
        g.setColour (theme::panelHi.brighter (over ? 0.1f : 0.0f));
        g.fillRoundedRectangle (r, 6.0f);
        g.setColour (theme::line);
        g.drawRoundedRectangle (r, 6.0f, 1.0f);
    }
    const auto c = ! isEnabled() ? theme::dim.withAlpha (0.4f) : over ? theme::text : theme::dim;
    g.setColour (c);
    auto box = r.withSizeKeepingCentre (14.0f, 14.0f).translated (down ? 0.5f : 0.0f, down ? 0.5f : 0.0f);

    juce::Path p;
    if (icon == Icon::Undo || icon == Icon::Redo)
    {
        // A hooked arrow: a half circle with a head at its start
        const bool undo = icon == Icon::Undo;
        const float cx = box.getCentreX(), cy = box.getCentreY() + 1.0f, rad = 5.0f;
        juce::Path arc;
        arc.addCentredArc (cx, cy, rad, rad, 0.0f, undo ? -juce::MathConstants<float>::halfPi : juce::MathConstants<float>::halfPi,
                           undo ? juce::MathConstants<float>::pi * 0.9f : -juce::MathConstants<float>::pi * 0.9f, true);
        g.strokePath (arc, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        const float hx = undo ? cx - rad : cx + rad, hy = cy;
        p.addTriangle (hx - 3.5f, hy - 1.0f, hx + 3.5f, hy - 1.0f, hx, hy - 5.5f);
        g.fillPath (p);
    }
    else
    {
        const bool left = icon == Icon::Left;
        const float cx = box.getCentreX(), cy = box.getCentreY();
        p.startNewSubPath (cx + (left ? 3.0f : -3.0f), cy - 6.0f);
        p.lineTo (cx + (left ? -3.0f : 3.0f), cy);
        p.lineTo (cx + (left ? 3.0f : -3.0f), cy + 6.0f);
        g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
}

// ---------------------------------------------------------------------------
// Editor
// ---------------------------------------------------------------------------
namespace
{
// Nothing but the take view (and text being typed) takes the keyboard, so
// Space, T and Ctrl+Z always reach the editor.
void noKeyboardFocus (juce::Component& c)
{
    for (auto* child : c.getChildren())
    {
        if (dynamic_cast<juce::Button*> (child) != nullptr || dynamic_cast<juce::ComboBox*> (child) != nullptr
            || dynamic_cast<juce::Slider*> (child) != nullptr)
            child->setWantsKeyboardFocus (false);
        noKeyboardFocus (*child);
    }
}

juce::String kindWord (Mode m) { return m == Mode::Beat ? "beat" : m == Mode::Chord ? "chord" : "melody"; }
}

Vox2MidiEditor::Vox2MidiEditor (Vox2MidiProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      tempoBar (p),
      takeView (p),
      mGate      (p.apvts, ParamIDs::mGate,      "GATE",       "Input level needed before anything plays"),
      mConf      (p.apvts, ParamIDs::mConf,      "CONFIDENCE", "How clearly pitched the sound must be. Raise it if breaths or consonants trigger notes"),
      mStability (p.apvts, ParamIDs::mStability, "STABILITY",  "How long a pitch must hold before it triggers. Higher = fewer glitches, more latency"),
      mRelease   (p.apvts, ParamIDs::mRelease,   "RELEASE",    "How long the voice can drop out before the note ends"),
      mOctave    (p.apvts, ParamIDs::mOctave,    "OCTAVE",     "Shift the output up or down in octaves"),
      mBendRange (p.apvts, ParamIDs::mBendRange, "BEND RANGE", "Pitch-bend range in semitones. Set your synth to the same value"),
      cGate      (p.apvts, ParamIDs::cGate,      "GATE",       "Input level needed before chords are detected"),
      cMatch     (p.apvts, ParamIDs::cMatch,     "MATCH",      "How closely the notes must fit a chord. Lower it if real chords are missed; raise it if odd chords show up"),
      cStability (p.apvts, ParamIDs::cStability, "STABILITY",  "How long a chord must hold before it plays. Higher = fewer flickers between chords, more latency"),
      cRelease   (p.apvts, ParamIDs::cRelease,   "RELEASE",    "How long the chord can fade or drop out before its notes end"),
      cOctave    (p.apvts, ParamIDs::cOctave,    "OCTAVE",     "Shift the chords up or down in octaves"),
      sequencer (p),
      bGate      (p.apvts, ParamIDs::bGate,      "GATE",       "Hits quieter than this are ignored"),
      bSens      (p.apvts, ParamIDs::bSens,      "SENSITIVITY","Higher catches softer hits; lower ignores ghost notes"),
      bRetrigger (p.apvts, ParamIDs::bRetrigger, "RETRIGGER",  "Minimum time between two hits. Raise it if one sound gives two hits"),
      bLength    (p.apvts, ParamIDs::bLength,    "NOTE LENGTH","How long each drum note is held (most drum samplers ignore it)"),
      velocityKnob      (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      velocityKnobChord (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      velocityKnobBeat  (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      clipView (p)
{
    setLookAndFeel (&lnf);
    setWantsKeyboardFocus (true);

    // Header -------------------------------------------------------------
    for (auto* b : { &melodyButton, &chordButton, &beatButton })
    {
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    melodyButton.onClick = [this] { proc.setMode (Mode::Melody); updateMode(); };
    chordButton.onClick  = [this] { proc.setMode (Mode::Chord);  updateMode(); };
    beatButton.onClick   = [this] { proc.setMode (Mode::Beat);   updateMode(); };
    melodyButton.setTooltip ("Sing or hum a melody: one note at a time");
    chordButton.setTooltip ("Play chords: guitar, keys or several voices");
    beatButton.setTooltip ("Beatbox: kick, snare, hi-hat and your own sounds");

    for (auto* s : { &melodyChannel, &chordChannel, &beatChannel })
    {
        s->setSliderStyle (juce::Slider::IncDecButtons);
        s->setTextBoxStyle (juce::Slider::TextBoxLeft, false, 44, 22);
        s->setTooltip ("MIDI channel for this mode");
        addChildComponent (s);
    }
    melodyChannelAtt = std::make_unique<SliderAttachment> (p.apvts, ParamIDs::channel, melodyChannel);
    chordChannelAtt  = std::make_unique<SliderAttachment> (p.apvts, ParamIDs::cChannel, chordChannel);
    beatChannelAtt   = std::make_unique<SliderAttachment> (p.apvts, ParamIDs::bChannel, beatChannel);

    channelLabel.setText ("MIDI CH", juce::dontSendNotification);
    channelLabel.setFont (theme::font (12.0f, true));
    channelLabel.setColour (juce::Label::textColourId, theme::dim);
    addAndMakeVisible (channelLabel);

    passThrough.setTooltip ("Let the input audio through to the output");
    addAndMakeVisible (passThrough);
    passThroughAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::passThrough, passThrough);

    // Tempo strip + take tools ---------------------------------------------
    tempoBar.onStatus = [this] (const juce::String& s) { setStatus (s); };
    addAndMakeVisible (tempoBar);

    undoButton.setTooltip ("Undo the last edit of this take (Ctrl+Z)");
    undoButton.onClick = [this] { undo(); };
    redoButton.setTooltip ("Redo (Ctrl+Y)");
    redoButton.onClick = [this] { redo(); };
    snapButton.setTooltip ("Snap the view: to the selected notes, or to the whole bars in view");
    snapButton.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, "Snap to selection", takeView.numSelected() > 0);
        m.addItem (2, "Snap to whole bars");
        juce::Component::SafePointer<Vox2MidiEditor> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&snapButton),
                         [safe] (int r)
                         {
                             if (safe == nullptr) return;
                             if (r == 1) safe->takeView.snapToSelection();
                             if (r == 2) safe->takeView.snapToVisible();
                         });
    };
    cropButton.setTooltip ("Crop the take to the whole bars in view. Recording goes on right after it.");
    cropButton.onClick = [this] { setStatus (takeView.cropToVisible()); updateTakeTools(); };
    clearTakeButton.setTooltip ("Clear this mode's take (Ctrl+Z brings it back)");
    clearTakeButton.onClick = [this] { clearTake(); };
    saveTakeButton.setTooltip ("Save the selected notes (or the whole take) as a .mid file");
    saveTakeButton.onClick = [this] { saveFile (takeView.exportMidi()); };
    for (juce::Component* c : { (juce::Component*) &undoButton, (juce::Component*) &redoButton, (juce::Component*) &snapButton,
                                (juce::Component*) &cropButton, (juce::Component*) &clearTakeButton, (juce::Component*) &saveTakeButton })
        addAndMakeVisible (c);

    takeLimitBox.addItemList (Vox2MidiProcessor::takeLimitNames(), 1);
    takeLimitBox.setTooltip ("Longest take. When a take gets this long it's saved as .mid in Documents\\Vox2Midi\\Takes\n"
                             "and a new one starts. With Quantize on, the cut falls on the closest beat.");
    takeLimitAtt = std::make_unique<ComboAttachment> (p.apvts, ParamIDs::takeLimit, takeLimitBox);
    addAndMakeVisible (takeLimitBox);
    shownAutoSaves = proc.getAutoSaveCount();

    takeTile.makeFile = [this] { return takeView.exportMidi(); };
    takeTile.setTooltip ("Drag into your DAW: the selected notes, or the whole take when nothing is selected");
    addAndMakeVisible (takeTile);

    takeView.onSelectionChanged = [this] { updateTakeTools(); };
    takeView.onStatus = [this] (const juce::String& s) { setStatus (s); };
    addAndMakeVisible (takeView);

    // Melody settings --------------------------------------------------------
    for (auto* k : { &mGate, &mConf, &mStability, &mRelease, &mOctave, &mBendRange, &velocityKnob })
        addChildComponent (k);

    bendToggle.setTooltip ("Send pitch bend so the synth follows slides and vibrato (also kept in the take)");
    addChildComponent (bendToggle);
    bendAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::mBend, bendToggle);

    monoToggle.setTooltip ("On: one note at a time, each ends before the next starts.\n"
                           "Off: each new note starts just before the last one ends (legato),\n"
                           "so a synth set to legato or portamento glides between them.");
    addChildComponent (monoToggle);
    monoAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::mMono, monoToggle);

    addChildComponent (dynVelToggle);
    dynVelAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggle);

    // Chord settings ---------------------------------------------------------
    for (auto* k : { &cGate, &cMatch, &cStability, &cRelease, &cOctave, &velocityKnobChord })
        addChildComponent (k);
    addChildComponent (dynVelToggleChord);
    dynVelAttChord = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggleChord);

    listenButton.setClickingTogglesState (false);
    listenButton.setTooltip ("Teach Vox2Midi your instrument: play single notes, one at a time, about half\n"
                             "a second each. It learns how its overtones sound, so it can tell them apart\n"
                             "from real chord notes. The last 5 notes are kept. Click again to stop.");
    listenButton.onClick = [this]
    {
        const bool on = ! proc.chordListen.load();
        proc.chordListen.store (on);
        listenButton.setToggleState (on, juce::dontSendNotification);
        listenButton.setButtonText (on ? "Stop" : "Listen");
        setStatus (on ? "Listening: play single notes, one at a time (about half a second each)"
                      : "Listen off: chords use what was learned");
    };
    forgetButton.setTooltip ("Forget the notes Listen learned");
    forgetButton.onClick = [this] { proc.clearChordTimbre(); shownLearned = -1; setStatus ("Forgot the learned notes"); };
    listenLabel.setFont (theme::font (12.0f));
    listenLabel.setColour (juce::Label::textColourId, theme::dim);
    listenLabel.setJustificationType (juce::Justification::topLeft);
    for (juce::Component* c : { (juce::Component*) &listenButton, (juce::Component*) &forgetButton, (juce::Component*) &listenLabel })
        addChildComponent (c);

    chordHint.setText ("Play chords on guitar or keys, or sing them with several voices. The notes you play "
                       "come out as MIDI, with the chord's name on top of the take. One voice alone is a melody: "
                       "use Melody mode for that.",
                       juce::dontSendNotification);
    chordHint.setFont (theme::font (12.0f));
    chordHint.setColour (juce::Label::textColourId, theme::dim);
    chordHint.setJustificationType (juce::Justification::topLeft);
    addChildComponent (chordHint);

    // Beat page ------------------------------------------------------------
    for (int i = 0; i < kNumDrumSlots; ++i)
    {
        auto pad = std::make_unique<DrumPad> (i, p);
        pad->onTrain = [this] (int slot, bool start)
        {
            proc.trainSlot.store (start ? slot : -1);
            setStatus (start ? "Training " + proc.getPadName (slot) + ": make the sound 5-10 times, then click Stop"
                             : "Training saved");
        };
        pad->onClear = [this] (int slot)
        {
            proc.clearTraining (slot);
            setStatus ("Cleared " + proc.getPadName (slot) + " examples");
        };
        pad->onAny = [this] (int slot, bool on)
        {
            if (auto* prm = proc.apvts.getParameter (ParamIDs::anyPad))
            {
                prm->beginChangeGesture();
                prm->setValueNotifyingHost (prm->convertTo0to1 ((float) (on ? slot + 1 : 0)));
                prm->endChangeGesture();
            }
            setStatus (on ? "Any sound now plays " + proc.getPadName (slot) + "; the other pads stop listening (their loop notes still play)"
                          : juce::String ("Any is off: every pad listens again"));
        };
        pad->onStatus = [this] (const juce::String& s) { setStatus (s); };
        addChildComponent (*pad);
        pads.push_back (std::move (pad));
    }
    prevSetButton.framed = nextSetButton.framed = false;
    prevSetButton.onClick = [this] { proc.setPadSet ((proc.getPadSet() + 3) % 4); updatePadSet(); };
    nextSetButton.onClick = [this] { proc.setPadSet ((proc.getPadSet() + 1) % 4); updatePadSet(); };
    addChildComponent (prevSetButton);
    addChildComponent (nextSetButton);

    sequencer.onStatus = [this] (const juce::String& s) { setStatus (s); };
    addChildComponent (sequencer);

    for (auto* k : { &bGate, &bSens, &bRetrigger, &bLength, &velocityKnobBeat })
        addChildComponent (k);

    clearAllButton.onClick = [this]
    {
        proc.trainSlot.store (-1);
        proc.clearTraining (-1);
        setStatus ("All training cleared, using built-in detection");
    };
    addChildComponent (clearAllButton);

    beatHint.setText ("Works out of the box for kick / snare / hi-hat. For your own sounds, click Train on a pad, "
                      "make the sound 5-10 times and click Stop. Train at least two pads to switch to your sounds. "
                      "The arrows beside the pads show the other sets (16 pads); click a pad's name to rename it.",
                      juce::dontSendNotification);
    beatHint.setFont (theme::font (12.0f));
    beatHint.setColour (juce::Label::textColourId, theme::dim);
    beatHint.setJustificationType (juce::Justification::topLeft);
    addChildComponent (beatHint);

    addChildComponent (dynVelToggleBeat);
    dynVelAttBeat = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggleBeat);

    // Footer: audio file -> MIDI ---------------------------------------------
    loadButton.setTooltip ("Load an audio file to turn into MIDI (you can listen to files before loading them)");
    loadButton.onClick = [this] { loadAudio(); };
    convertButton.onClick = [this] { convert(); };
    convertButton.setEnabled (false);
    convertButton.setTooltip ("Turn the loaded audio (the part between the handles) into MIDI with the current mode\n"
                              "and settings. The notes are added to the take, where you can edit them.");
    saveButton.onClick = [this] { saveFile (convertedFile); };
    saveButton.setEnabled (false);

    clipView.onReplace = [this] { loadAudio(); };
    clipView.onClear = [this]
    {
        clipView.clear();
        clipView.setVisible (false);
        loadButton.setVisible (true);
        convertButton.setEnabled (false);
        setStatus ("Audio cleared");
    };
    clipView.onStatus = [this] (const juce::String& s) { setStatus (s); };
    addChildComponent (clipView);

    dragTile.makeFile = [this] { return convertedFile; };
    dragTile.setText ("The converted MIDI shows up here", {}, false);

    statusLabel.setFont (theme::font (12.0f));
    statusLabel.setColour (juce::Label::textColourId, theme::dim);

    headAudio.setText ("AUDIO FILE TO MIDI", juce::dontSendNotification);
    headAudio.setFont (theme::font (11.0f, true));
    headAudio.setColour (juce::Label::textColourId, theme::dim);
    headAudio.setBorderSize ({});
    addAndMakeVisible (headAudio);

    for (juce::Component* c : { (juce::Component*) &loadButton, (juce::Component*) &convertButton, (juce::Component*) &saveButton,
                                (juce::Component*) &statusLabel, (juce::Component*) &dragTile })
        addAndMakeVisible (c);

    if (proc.hasVirtualMidiOut())
        setStatus ("MIDI also goes to \"Vox2Midi Out\": pick it as the MIDI input in other apps");
   #if JUCE_WINDOWS
    else if (juce::PluginHostType::getPluginLoadedAs() == juce::AudioProcessor::wrapperType_Standalone)
        setStatus ("To send MIDI to other apps, install loopMIDI (free) and restart Vox2Midi");
   #endif
    else
        setStatus ("Ready. Space = play / stop, T = tap tempo, Ctrl+Z = undo");

    noKeyboardFocus (*this);

    // Resizable from the default size upwards. The corner handle covers hosts
    // that can't resize plugin windows themselves; the size is saved in the state.
    setResizable (true, true);
    setResizeLimits (kMinWidth, kMinHeight, kMaxWidth, kMaxHeight);
    setSize (juce::jlimit (kMinWidth, kMaxWidth, (int) proc.apvts.state.getProperty (kWidthProp, kMinWidth)),
             juce::jlimit (kMinHeight, kMaxHeight, (int) proc.apvts.state.getProperty (kHeightProp, kMinHeight)));
    updateMode();
    updateTakeTools();
    startTimerHz (30);
}

Vox2MidiEditor::~Vox2MidiEditor()
{
    stopTimer();
    proc.trainSlot.store (-1);
    proc.chordListen.store (false);
    proc.stopPreview();
    setLookAndFeel (nullptr);
}

void Vox2MidiEditor::parentHierarchyChanged()
{
    if (isShowing())
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<Vox2MidiEditor> (this)]
        {
            if (safe != nullptr && safe->isShowing() && ! safe->hasKeyboardFocus (true))
                safe->grabKeyboardFocus();
        });
}

void Vox2MidiEditor::mouseDown (const juce::MouseEvent&)
{
    grabKeyboardFocus();
}

bool Vox2MidiEditor::keyPressed (const juce::KeyPress& k)
{
    const auto mods = k.getModifiers();
    if (k.getKeyCode() == juce::KeyPress::spaceKey && ! mods.isAnyModifierKeyDown())
    {
        toggleTransport();
        return true;
    }
    if ((k.getTextCharacter() == 't' || k.getTextCharacter() == 'T') && ! mods.isCommandDown() && ! mods.isAltDown())
    {
        tempoBar.tap();
        return true;
    }
    if (mods.isCommandDown() && (k.getKeyCode() == 'Z' || k.getKeyCode() == 'z'))
    {
        if (mods.isShiftDown()) redo(); else undo();
        return true;
    }
    if (mods.isCommandDown() && (k.getKeyCode() == 'Y' || k.getKeyCode() == 'y'))
    {
        redo();
        return true;
    }
    return false;
}

void Vox2MidiEditor::toggleTransport()
{
    if (proc.isHostControlled())
    {
        setStatus ("The DAW is in charge: the clock runs while the DAW plays");
        return;
    }
    proc.setRunning (! proc.isRunning());
}

void Vox2MidiEditor::undo()
{
    if (takeView.undo()) setStatus ("Undone");
    else setStatus ("Nothing to undo in the " + kindWord (shownMode) + " take");
    updateTakeTools();
}

void Vox2MidiEditor::redo()
{
    if (takeView.redo()) setStatus ("Redone");
    else setStatus ("Nothing to redo");
    updateTakeTools();
}

void Vox2MidiEditor::setStatus (const juce::String& s, bool error)
{
    statusLabel.setText (s, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, error ? theme::rec : theme::dim);
}

void Vox2MidiEditor::updatePadSet()
{
    const int set = proc.getPadSet();
    const bool isBeat = shownMode == Mode::Beat;
    for (auto& pad : pads)
        pad->setVisible (isBeat && pad->getSlot() / kPadsPerSet == set);
    prevSetButton.setTooltip ("Pads " + juce::String (((set + 3) % 4) * 4 + 1) + "-" + juce::String (((set + 3) % 4) * 4 + 4));
    nextSetButton.setTooltip ("Pads " + juce::String (((set + 1) % 4) * 4 + 1) + "-" + juce::String (((set + 1) % 4) * 4 + 4));
    resized();
    repaint();
}

void Vox2MidiEditor::updateMode()
{
    shownMode = proc.getMode();
    const bool isMelody = shownMode == Mode::Melody, isChord = shownMode == Mode::Chord, isBeat = shownMode == Mode::Beat;
    const auto accent = isMelody ? theme::melody : isChord ? theme::chord : theme::beat;
    lnf.setAccent (accent);

    melodyButton.setToggleState (isMelody, juce::dontSendNotification);
    chordButton.setToggleState (isChord, juce::dontSendNotification);
    beatButton.setToggleState (isBeat, juce::dontSendNotification);
    melodyChannel.setVisible (isMelody);
    chordChannel.setVisible (isChord);
    beatChannel.setVisible (isBeat);

    for (juce::Component* c : { (juce::Component*) &mGate, (juce::Component*) &mConf, (juce::Component*) &mStability,
                                (juce::Component*) &mRelease, (juce::Component*) &mOctave, (juce::Component*) &mBendRange,
                                (juce::Component*) &bendToggle, (juce::Component*) &monoToggle, (juce::Component*) &dynVelToggle,
                                (juce::Component*) &velocityKnob })
        c->setVisible (isMelody);

    for (juce::Component* c : { (juce::Component*) &cGate, (juce::Component*) &cMatch, (juce::Component*) &cStability,
                                (juce::Component*) &cRelease, (juce::Component*) &cOctave, (juce::Component*) &velocityKnobChord,
                                (juce::Component*) &dynVelToggleChord, (juce::Component*) &chordHint, (juce::Component*) &listenButton,
                                (juce::Component*) &forgetButton, (juce::Component*) &listenLabel })
        c->setVisible (isChord);
    if (! isChord && proc.chordListen.load())
    {
        proc.chordListen.store (false);
        listenButton.setToggleState (false, juce::dontSendNotification);
        listenButton.setButtonText ("Listen");
    }

    prevSetButton.setVisible (isBeat);
    nextSetButton.setVisible (isBeat);
    sequencer.setVisible (isBeat);
    sequencer.setAccent (accent);
    for (juce::Component* c : { (juce::Component*) &bGate, (juce::Component*) &bSens, (juce::Component*) &bRetrigger,
                                (juce::Component*) &bLength, (juce::Component*) &clearAllButton, (juce::Component*) &beatHint,
                                (juce::Component*) &dynVelToggleBeat, (juce::Component*) &velocityKnobBeat })
        c->setVisible (isBeat);

    for (auto* k : { &mGate, &mConf, &mStability, &mRelease, &mOctave, &mBendRange, &velocityKnob,
                     &cGate, &cMatch, &cStability, &cRelease, &cOctave, &velocityKnobChord,
                     &bGate, &bSens, &bRetrigger, &bLength, &velocityKnobBeat })
        k->setAccent (accent);

    takeView.setKind ((NoteKind) (int) shownMode);
    takeView.setAccent (accent);
    tempoBar.setAccent (accent);
    takeTile.setAccent (accent);
    dragTile.setAccent (accent);
    clipView.setAccent (accent);
    convertButton.setButtonText (isMelody ? "Convert melody" : isChord ? "Convert chords" : "Convert beat");

    if (isBeat)
        for (int i = 0; i < kNumDrumSlots; ++i)
            seenHits[(size_t) i] = proc.getBeatEngine().hitCounter[(size_t) i].load();
    else
        proc.trainSlot.store (-1);

    shownTakeCount = -1;
    updatePadSet();
    updateTakeTools();
    resized();
    repaint();
    sendLookAndFeelChange();
}

void Vox2MidiEditor::updateTakeTools()
{
    const auto kind = (NoteKind) (int) shownMode;
    undoButton.setEnabled (proc.getTake().canUndo (kind));
    redoButton.setEnabled (proc.getTake().canRedo (kind));

    const int count = takeView.numNotes(), selected = takeView.numSelected();
    if (count == shownTakeCount && selected == shownTakeSelected)
        return;
    shownTakeCount = count;
    shownTakeSelected = selected;

    const juce::String what = shownMode == Mode::Beat ? "hit" : "note";
    auto plural = [&] (int n) { return juce::String (n) + " " + what + (n == 1 ? "" : "s"); };

    if (count == 0)
        takeTile.setText ("Nothing played yet", {}, false);
    else if (selected > 0)
        takeTile.setText ("Drag " + plural (selected) + " out", "selected (Esc: all)", true);
    else
        takeTile.setText ("Drag the take out", plural (count), true);

    clearTakeButton.setEnabled (count > 0);
    cropButton.setEnabled (count > 0);
    saveTakeButton.setEnabled (count > 0);
}

void Vox2MidiEditor::timerCallback()
{
    if (proc.getMode() != shownMode)
        updateMode();

    proc.drainTake();
    tempoBar.refresh();
    clipView.tick();

    if (shownMode == Mode::Melody)
    {
        auto& m = proc.getMelodyEngine();
        const int note = m.currentNote.load();
        takeView.update (m.currentPitch.load(), m.levelDb.load(), proc.getMelodySettings().gateDb,
                         note >= 0 ? juce::MidiMessage::getMidiNoteName (note, true, true, 4) : juce::String());
    }
    else if (shownMode == Mode::Chord)
    {
        auto& c = proc.getChordEngine();
        const bool listening = proc.chordListen.load();
        const int heard = c.listenHeard.load();
        takeView.update (-1.0f, c.levelDb.load(), proc.getChordSettings().gateDb,
                         listening ? (heard >= 0 ? juce::MidiMessage::getMidiNoteName (heard, true, true, 3) : juce::String())
                                   : chords::name (c.currentChord.load(), c.currentBass.load()));

        const int learned = c.learnedCount.load();
        if (learned != shownLearned)
        {
            const bool fresh = shownLearned >= 0 && learned > shownLearned;
            shownLearned = learned;
            const auto t = proc.copyChordTimbre();
            juce::StringArray names;
            for (int e = 0; e < t.count; ++e)
                names.add (juce::MidiMessage::getMidiNoteName (t.notes[(size_t) ((t.next - t.count + e + 10) % ChordTimbreData::kMaxExamples)], true, true, 3));
            listenLabel.setText (t.count == 0 ? juce::String ("Nothing learned yet: chords use a general guess of how overtones sound.")
                                              : "Learned from " + juce::String (t.count) + " of 5 notes: " + names.joinIntoString (" "),
                                 juce::dontSendNotification);
            forgetButton.setEnabled (t.count > 0);
            if (fresh && t.count > 0)
                setStatus ("Learned " + names[names.size() - 1] + " (" + juce::String (t.count) + " of 5). Play the next note, or click Stop.");
        }
    }
    else
    {
        auto& b = proc.getBeatEngine();
        takeView.update (-1.0f, b.levelDb.load(), proc.getBeatSettings().gateDb, {});

        const auto model = proc.copyDrumModel();
        const int training = proc.trainSlot.load();
        const int anySlot = proc.getBeatSettings().anySlot;
        for (int i = 0; i < kNumDrumSlots; ++i)
        {
            auto& pad = *pads[(size_t) i];
            const int hits = b.hitCounter[(size_t) i].load();
            if (hits != seenHits[(size_t) i])
            {
                seenHits[(size_t) i] = hits;
                pad.flash (1.0f);
            }
            if (! pad.isVisible()) continue;
            pad.tick();
            pad.setExampleCount (model.count[(size_t) i]);
            pad.setTraining (training == i);
            pad.setAnyPad (anySlot);
        }
        sequencer.refresh();
        clearAllButton.setEnabled (model.numTrainedSlots() > 0);
    }

    if (proc.getAutoSaveCount() != shownAutoSaves)
    {
        shownAutoSaves = proc.getAutoSaveCount();
        setStatus (proc.getAutoSaveMessage());
    }

    if (proc.getTake().getVersion() != shownTakeVersion)
    {
        shownTakeVersion = proc.getTake().getVersion();
        shownTakeCount = -1;
    }
    updateTakeTools();

    if (converting && convertProgress != nullptr)
        setStatus ("Converting... " + juce::String ((int) (convertProgress->load() * 100.0f)) + "%");
}

// ---------------------------------------------------------------------------
// Actions
// ---------------------------------------------------------------------------
void Vox2MidiEditor::clearTake()
{
    const int count = takeView.numNotes();
    if (count == 0)
        return;
    const auto kind = (NoteKind) (int) shownMode;
    proc.getTake().checkpoint (kind);
    proc.getTake().clear (kind);
    takeView.clearTrace();
    updateTakeTools();
    takeView.repaint();
    setStatus ("The " + kindWord (shownMode) + " take is cleared (" + juce::String (count) + (shownMode == Mode::Beat ? " hits" : " notes")
               + "). Ctrl+Z brings it back.");
}

void Vox2MidiEditor::loadAudio()
{
    filePreview = std::make_unique<AudioFilePreview> (proc);
    chooser = std::make_unique<juce::FileChooser> ("Choose an audio file to convert", juce::File(), supportedAudioWildcard(), false);
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              proc.stopPreview();
                              const auto f = fc.getResult();
                              if (! f.existsAsFile())
                                  return;
                              double rate = 44100.0;
                              auto buf = readAudioFile (f, rate);
                              if (buf == nullptr)
                              {
                                  setStatus ("Couldn't open " + f.getFileName(), true);
                                  return;
                              }
                              clipView.setAudio (f, buf, rate);
                              clipView.setVisible (true);
                              loadButton.setVisible (false);
                              convertButton.setEnabled (true);
                              resized();
                              setStatus ("Loaded. Click the waveform to listen, drag its ends to trim, then Convert.");
                          },
                          filePreview.get());
}

void Vox2MidiEditor::convert()
{
    if (converting || ! clipView.hasAudio())
        return;

    ConversionRequest req;
    req.audioFile = clipView.getFile();
    req.audio = clipView.getAudio();
    req.audioRate = clipView.getRate();
    req.from = clipView.getFrom();
    req.to = clipView.getTo();
    req.gain = clipView.getGain();
    req.kind = (NoteKind) (int) proc.getMode();
    req.melody = proc.getMelodySettings();
    req.chord = proc.getChordSettings();
    req.beat = proc.getBeatSettings();
    req.beat.anySlot = -1;
    req.drumModel = proc.copyDrumModel();
    req.chordTimbre = proc.copyChordTimbre();
    req.bpm = proc.getBpm();

    converting = true;
    convertButton.setEnabled (false);
    convertProgress = std::make_shared<std::atomic<float>> (0.0f);

    juce::Thread::launch ([req, progress = convertProgress, safe = juce::Component::SafePointer<Vox2MidiEditor> (this)]
    {
        auto result = std::make_shared<ConversionResult> (convertAudioFile (req, progress.get()));
        juce::MessageManager::callAsync ([result, safe, kind = req.kind]
        {
            if (safe == nullptr)
                return;
            auto& ed = *safe;
            ed.converting = false;
            ed.convertButton.setEnabled (true);
            if (! result->ok)
            {
                ed.setStatus (result->message, true);
                return;
            }
            ed.convertedFile = result->midiFile;
            ed.dragTile.setText ("Drag the converted MIDI out", result->midiFile.getFileName(), true);
            ed.saveButton.setEnabled (true);

            // Into the take, after everything else (on a bar line), so it can be edited.
            auto& take = ed.proc.getTake();
            double last = ed.proc.getResumeBeat();
            for (auto& n : take.notes())
                if (n.kind == kind) last = std::max (last, n.isHeld() ? n.start : n.end);
            const double at = std::ceil (last / 4.0 - 1.0e-9) * 4.0;
            double length = 0.0;
            auto notes = result->notes;
            for (auto& n : notes) { n.start += at; n.end += at; n.selected = false; length = std::max (length, n.end - at); }
            auto marks = result->marks;
            for (auto& m : marks) m.beat += at;
            auto bends = result->bends;
            for (auto& b : bends) b.beat += at;
            take.checkpoint (kind);
            take.insert (notes, marks, bends);
            if (ed.shownMode == (Mode) (int) kind)
                ed.takeView.showRange (at, at + std::max (4.0, std::ceil (length / 4.0) * 4.0));
            ed.updateTakeTools();
            ed.setStatus (result->message + ", added to the take (bar " + juce::String ((int) (at / 4.0) + 1) + "). Ctrl+Z takes it out again.");
        });
    });
}

void Vox2MidiEditor::saveFile (const juce::File& src)
{
    if (! src.existsAsFile())
    {
        setStatus ("Nothing to save yet", true);
        return;
    }

    chooser = std::make_unique<juce::FileChooser> ("Save MIDI file",
                                                   juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile (src.getFileName()),
                                                   "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                          [this, src] (const juce::FileChooser& fc)
                          {
                              auto dest = fc.getResult();
                              if (dest == juce::File())
                                  return;
                              dest = dest.withFileExtension (".mid");
                              if (src.copyFileTo (dest)) setStatus ("Saved " + dest.getFullPathName());
                              else                       setStatus ("Couldn't save to " + dest.getFullPathName(), true);
                          });
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------
namespace
{
constexpr int kHeaderH = 64, kStripH = 46, kFooterH = 150;
}

void Vox2MidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    const auto accent = lnf.getAccent();

    auto r = getLocalBounds();
    auto header = r.removeFromTop (kHeaderH).reduced (20, 0);
    juce::AttributedString logo;
    logo.append ("VOX", theme::font (22.0f, true), theme::text);
    logo.append ("2MIDI", theme::font (22.0f, true), accent);
    logo.setJustification (juce::Justification::centredLeft);
    logo.draw (g, header.toFloat());

    auto strip = r.removeFromTop (kStripH).reduced (16, 0).withTrimmedBottom (6);
    auto body = r.reduced (16, 0);
    auto footer = body.removeFromBottom (kFooterH).reduced (0, 10);
    auto side = body.removeFromRight (sidePanelWidth()).withTrimmedLeft (12);

    g.setColour (theme::panel);
    g.fillRoundedRectangle (strip.toFloat(), 10.0f);
    g.fillRoundedRectangle (side.toFloat(), 10.0f);
    g.fillRoundedRectangle (footer.toFloat(), 10.0f);

    g.setColour (theme::dim);
    g.setFont (theme::font (11.0f, true));
    g.drawText (shownMode == Mode::Melody ? "MELODY SETTINGS" : shownMode == Mode::Chord ? "CHORD SETTINGS" : "BEAT SETTINGS",
                side.reduced (16, 10).removeFromTop (16), juce::Justification::centredLeft);

    // A divider between the tempo and the take's tools
    g.setColour (theme::line);
    g.fillRect (undoButton.getX() - 8, strip.getY() + 10, 1, strip.getHeight() - 20);

    // Which pad set is shown
    if (shownMode == Mode::Beat && ! padArea.isEmpty())
    {
        const int set = proc.getPadSet();
        for (int i = 0; i < 4; ++i)
        {
            const float cx = (float) padArea.getCentreX() + ((float) i - 1.5f) * 10.0f;
            g.setColour (i == set ? accent : theme::line.brighter (0.2f));
            g.fillEllipse (cx - 2.5f, (float) padArea.getBottom() + 3.0f, 5.0f, 5.0f);
        }
    }
}

int Vox2MidiEditor::sidePanelWidth() const
{
    return juce::jlimit (300, 400, getWidth() / 3);
}

void Vox2MidiEditor::resized()
{
    proc.apvts.state.setProperty (kWidthProp, getWidth(), nullptr);
    proc.apvts.state.setProperty (kHeightProp, getHeight(), nullptr);

    auto r = getLocalBounds();

    // Header
    auto header = r.removeFromTop (kHeaderH).reduced (20, 14);
    header.removeFromLeft (140);
    melodyButton.setBounds (header.removeFromLeft (100));
    header.removeFromLeft (6);
    chordButton.setBounds (header.removeFromLeft (100));
    header.removeFromLeft (6);
    beatButton.setBounds (header.removeFromLeft (100));

    passThrough.setBounds (header.removeFromRight (140));
    header.removeFromRight (16);
    auto ch = header.removeFromRight (110);
    melodyChannel.setBounds (ch);
    chordChannel.setBounds (ch);
    beatChannel.setBounds (ch);
    channelLabel.setBounds (header.removeFromRight (60));

    // Tempo strip: tempo on the left, the take's tools on the right
    auto strip = r.removeFromTop (kStripH).reduced (16, 0).withTrimmedBottom (6).reduced (14, 5);
    auto tools = strip.removeFromRight (juce::jlimit (420, 620, strip.getWidth() - 500));
    takeLimitBox.setBounds (tools.removeFromRight (74).reduced (0, 2));
    tools.removeFromRight (6);
    saveTakeButton.setBounds (tools.removeFromRight (66));
    tools.removeFromRight (6);
    auto place = [&tools] (juce::Component& c, int w) { c.setBounds (tools.removeFromLeft (w)); tools.removeFromLeft (4); };
    place (undoButton, 30);
    place (redoButton, 30);
    place (snapButton, 54);
    place (cropButton, 50);
    place (clearTakeButton, 52);
    tools.removeFromLeft (2);
    takeTile.setBounds (tools);
    tempoBar.setBounds (strip.withWidth (std::min (strip.getWidth(), 500)));

    auto body = r.reduced (16, 0);
    auto footer = body.removeFromBottom (kFooterH).reduced (0, 10);
    auto side = body.removeFromRight (sidePanelWidth()).withTrimmedLeft (12);
    auto main = body;

    // ---- Main area
    padArea = {};
    if (shownMode == Mode::Beat)
    {
        auto area = main;
        const int gap = 10;
        auto pads4 = area.removeFromTop (juce::jlimit (170, 300, area.getHeight() * 38 / 100));
        area.removeFromTop (gap + 4);
        sequencer.setBounds (area.removeFromTop (juce::jlimit (130, 240, area.getHeight() * 45 / 100)));
        area.removeFromTop (gap);
        takeView.setBounds (area);

        // Set arrows on the sides, between the upper and lower pads
        auto left = pads4.removeFromLeft (18), right = pads4.removeFromRight (18);
        prevSetButton.setBounds (left.withSizeKeepingCentre (18, 32));
        nextSetButton.setBounds (right.withSizeKeepingCentre (18, 32));
        padArea = pads4.reduced (2, 0);

        const int pw = (padArea.getWidth() - gap) / 2, ph = (padArea.getHeight() - gap) / 2;
        for (auto& pad : pads)
        {
            const int i = pad->getSlot() % kPadsPerSet;
            pad->setBounds (padArea.getX() + (i % 2) * (pw + gap), padArea.getY() + (i / 2) * (ph + gap), pw, ph);
        }
    }
    else
        takeView.setBounds (main);

    // ---- Side panel
    auto sm = side.reduced (16, 10);
    sm.removeFromTop (22);
    const int knobH = juce::jlimit (92, 140, (sm.getHeight() - 120) / 3);
    auto rowOf = [knobH] (juce::Rectangle<int>& area, std::initializer_list<juce::Component*> comps)
    {
        auto line = area.removeFromTop (knobH);
        const int w = line.getWidth() / (int) comps.size();
        for (auto* c : comps) c->setBounds (line.removeFromLeft (w));
        area.removeFromTop (4);
    };

    {   // Melody
        auto a = sm;
        rowOf (a, { &mGate, &mConf, &mStability });
        rowOf (a, { &mRelease, &mOctave, &velocityKnob });
        a.removeFromTop (6);
        auto toggles = a.removeFromTop (knobH);
        auto tcol = toggles.removeFromLeft (toggles.getWidth() * 2 / 3);
        dynVelToggle.setBounds (tcol.removeFromTop (26));
        tcol.removeFromTop (4);
        monoToggle.setBounds (tcol.removeFromTop (26));
        tcol.removeFromTop (4);
        bendToggle.setBounds (tcol.removeFromTop (26));
        mBendRange.setBounds (toggles);
    }
    {   // Chord
        auto a = sm;
        rowOf (a, { &cGate, &cMatch, &cStability });
        rowOf (a, { &cRelease, &cOctave, &velocityKnobChord });
        a.removeFromTop (6);
        dynVelToggleChord.setBounds (a.removeFromTop (26));
        a.removeFromTop (10);
        auto lrow = a.removeFromTop (28);
        listenButton.setBounds (lrow.removeFromLeft (80));
        lrow.removeFromLeft (6);
        forgetButton.setBounds (lrow.removeFromLeft (70));
        a.removeFromTop (6);
        listenLabel.setBounds (a.removeFromTop (34));
        a.removeFromTop (6);
        chordHint.setBounds (a);
    }
    {   // Beat
        auto a = sm;
        rowOf (a, { &bGate, &bSens, &bRetrigger });
        rowOf (a, { &bLength, &velocityKnobBeat });
        dynVelToggleBeat.setBounds (a.removeFromTop (28));
        a.removeFromTop (10);
        clearAllButton.setBounds (a.removeFromTop (30));
        a.removeFromTop (10);
        beatHint.setBounds (a);
    }

    // ---- Footer: audio file -> MIDI
    auto f = footer.reduced (16, 8);
    statusLabel.setBounds (f.removeFromBottom (20).withTrimmedLeft (-4));
    f.removeFromBottom (2);
    headAudio.setBounds (f.removeFromTop (16));
    f.removeFromTop (2);

    // The waveform (or the Load button) in the bottom-left corner
    auto clipArea = f.removeFromLeft (juce::jlimit (260, 560, f.getWidth() * 45 / 100));
    clipView.setBounds (clipArea);
    loadButton.setBounds (clipArea.removeFromLeft (130).withSizeKeepingCentre (130, 36));
    f.removeFromLeft (12);
    auto row = f.withSizeKeepingCentre (f.getWidth(), 38);
    convertButton.setBounds (row.removeFromLeft (132));
    row.removeFromLeft (12);
    saveButton.setBounds (row.removeFromRight (96));
    row.removeFromRight (6);
    dragTile.setBounds (row);
}

} // namespace v2m
