#include "PluginEditor.h"
#include "OfflineConverter.h"
#include "MidiFileUtils.h"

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
void MidiDragTile::setFile (const juce::File& f)
{
    file = f;
    setMouseCursor (file.existsAsFile() ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
    repaint();
}

void MidiDragTile::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (1.0f);
    const bool ready = file.existsAsFile();

    g.setColour (ready ? accent.withAlpha (0.15f) : theme::panelHi);
    g.fillRoundedRectangle (r, 8.0f);

    juce::Path border;
    border.addRoundedRectangle (r, 8.0f);
    juce::Path dashed;
    const float dashes[] { 5.0f, 4.0f };
    juce::PathStrokeType (1.5f).createDashedStroke (dashed, border, dashes, 2);
    g.setColour (ready ? accent : theme::line);
    g.fillPath (dashed);

    g.setColour (ready ? theme::text : theme::dim);
    g.setFont (theme::font (13.0f, true));
    auto text = r.reduced (10.0f, 4.0f);
    if (ready)
    {
        g.drawText ("Drag MIDI into your DAW", text.removeFromTop (text.getHeight() * 0.5f), juce::Justification::centredLeft);
        g.setFont (theme::font (12.0f));
        g.setColour (theme::dim);
        g.drawText (file.getFileName(), text, juce::Justification::centredLeft, true);
    }
    else
    {
        g.drawText ("Your MIDI clip shows up here", text, juce::Justification::centredLeft);
    }
}

