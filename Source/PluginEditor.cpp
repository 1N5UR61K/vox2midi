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
// Editor
// ---------------------------------------------------------------------------
Vox2MidiEditor::Vox2MidiEditor (Vox2MidiProcessor& p)
    : AudioProcessorEditor (p), proc (p),
      tempoBar (p),
      takeView (p),
      sequencer (p),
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
      bGate      (p.apvts, ParamIDs::bGate,      "GATE",       "Hits quieter than this are ignored"),
      bSens      (p.apvts, ParamIDs::bSens,      "SENSITIVITY","Higher catches softer hits; lower ignores ghost notes"),
      bRetrigger (p.apvts, ParamIDs::bRetrigger, "RETRIGGER",  "Minimum time between two hits. Raise it if one sound gives two hits"),
      bLength    (p.apvts, ParamIDs::bLength,    "NOTE LENGTH","How long each drum note is held (most drum samplers ignore it)"),
      velocityKnob      (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      velocityKnobChord (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      velocityKnobBeat  (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off")
{
    setLookAndFeel (&lnf);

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

    clearTakeButton.setTooltip ("Clear this mode's take (asks first)");
    clearTakeButton.onClick = [this] { clearTake(); };
    addAndMakeVisible (clearTakeButton);

    saveTakeButton.setTooltip ("Save the selected notes (or the whole take) as a .mid file");
    saveTakeButton.onClick = [this] { saveFile (takeView.exportMidi()); };
    addAndMakeVisible (saveTakeButton);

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

    bendToggle.setTooltip ("Send pitch bend so the synth follows slides and vibrato");
    addChildComponent (bendToggle);
    bendAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::mBend, bendToggle);

    addChildComponent (dynVelToggle);
    dynVelAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggle);

    // Chord settings ---------------------------------------------------------
    for (auto* k : { &cGate, &cMatch, &cStability, &cRelease, &cOctave, &velocityKnobChord })
        addChildComponent (k);
    addChildComponent (dynVelToggleChord);
    dynVelAttChord = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggleChord);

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
        auto pad = std::make_unique<DrumPad> (i, p.apvts);
        pad->onTrain = [this] (int slot, bool start)
        {
            proc.trainSlot.store (start ? slot : -1);
            setStatus (start ? "Training " + juce::String (drumSlotName (slot)) + ": make the sound 5-10 times, then click Stop"
                             : "Training saved");
        };
        pad->onClear = [this] (int slot)
        {
            proc.clearTraining (slot);
            setStatus ("Cleared " + juce::String (drumSlotName (slot)) + " examples");
        };
        pad->onAny = [this] (int slot, bool on)
        {
            if (auto* prm = proc.apvts.getParameter (ParamIDs::anyPad))
            {
                prm->beginChangeGesture();
                prm->setValueNotifyingHost (prm->convertTo0to1 ((float) (on ? slot + 1 : 0)));
                prm->endChangeGesture();
            }
            setStatus (on ? "Any sound now plays " + juce::String (drumSlotName (slot)) + "; the other pads stop listening (their loop notes still play)"
                          : juce::String ("Any is off: every pad listens again"));
        };
        addChildComponent (*pad);
        pads.push_back (std::move (pad));
    }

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
                      "make the sound 5-10 times and click Stop. Train at least two pads to switch to your sounds.",
                      juce::dontSendNotification);
    beatHint.setFont (theme::font (12.0f));
    beatHint.setColour (juce::Label::textColourId, theme::dim);
    beatHint.setJustificationType (juce::Justification::topLeft);
    addChildComponent (beatHint);

    addChildComponent (dynVelToggleBeat);
    dynVelAttBeat = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggleBeat);

    // Footer: audio file -> MIDI ---------------------------------------------
    loadButton.onClick = [this] { loadAudio(); };
    convertButton.onClick = [this] { convert(); };
    convertButton.setEnabled (false);
    convertButton.setTooltip ("Turn the loaded file into MIDI with the current mode and settings");
    saveButton.onClick = [this] { saveFile (convertedFile); };
    saveButton.setEnabled (false);

    dragTile.makeFile = [this] { return convertedFile; };
    dragTile.setText ("The converted MIDI shows up here", {}, false);

    fileLabel.setText ("No audio file loaded", juce::dontSendNotification);
    fileLabel.setFont (theme::font (13.0f));
    fileLabel.setColour (juce::Label::textColourId, theme::dim);
    statusLabel.setFont (theme::font (12.0f));
    statusLabel.setColour (juce::Label::textColourId, theme::dim);

    headAudio.setText ("AUDIO FILE TO MIDI", juce::dontSendNotification);
    headAudio.setFont (theme::font (11.0f, true));
    headAudio.setColour (juce::Label::textColourId, theme::dim);
    headAudio.setBorderSize ({});
    addAndMakeVisible (headAudio);

    for (juce::Component* c : { (juce::Component*) &loadButton, (juce::Component*) &convertButton, (juce::Component*) &saveButton,
                                (juce::Component*) &fileLabel, (juce::Component*) &statusLabel, (juce::Component*) &dragTile })
        addAndMakeVisible (c);

    if (proc.hasVirtualMidiOut())
        setStatus ("MIDI also goes to \"Vox2Midi Out\": pick it as the MIDI input in other apps");
   #if JUCE_WINDOWS
    else if (juce::PluginHostType::getPluginLoadedAs() == juce::AudioProcessor::wrapperType_Standalone)
        setStatus ("To send MIDI to other apps, install loopMIDI (free) and restart Vox2Midi");
   #endif
    else
        setStatus ("Ready");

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
    setLookAndFeel (nullptr);
}

