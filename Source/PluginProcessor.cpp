#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "MidiFileUtils.h"

namespace v2m
{

using APF = juce::AudioParameterFloat;
using API = juce::AudioParameterInt;
using APB = juce::AudioParameterBool;
using APC = juce::AudioParameterChoice;

static juce::NormalisableRange<float> msRange (float lo, float hi, float centre)
{
    juce::NormalisableRange<float> r (lo, hi, 1.0f);
    r.setSkewForCentre (centre);
    return r;
}

juce::AudioProcessorValueTreeState::ParameterLayout Vox2MidiProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    auto dbAttr = juce::AudioParameterFloatAttributes().withLabel ("dB");
    auto msAttr = juce::AudioParameterFloatAttributes().withLabel ("ms");

    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::mode, 1 }, "Mode", juce::StringArray { "Melody", "Beat" }, 0));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::channel, 1 }, "Melody MIDI Channel", 1, 16, 1));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::passThrough, 1 }, "Audio Pass-Through", true));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::dynVel, 1 }, "Dynamic Velocity", true));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::velocity, 1 }, "Fixed Velocity", 1, 127, 100));

    // Melody
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::mGate, 1 }, "Melody Gate", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.5f), -45.0f, dbAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::mConf, 1 }, "Pitch Confidence", juce::NormalisableRange<float> (0.3f, 0.98f, 0.01f), 0.75f));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::mStability, 1 }, "Stability", msRange (3.0f, 150.0f, 30.0f), 20.0f, msAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::mRelease, 1 }, "Release", msRange (10.0f, 500.0f, 80.0f), 60.0f, msAttr));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::mOctave, 1 }, "Octave", -3, 3, 0));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::mKey, 1 }, "Key", scales::keyNames(), 0));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::mScale, 1 }, "Scale", scales::names(), 0));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::mBend, 1 }, "Pitch Bend", false));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::mBendRange, 1 }, "Bend Range", 1, 24, 2));

    // Beat
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bGate, 1 }, "Beat Gate", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.5f), -40.0f, dbAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bSens, 1 }, "Sensitivity", juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.5f));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bRetrigger, 1 }, "Retrigger", msRange (15.0f, 300.0f, 60.0f), 60.0f, msAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bLength, 1 }, "Note Length", msRange (10.0f, 1000.0f, 100.0f), 80.0f, msAttr));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::bChannel, 1 }, "Beat MIDI Channel", 1, 16, 10));

    const int defaults[] { 36, 38, 42, 39 };
    for (int i = 0; i < kNumDrumSlots; ++i)
        layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::bNote (i), 1 },
                                           juce::String (drumSlotName (i)) + " Note", 0, 127, defaults[i]));

    return layout;
}

Vox2MidiProcessor::Vox2MidiProcessor()
    : AudioProcessor (BusesProperties()
                          .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                          .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      apvts (*this, nullptr, "Vox2MidiState", createLayout())
{
   #if JUCE_MAC || JUCE_LINUX
    // In the standalone app, also publish a virtual MIDI port so any DAW or
    // synth on this machine can listen without extra routing software.
    if (juce::PluginHostType::getPluginLoadedAs() == wrapperType_Standalone)
        virtualOut = juce::MidiOutput::createNewDevice ("Vox2Midi Out");
   #elif JUCE_WINDOWS
    // Windows: same port, via the virtualMIDI driver that comes with loopMIDI (if installed).
    if (juce::PluginHostType::getPluginLoadedAs() == wrapperType_Standalone)
    {
        winVirtualOut = std::make_unique<WinVirtualMidiPort> ("Vox2Midi Out");
        if (! winVirtualOut->isOpen())
            winVirtualOut.reset();
    }
   #endif

    startTimerHz (20);
}

Vox2MidiProcessor::~Vox2MidiProcessor()
{
    stopTimer();
}

bool Vox2MidiProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto in  = layouts.getMainInputChannelSet();
    const auto out = layouts.getMainOutputChannelSet();
    if (in != juce::AudioChannelSet::mono() && in != juce::AudioChannelSet::stereo())
        return false;
    return out == in;
}

void Vox2MidiProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate;
    mono.setSize (1, std::max (samplesPerBlock, 4096), false, true, false);
    melody.prepare (sampleRate);
    beat.prepare (sampleRate, &drumModel);
    lastMode = -1;
}

Mode Vox2MidiProcessor::getMode() const
{
    return apvts.getRawParameterValue (ParamIDs::mode)->load() > 0.5f ? Mode::Beat : Mode::Melody;
}

void Vox2MidiProcessor::setMode (Mode m)
{
    if (auto* p = apvts.getParameter (ParamIDs::mode))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) (int) m));
        p->endChangeGesture();
    }
}