void MidiDragTile::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging || ! file.existsAsFile() || e.getDistanceFromDragStart() < 4)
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
      mGate      (p.apvts, ParamIDs::mGate,      "GATE",       "Input level needed before anything plays"),
      mConf      (p.apvts, ParamIDs::mConf,      "CONFIDENCE", "How clearly pitched the sound must be. Raise it if breaths or consonants trigger notes"),
      mStability (p.apvts, ParamIDs::mStability, "STABILITY",  "How long a pitch must hold before it triggers. Higher = fewer glitches, more latency"),
      mRelease   (p.apvts, ParamIDs::mRelease,   "RELEASE",    "How long the voice can drop out before the note ends"),
      mOctave    (p.apvts, ParamIDs::mOctave,    "OCTAVE",     "Shift the output up or down in octaves"),
      mBendRange (p.apvts, ParamIDs::mBendRange, "BEND RANGE", "Pitch-bend range in semitones. Set your synth to the same value"),
      bGate      (p.apvts, ParamIDs::bGate,      "GATE",       "Hits quieter than this are ignored"),
      bSens      (p.apvts, ParamIDs::bSens,      "SENSITIVITY","Higher catches softer hits; lower ignores ghost notes"),
      bRetrigger (p.apvts, ParamIDs::bRetrigger, "RETRIGGER",  "Minimum time between two hits"),
      bLength    (p.apvts, ParamIDs::bLength,    "NOTE LENGTH","Length of each drum note"),
      velocityKnob     (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off"),
      velocityKnobBeat (p.apvts, ParamIDs::velocity, "VELOCITY", "Velocity used when dynamic velocity is off")
{
    setLookAndFeel (&lnf);

    // Header -------------------------------------------------------------
    for (auto* b : { &melodyButton, &beatButton })
    {
        b->setClickingTogglesState (false);
        addAndMakeVisible (b);
    }
    melodyButton.onClick = [this] { proc.setMode (Mode::Melody); updateMode(); };
    beatButton.onClick   = [this] { proc.setMode (Mode::Beat);   updateMode(); };

    for (auto* s : { &melodyChannel, &beatChannel })
    {
        s->setSliderStyle (juce::Slider::IncDecButtons);
        s->setTextBoxStyle (juce::Slider::TextBoxLeft, false, 34, 22);
        s->setTooltip ("MIDI channel for this mode");
        addChildComponent (s);
    }
    melodyChannelAtt = std::make_unique<SliderAttachment> (p.apvts, ParamIDs::channel, melodyChannel);
    beatChannelAtt   = std::make_unique<SliderAttachment> (p.apvts, ParamIDs::bChannel, beatChannel);

    channelLabel.setText ("MIDI CH", juce::dontSendNotification);
    channelLabel.setFont (theme::font (12.0f, true));
    channelLabel.setColour (juce::Label::textColourId, theme::dim);
    addAndMakeVisible (channelLabel);

    passThrough.setTooltip ("Let the input audio through to the output");
    addAndMakeVisible (passThrough);
    passThroughAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::passThrough, passThrough);

    // Melody page ----------------------------------------------------------
    addChildComponent (pitchView);
    for (auto* k : { &mGate, &mConf, &mStability, &mRelease, &mOctave, &mBendRange, &velocityKnob })
        addChildComponent (k);

    keyBox.addItemList (scales::keyNames(), 1);
    scaleBox.addItemList (scales::names(), 1);
    keyAtt   = std::make_unique<ComboAttachment> (p.apvts, ParamIDs::mKey, keyBox);
    scaleAtt = std::make_unique<ComboAttachment> (p.apvts, ParamIDs::mScale, scaleBox);
    keyBox.setTooltip ("Snap notes to this key");
    scaleBox.setTooltip ("Snap notes to this scale (Chromatic = no snapping)");
    for (auto* l : { &keyLabel, &scaleLabel })
    {
        l->setFont (theme::font (12.0f, true));
        l->setColour (juce::Label::textColourId, theme::dim);
        addChildComponent (l);
    }
    keyLabel.setText ("KEY", juce::dontSendNotification);
    scaleLabel.setText ("SCALE", juce::dontSendNotification);
    addChildComponent (keyBox);
    addChildComponent (scaleBox);

    bendToggle.setTooltip ("Send pitch bend so the synth follows slides and vibrato");
    addChildComponent (bendToggle);
    bendAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::mBend, bendToggle);

    addChildComponent (dynVelToggle);
    dynVelAtt = std::make_unique<ButtonAttachment> (p.apvts, ParamIDs::dynVel, dynVelToggle);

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
        addChildComponent (*pad);
        pads.push_back (std::move (pad));
    }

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

    // Footer -----------------------------------------------------------------
    loadButton.onClick = [this] { loadAudio(); };
    convertButton.onClick = [this] { convert(); };
    convertButton.setEnabled (false);
    recordButton.setClickingTogglesState (false);
    recordButton.setTooltip ("Record the MIDI you perform live, then drag it out");
    recordButton.onClick = [this] { toggleRecording(); };
    saveButton.onClick = [this] { saveMidiAs(); };
    saveButton.setEnabled (false);

    fileLabel.setText ("No audio file loaded", juce::dontSendNotification);
    fileLabel.setFont (theme::font (13.0f));
    fileLabel.setColour (juce::Label::textColourId, theme::dim);
    statusLabel.setFont (theme::font (12.0f));
    statusLabel.setColour (juce::Label::textColourId, theme::dim);

    headAudio.setText ("AUDIO FILE TO MIDI", juce::dontSendNotification);
    headLive.setText ("LIVE TAKE", juce::dontSendNotification);
    headResult.setText ("RESULT", juce::dontSendNotification);
    for (auto* l : { &headAudio, &headLive, &headResult })
    {
        l->setFont (theme::font (11.0f, true));
        l->setColour (juce::Label::textColourId, theme::dim);
        l->setBorderSize ({});
        addAndMakeVisible (l);
    }

    for (juce::Component* c : { (juce::Component*) &loadButton, (juce::Component*) &convertButton, (juce::Component*) &recordButton,
                                (juce::Component*) &saveButton, (juce::Component*) &fileLabel, (juce::Component*) &statusLabel,
                                (juce::Component*) &dragTile })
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
    const bool isMelody = shownMode == Mode::Melody;
    const auto accent = isMelody ? theme::melody : theme::beat;
    lnf.setAccent (accent);

    melodyButton.setToggleState (isMelody, juce::dontSendNotification);
    beatButton.setToggleState (! isMelody, juce::dontSendNotification);
    melodyChannel.setVisible (isMelody);
    beatChannel.setVisible (! isMelody);

    for (juce::Component* c : { (juce::Component*) &pitchView, (juce::Component*) &mGate, (juce::Component*) &mConf,
                                (juce::Component*) &mStability, (juce::Component*) &mRelease, (juce::Component*) &mOctave,
                                (juce::Component*) &mBendRange, (juce::Component*) &keyBox, (juce::Component*) &scaleBox,
                                (juce::Component*) &keyLabel, (juce::Component*) &scaleLabel, (juce::Component*) &bendToggle,
                                (juce::Component*) &dynVelToggle, (juce::Component*) &velocityKnob })
        c->setVisible (isMelody);

    for (auto& pad : pads) pad->setVisible (! isMelody);
    sequencer.setVisible (! isMelody);
    sequencer.setAccent (accent);
    for (juce::Component* c : { (juce::Component*) &bGate, (juce::Component*) &bSens, (juce::Component*) &bRetrigger,
                                (juce::Component*) &bLength, (juce::Component*) &clearAllButton, (juce::Component*) &beatHint,
                                (juce::Component*) &dynVelToggleBeat, (juce::Component*) &velocityKnobBeat })
        c->setVisible (! isMelody);

    for (auto* k : { &mGate, &mConf, &mStability, &mRelease, &mOctave, &mBendRange, &velocityKnob,
                     &bGate, &bSens, &bRetrigger, &bLength, &velocityKnobBeat })
        k->setAccent (accent);

    pitchView.setAccent (accent);
    dragTile.setAccent (accent);
    convertButton.setButtonText (isMelody ? "Convert melody" : "Convert beat");

    if (! isMelody)
        for (int i = 0; i < kNumDrumSlots; ++i)
            seenHits[(size_t) i] = proc.getBeatEngine().hitCounter[(size_t) i].load();
    else
        proc.trainSlot.store (-1);

    repaint();
    sendLookAndFeelChange();
}