void Vox2MidiEditor::setStatus (const juce::String& s, bool error)
{
    statusLabel.setText (s, juce::dontSendNotification);
    statusLabel.setColour (juce::Label::textColourId, error ? theme::rec : theme::dim);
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
                                (juce::Component*) &bendToggle, (juce::Component*) &dynVelToggle, (juce::Component*) &velocityKnob })
        c->setVisible (isMelody);

    for (juce::Component* c : { (juce::Component*) &cGate, (juce::Component*) &cMatch, (juce::Component*) &cStability,
                                (juce::Component*) &cRelease, (juce::Component*) &cOctave, (juce::Component*) &velocityKnobChord,
                                (juce::Component*) &dynVelToggleChord, (juce::Component*) &chordHint })
        c->setVisible (isChord);

    for (auto& pad : pads) pad->setVisible (isBeat);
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
    convertButton.setButtonText (isMelody ? "Convert melody" : isChord ? "Convert chords" : "Convert beat");

    if (isBeat)
        for (int i = 0; i < kNumDrumSlots; ++i)
            seenHits[(size_t) i] = proc.getBeatEngine().hitCounter[(size_t) i].load();
    else
        proc.trainSlot.store (-1);

    shownTakeCount = -1;
    updateTakeTools();
    resized();
    repaint();
    sendLookAndFeelChange();
}

void Vox2MidiEditor::updateTakeTools()
{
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
        takeTile.setText ("Drag " + plural (selected) + " out", "the selection (Esc = whole take)", true);
    else
        takeTile.setText ("Drag the take out", plural (count) + ", or select some first", true);

    clearTakeButton.setEnabled (count > 0);
    saveTakeButton.setEnabled (count > 0);
}

void Vox2MidiEditor::timerCallback()
{
    if (proc.getMode() != shownMode)
        updateMode();

    proc.drainTake();
    tempoBar.refresh();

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
        takeView.update (-1.0f, c.levelDb.load(), proc.getChordSettings().gateDb,
                         chords::name (c.currentChord.load(), c.currentBass.load()));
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

    const juce::String what = shownMode == Mode::Beat ? "beat" : shownMode == Mode::Chord ? "chord" : "melody";
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, "Clear the " + what + " take?",
                                        "All " + juce::String (count) + " notes of the " + what + " take will be removed. "
                                        "This can't be undone.",
                                        "Clear", "Cancel", this,
                                        juce::ModalCallbackFunction::create ([safe = juce::Component::SafePointer<Vox2MidiEditor> (this)] (int r)
                                        {
                                            if (safe == nullptr || r == 0) return;
                                            safe->proc.getTake().clear ((NoteKind) (int) safe->shownMode);
                                            safe->updateTakeTools();
                                            safe->takeView.repaint();
                                            safe->setStatus ("Take cleared");
                                        }));
}

void Vox2MidiEditor::loadAudio()
{
    chooser = std::make_unique<juce::FileChooser> ("Choose an audio file to convert", juce::File(), supportedAudioWildcard());
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                          [this] (const juce::FileChooser& fc)
                          {
                              const auto f = fc.getResult();
                              if (! f.existsAsFile())
                                  return;
                              audioFile = f;
                              fileLabel.setText (f.getFileName(), juce::dontSendNotification);
                              fileLabel.setColour (juce::Label::textColourId, theme::text);
                              convertButton.setEnabled (true);
                              setStatus ("Loaded. Pick Melody, Chord or Beat, then Convert.");
                          });
}