MelodySettings Vox2MidiProcessor::getMelodySettings() const
{
    auto get = [this] (const char* id) { return apvts.getRawParameterValue (id)->load(); };
    MelodySettings s;
    s.gateDb          = get (ParamIDs::mGate);
    s.minConfidence   = get (ParamIDs::mConf);
    s.stabilityMs     = get (ParamIDs::mStability);
    s.releaseMs       = get (ParamIDs::mRelease);
    s.octave          = (int) get (ParamIDs::mOctave);
    s.key             = (int) get (ParamIDs::mKey);
    s.scale           = (int) get (ParamIDs::mScale);
    s.pitchBend       = get (ParamIDs::mBend) > 0.5f;
    s.bendRange       = (int) get (ParamIDs::mBendRange);
    s.dynamicVelocity = get (ParamIDs::dynVel) > 0.5f;
    s.fixedVelocity   = (int) get (ParamIDs::velocity);
    s.channel         = (int) get (ParamIDs::channel);
    return s;
}

BeatSettings Vox2MidiProcessor::getBeatSettings() const
{
    auto get = [this] (const juce::String& id) { return apvts.getRawParameterValue (id)->load(); };
    BeatSettings s;
    s.gateDb          = get (ParamIDs::bGate);
    s.sensitivity     = get (ParamIDs::bSens);
    s.retriggerMs     = get (ParamIDs::bRetrigger);
    s.noteLengthMs    = get (ParamIDs::bLength);
    s.channel         = (int) get (ParamIDs::bChannel);
    s.dynamicVelocity = get (ParamIDs::dynVel) > 0.5f;
    s.fixedVelocity   = (int) get (ParamIDs::velocity);
    for (int i = 0; i < kNumDrumSlots; ++i)
        s.notes[(size_t) i] = (int) get (ParamIDs::bNote (i));
    s.trainSlot = trainSlot.load();
    return s;
}

void Vox2MidiProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();

    midi.clear();

    std::optional<double> hostPpq;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto bpm = pos->getBpm())
                hostBpm.store (*bpm);
            if (pos->getIsPlaying())
                if (auto ppq = pos->getPpqPosition())
                    hostPpq = *ppq;
        }

    // Beat clock for the sequencer view: follow the DAW while it plays, else free-run.
    const double beatsPerSample = hostBpm.load() / 60.0 / currentSampleRate;
    const double blockStartBeat = hostPpq.has_value() ? *hostPpq : freeRunningBeats;
    freeRunningBeats = blockStartBeat + numSamples * beatsPerSample;
    beatClock.store (freeRunningBeats);

    const int mode = (int) getMode();
    if (mode != lastMode)
    {
        melody.allNotesOff (midi, 0);
        beat.allNotesOff (midi, 0);
        melody.reset();
        beat.reset();
        lastMode = mode;
    }

    const auto melodySettings = getMelodySettings();
    const auto beatSettings = getBeatSettings();

    // Work through the block in chunks that fit the mono scratch buffer.
    for (int start = 0; start < numSamples;)
    {
        const int n = std::min (numSamples - start, mono.getNumSamples());
        auto* m = mono.getWritePointer (0);

        if (numIn <= 0)
            juce::FloatVectorOperations::clear (m, n);
        else
        {
            juce::FloatVectorOperations::copy (m, buffer.getReadPointer (0, start), n);
            for (int ch = 1; ch < numIn; ++ch)
                juce::FloatVectorOperations::add (m, buffer.getReadPointer (ch, start), n);
            if (numIn > 1)
                juce::FloatVectorOperations::multiply (m, 1.0f / (float) numIn, n);
        }

        juce::MidiBuffer chunk;
        if (mode == (int) Mode::Melody)
            melody.process (m, n, chunk, melodySettings);
        else
        {
            beat.process (m, n, chunk, beatSettings);
            pushBeatHits (chunk, beatSettings, blockStartBeat + start * beatsPerSample, beatsPerSample);
        }

        midi.addEvents (chunk, 0, n, start);
        start += n;
    }

    if (apvts.getRawParameterValue (ParamIDs::passThrough)->load() < 0.5f)
        buffer.clear();

    // Recording
    if (recording.load())
    {
        const auto base = recSamplePos.load();
        for (const auto meta : midi)
        {
            const auto msg = meta.getMessage();
            if (msg.getRawDataSize() > 3)
                continue;
            const auto scope = recFifo.write (1);
            if (scope.blockSize1 + scope.blockSize2 == 0)
                break;
            auto& ev = recBuffer[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)];
            ev.time = base + meta.samplePosition;
            ev.size = msg.getRawDataSize();
            std::memcpy (ev.bytes, msg.getRawData(), (size_t) ev.size);
        }
        recSamplePos.store (base + numSamples);
    }

    if (virtualOut != nullptr && ! midi.isEmpty())
        virtualOut->sendBlockOfMessagesNow (midi);
    if (winVirtualOut != nullptr && ! midi.isEmpty())
        winVirtualOut->send (midi);
}