void Vox2MidiEditor::timerCallback()
{
    if (proc.getMode() != shownMode)
        updateMode();

    if (shownMode == Mode::Melody)
    {
        auto& m = proc.getMelodyEngine();
        const auto s = proc.getMelodySettings();
        pitchView.setScale (s.key, s.scale);
        pitchView.push (m.currentPitch.load(), m.currentNote.load(), m.levelDb.load(), s.gateDb);
    }
    else
    {
        auto& b = proc.getBeatEngine();
        const auto model = proc.copyDrumModel();
        const int training = proc.trainSlot.load();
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
        }
        clearAllButton.setEnabled (model.numTrainedSlots() > 0);
    }

    // Sequencer: always drain the hit FIFO so it never fills up while hidden.
    {
        std::array<Vox2MidiProcessor::BeatHit, 64> hits;
        int n;
        while ((n = proc.popBeatHits (hits.data(), (int) hits.size())) > 0)
            for (int i = 0; i < n; ++i)
                sequencer.addHit (hits[(size_t) i].slot, hits[(size_t) i].velocity, hits[(size_t) i].beat);
        if (shownMode == Mode::Beat)
            sequencer.setClock (proc.getBeatClock(), proc.getHostBpm());
    }

    // Recording state
    const bool rec = proc.isRecording();
    recordButton.setToggleState (rec, juce::dontSendNotification);
    recordButton.setColour (juce::TextButton::buttonOnColourId, theme::rec);
    if (rec)
    {
        const auto secs = (int) proc.getRecordingSeconds();
        recordButton.setButtonText ("Stop  " + juce::String (secs / 60) + ":" + juce::String (secs % 60).paddedLeft ('0', 2));
    }
    else if (recordButton.getButtonText() != "Record")
        recordButton.setButtonText ("Record");

    if (converting && convertProgress != nullptr)
        setStatus ("Converting... " + juce::String ((int) (convertProgress->load() * 100.0f)) + "%");
}