void Vox2MidiEditor::convert()
{
    if (converting || ! audioFile.existsAsFile())
        return;

    ConversionRequest req;
    req.audioFile = audioFile;
    req.kind = (NoteKind) (int) proc.getMode();
    req.melody = proc.getMelodySettings();
    req.chord = proc.getChordSettings();
    req.beat = proc.getBeatSettings();
    req.drumModel = proc.copyDrumModel();
    req.bpm = proc.getBpm();

    converting = true;
    convertButton.setEnabled (false);
    convertProgress = std::make_shared<std::atomic<float>> (0.0f);

    juce::Thread::launch ([req, progress = convertProgress, safe = juce::Component::SafePointer<Vox2MidiEditor> (this)]
    {
        auto result = convertAudioFile (req, progress.get());
        juce::MessageManager::callAsync ([result, safe]
        {
            if (safe == nullptr)
                return;
            safe->converting = false;
            safe->convertButton.setEnabled (true);
            if (result.ok)
            {
                safe->convertedFile = result.midiFile;
                safe->dragTile.setText ("Drag the converted MIDI out", result.midiFile.getFileName(), true);
                safe->saveButton.setEnabled (true);
            }
            safe->setStatus (result.message, ! result.ok);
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
constexpr int kHeaderH = 64, kStripH = 46, kFooterH = 114;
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

    // "TAKE" caption in front of the take tools
    const auto take = juce::Rectangle<int> (clearTakeButton.getX() - 48, strip.getY(), 44, strip.getHeight());
    g.drawText ("TAKE", take, juce::Justification::centredRight);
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
    auto tools = strip.removeFromRight (juce::jlimit (330, 520, strip.getWidth() - 530));
    takeLimitBox.setBounds (tools.removeFromRight (74).reduced (0, 2));
    tools.removeFromRight (6);
    saveTakeButton.setBounds (tools.removeFromRight (96));
    tools.removeFromRight (6);
    clearTakeButton.setBounds (tools.removeFromLeft (60));
    tools.removeFromLeft (6);
    takeTile.setBounds (tools);
    tempoBar.setBounds (strip.withWidth (std::min (strip.getWidth(), 530)));

    auto body = r.reduced (16, 0);
    auto footer = body.removeFromBottom (kFooterH).reduced (0, 10);
    auto side = body.removeFromRight (sidePanelWidth()).withTrimmedLeft (12);
    auto main = body;

    // ---- Main area
    if (shownMode == Mode::Beat)
    {
        auto area = main;
        const int gap = 10;
        auto padArea = area.removeFromTop (juce::jlimit (170, 300, area.getHeight() * 38 / 100));
        area.removeFromTop (gap);
        sequencer.setBounds (area.removeFromTop (juce::jlimit (130, 240, area.getHeight() * 45 / 100)));
        area.removeFromTop (gap);
        takeView.setBounds (area);

        const int pw = (padArea.getWidth() - gap) / 2, ph = (padArea.getHeight() - gap) / 2;
        for (int i = 0; i < kNumDrumSlots; ++i)
            pads[(size_t) i]->setBounds (padArea.getX() + (i % 2) * (pw + gap), padArea.getY() + (i / 2) * (ph + gap), pw, ph);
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
        dynVelToggle.setBounds (tcol.removeFromTop (28));
        tcol.removeFromTop (6);
        bendToggle.setBounds (tcol.removeFromTop (28));
        mBendRange.setBounds (toggles);
    }
    {   // Chord
        auto a = sm;
        rowOf (a, { &cGate, &cMatch, &cStability });
        rowOf (a, { &cRelease, &cOctave, &velocityKnobChord });
        a.removeFromTop (6);
        dynVelToggleChord.setBounds (a.removeFromTop (28));
        a.removeFromTop (12);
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
    f = f.withSizeKeepingCentre (f.getWidth(), 38);

    loadButton.setBounds (f.removeFromLeft (116));
    f.removeFromLeft (8);
    saveButton.setBounds (f.removeFromRight (96));
    f.removeFromRight (6);
    dragTile.setBounds (f.removeFromRight (juce::jlimit (200, 340, f.getWidth() / 2)));
    f.removeFromRight (12);
    convertButton.setBounds (f.removeFromRight (132));
    f.removeFromRight (6);
    fileLabel.setBounds (f);
}

} // namespace v2m