// ---------------------------------------------------------------------------
// Beat hits for the sequencer view
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::pushBeatHits (const juce::MidiBuffer& chunk, const BeatSettings& s,
                                      double chunkStartBeat, double beatsPerSample)
{
    for (const auto meta : chunk)
    {
        const auto msg = meta.getMessage();
        if (! msg.isNoteOn())
            continue;

        int slot = -1;
        for (int i = 0; i < kNumDrumSlots && slot < 0; ++i)
            if (s.notes[(size_t) i] == msg.getNoteNumber())
                slot = i;
        if (slot < 0)
            continue;

        const auto scope = hitFifo.write (1);
        if (scope.blockSize1 + scope.blockSize2 == 0)
            return; // editor closed or not keeping up: drop
        hitBuffer[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)]
            = { slot, msg.getFloatVelocity(), chunkStartBeat + meta.samplePosition * beatsPerSample };
    }
}

int Vox2MidiProcessor::popBeatHits (BeatHit* dest, int maxHits)
{
    const auto scope = hitFifo.read (std::min (maxHits, hitFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i) dest[n++] = hitBuffer[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i) dest[n++] = hitBuffer[(size_t) (scope.startIndex2 + i)];
    return n;
}

// ---------------------------------------------------------------------------
// Recording
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::startRecording()
{
    recording.store (false);
    drainRecordFifo();
    recSequence.clear();
    for (auto& ch : recHeld) ch.fill (false);
    recSamplePos.store (0);
    recording.store (true);
}

double Vox2MidiProcessor::getRecordingSeconds() const
{
    return (double) recSamplePos.load() / currentSampleRate;
}

void Vox2MidiProcessor::drainRecordFifo()
{
    const auto scope = recFifo.read (recFifo.getNumReady());
    auto take = [this] (int start, int size)
    {
        for (int i = start; i < start + size; ++i)
        {
            const auto& ev = recBuffer[(size_t) i];
            juce::MidiMessage msg (ev.bytes, ev.size, (double) ev.time / currentSampleRate);
            if (msg.isNoteOn())       recHeld[(size_t) msg.getChannel() - 1][(size_t) msg.getNoteNumber()] = true;
            else if (msg.isNoteOff()) recHeld[(size_t) msg.getChannel() - 1][(size_t) msg.getNoteNumber()] = false;
            recSequence.addEvent (msg);
        }
    };
    take (scope.startIndex1, scope.blockSize1);
    take (scope.startIndex2, scope.blockSize2);
}

juce::File Vox2MidiProcessor::stopRecording()
{
    if (! recording.load())
        return {};

    recording.store (false);
    drainRecordFifo();

    const double end = getRecordingSeconds();
    for (int ch = 0; ch < 16; ++ch)
        for (int n = 0; n < 128; ++n)
            if (recHeld[(size_t) ch][(size_t) n])
                recSequence.addEvent (juce::MidiMessage::noteOff (ch + 1, n), end);

    if (midifile::countNotes (recSequence) == 0)
        return {};

    const auto name = juce::String ("Vox2Midi ") + (getMode() == Mode::Melody ? "Melody" : "Beat")
                      + " Take " + juce::Time::getCurrentTime().formatted ("%H%M%S");
    return midifile::write (recSequence, getHostBpm(), name);
}

void Vox2MidiProcessor::timerCallback()
{
    if (recording.load())
        drainRecordFifo();
}

// ---------------------------------------------------------------------------
// Training
// ---------------------------------------------------------------------------
DrumModelData Vox2MidiProcessor::copyDrumModel()
{
    const juce::SpinLock::ScopedLockType sl (drumModel.lock);
    return drumModel.data;
}

void Vox2MidiProcessor::clearTraining (int slot)
{
    const juce::SpinLock::ScopedLockType sl (drumModel.lock);
    if (slot < 0) drumModel.data.clearAll();
    else          drumModel.data.clear (slot);
}

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto state = apvts.copyState();
    std::unique_ptr<juce::XmlElement> xml (state.createXml());
    xml->addChildElement (copyDrumModel().toXml().release());
    copyXmlToBinary (*xml, dest);
}

void Vox2MidiProcessor::setStateInformation (const void* data, int size)
{
    std::unique_ptr<juce::XmlElement> xml (getXmlFromBinary (data, size));
    if (xml == nullptr)
        return;

    if (auto* modelXml = xml->getChildByName ("DrumModel"))
    {
        DrumModelData loaded;
        loaded.fromXml (*modelXml);
        const juce::SpinLock::ScopedLockType sl (drumModel.lock);
        drumModel.data = loaded;
        xml->removeChildElement (modelXml, true);
    }

    if (xml->hasTagName (apvts.state.getType()))
        apvts.replaceState (juce::ValueTree::fromXml (*xml));
}

juce::AudioProcessorEditor* Vox2MidiProcessor::createEditor()
{
    return new Vox2MidiEditor (*this);
}

} // namespace v2m

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new v2m::Vox2MidiProcessor();
}