// ---------------------------------------------------------------------------
// Footer actions
// ---------------------------------------------------------------------------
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
                              setStatus ("Loaded. Pick Melody or Beat, then Convert.");
                          });
}

void Vox2MidiEditor::convert()
{
    if (converting || ! audioFile.existsAsFile())
        return;

    ConversionRequest req;
    req.audioFile = audioFile;
    req.beatMode = proc.getMode() == Mode::Beat;
    req.melody = proc.getMelodySettings();
    req.beat = proc.getBeatSettings();
    req.drumModel = proc.copyDrumModel();
    req.bpm = proc.getHostBpm();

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
                safe->dragTile.setFile (result.midiFile);
                safe->saveButton.setEnabled (true);
            }
            safe->setStatus (result.message, ! result.ok);
        });
    });
}

void Vox2MidiEditor::toggleRecording()
{
    if (! proc.isRecording())
    {
        proc.startRecording();
        setStatus ("Recording your performance...");
        return;
    }

    const auto f = proc.stopRecording();
    if (f.existsAsFile())
    {
        dragTile.setFile (f);
        saveButton.setEnabled (true);
        setStatus ("Recorded take ready, drag it into your DAW or save it");
    }
    else
        setStatus ("Nothing was played during the recording", true);
}

void Vox2MidiEditor::saveMidiAs()
{
    const auto src = dragTile.getFile();
    if (! src.existsAsFile())
        return;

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
void Vox2MidiEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    const auto accent = lnf.getAccent();

    auto r = getLocalBounds();
    auto header = r.removeFromTop (64).reduced (20, 0);
    juce::AttributedString logo;
    logo.append ("VOX", theme::font (22.0f, true), theme::text);
    logo.append ("2MIDI", theme::font (22.0f, true), accent);
    logo.setJustification (juce::Justification::centredLeft);
    logo.draw (g, header.toFloat());

    // Side panel and footer backgrounds
    auto body = getLocalBounds().withTrimmedTop (64).reduced (16, 0);
    auto footer = body.removeFromBottom (118).reduced (0, 10);
    auto side = body.removeFromRight (sidePanelWidth()).withTrimmedLeft (12);

    g.setColour (theme::panel);
    g.fillRoundedRectangle (side.toFloat(), 10.0f);
    g.fillRoundedRectangle (footer.toFloat(), 10.0f);

    g.setColour (theme::dim);
    g.setFont (theme::font (11.0f, true));
    g.drawText (shownMode == Mode::Melody ? "MELODY SETTINGS" : "BEAT SETTINGS",
                side.reduced (16, 10).removeFromTop (16), juce::Justification::centredLeft);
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
    auto header = r.removeFromTop (64).reduced (20, 14);
    header.removeFromLeft (140);
    melodyButton.setBounds (header.removeFromLeft (110));
    header.removeFromLeft (6);
    beatButton.setBounds (header.removeFromLeft (110));

    passThrough.setBounds (header.removeFromRight (140));
    header.removeFromRight (16);
    auto ch = header.removeFromRight (100);
    melodyChannel.setBounds (ch);
    beatChannel.setBounds (ch);
    channelLabel.setBounds (header.removeFromRight (60));

    auto body = r.reduced (16, 0);
    auto footer = body.removeFromBottom (118).reduced (0, 10);
    auto side = body.removeFromRight (sidePanelWidth()).withTrimmedLeft (12);
    auto main = body.withTrimmedBottom (0);

    // ---- Melody page
    pitchView.setBounds (main);

    auto sm = side.reduced (16, 10);
    sm.removeFromTop (22);
    // Melody column = 3 knob rows + 64 px of combos/gaps; keep ~56 px spare, grow knobs with the window.
    const int knobH = juce::jlimit (92, 140, (sm.getHeight() - 120) / 3);
    auto row = [&] (std::initializer_list<juce::Component*> comps)
    {
        auto line = sm.removeFromTop (knobH);
        const int w = line.getWidth() / (int) comps.size();
        for (auto* c : comps) c->setBounds (line.removeFromLeft (w));
        sm.removeFromTop (4);
    };
    auto melodyArea = sm;
    row ({ &mGate, &mConf, &mStability });
    row ({ &mRelease, &mOctave, &velocityKnob });

    auto combos = sm.removeFromTop (46);
    auto keyCol = combos.removeFromLeft (80);
    keyLabel.setBounds (keyCol.removeFromTop (18));
    keyBox.setBounds (keyCol.removeFromTop (26));
    combos.removeFromLeft (10);
    scaleLabel.setBounds (combos.removeFromTop (18));
    scaleBox.setBounds (combos.removeFromTop (26));
    sm.removeFromTop (10);

    auto toggles = sm.removeFromTop (knobH);
    auto tcol = toggles.removeFromLeft (toggles.getWidth() * 2 / 3);
    dynVelToggle.setBounds (tcol.removeFromTop (28));
    tcol.removeFromTop (6);
    bendToggle.setBounds (tcol.removeFromTop (28));
    mBendRange.setBounds (toggles);

    // ---- Beat page
    sm = melodyArea;
    row ({ &bGate, &bSens, &bRetrigger });
    row ({ &bLength, &velocityKnobBeat });
    dynVelToggleBeat.setBounds (sm.removeFromTop (28));
    sm.removeFromTop (10);
    clearAllButton.setBounds (sm.removeFromTop (30));
    sm.removeFromTop (10);
    beatHint.setBounds (sm);

    auto padArea = main;
    const int gap = 10;
    sequencer.setBounds (padArea.removeFromBottom (juce::jlimit (130, 280, padArea.getHeight() * 36 / 100)));
    padArea.removeFromBottom (gap);
    const int pw = (padArea.getWidth() - gap) / 2, ph = (padArea.getHeight() - gap) / 2;
    for (int i = 0; i < kNumDrumSlots; ++i)
        pads[(size_t) i]->setBounds (padArea.getX() + (i % 2) * (pw + gap), padArea.getY() + (i / 2) * (ph + gap), pw, ph);

    // ---- Footer: [audio file -> MIDI] [live take] [result]
    auto f = footer.reduced (16, 10);
    statusLabel.setBounds (f.removeFromBottom (20).withTrimmedLeft (-4));
    f.removeFromBottom (2);
    auto heads = f.removeFromTop (16);
    f = f.withSizeKeepingCentre (f.getWidth(), 38);

    auto audioSec = f.removeFromLeft (400);
    f.removeFromLeft (24);
    auto liveSec = f.removeFromLeft (110);
    f.removeFromLeft (24);
    auto resultSec = f;

    headAudio.setBounds (heads.withX (audioSec.getX()).withWidth (audioSec.getWidth()));
    headLive.setBounds (heads.withX (liveSec.getX()).withWidth (liveSec.getWidth()));
    headResult.setBounds (heads.withX (resultSec.getX()).withWidth (resultSec.getWidth()));

    loadButton.setBounds (audioSec.removeFromLeft (116));
    convertButton.setBounds (audioSec.removeFromRight (132));
    audioSec.removeFromLeft (6);
    fileLabel.setBounds (audioSec);

    recordButton.setBounds (liveSec);

    saveButton.setBounds (resultSec.removeFromRight (96));
    resultSec.removeFromRight (8);
    dragTile.setBounds (resultSec);
}

} // namespace v2m
