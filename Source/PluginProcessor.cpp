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

    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::mode, 1 }, "Mode", juce::StringArray { "Melody", "Beat", "Chord" }, 0));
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
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::mBend, 1 }, "Pitch Bend", false));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::mBendRange, 1 }, "Bend Range", 1, 24, 2));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::mMono, 1 }, "Mono", true));

    // Chord
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::cGate, 1 }, "Chord Gate", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.5f), -45.0f, dbAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::cMatch, 1 }, "Chord Match", juce::NormalisableRange<float> (0.5f, 0.98f, 0.01f), 0.8f));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::cStability, 1 }, "Chord Stability", msRange (10.0f, 300.0f, 70.0f), 70.0f, msAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::cRelease, 1 }, "Chord Release", msRange (20.0f, 1000.0f, 150.0f), 150.0f, msAttr));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::cOctave, 1 }, "Chord Octave", -3, 3, 0));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::cChannel, 1 }, "Chord MIDI Channel", 1, 16, 1));

    // Beat
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bGate, 1 }, "Beat Gate", juce::NormalisableRange<float> (-80.0f, 0.0f, 0.5f), -40.0f, dbAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bSens, 1 }, "Sensitivity", juce::NormalisableRange<float> (0.0f, 1.0f, 0.01f), 0.5f));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bRetrigger, 1 }, "Retrigger", msRange (15.0f, 300.0f, 60.0f), 60.0f, msAttr));
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bLength, 1 }, "Note Length", msRange (10.0f, 1000.0f, 100.0f), 80.0f, msAttr));
    layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::bChannel, 1 }, "Beat MIDI Channel", 1, 16, 10));

    // GM drum notes: kick, snare, closed hat, side stick / clap, electric snare,
    // open hat, low tom; then toms and cymbals for the user pads.
    const int defaults[kNumDrumSlots] { 36, 38, 42, 37,  39, 40, 46, 45,  48, 50, 47, 41,  49, 51, 54, 56 };
    for (int i = 0; i < kNumDrumSlots; ++i)
    {
        const auto name = "Pad " + juce::String (i + 1) + " (" + drumSlotName (i) + ")";
        layout.add (std::make_unique<API> (juce::ParameterID { ParamIDs::bNote (i), 1 }, name + " Note", 0, 127, defaults[i]));
        layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::bIn (i), 1 }, name + " Input", true));
    }

    // Tempo
    layout.add (std::make_unique<APF> (juce::ParameterID { ParamIDs::bpm, 1 }, "Tempo", juce::NormalisableRange<float> (20.0f, 300.0f, 0.01f), 120.0f,
                                       juce::AudioParameterFloatAttributes().withLabel ("BPM")));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::sync, 1 }, "Sync to Host", true));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::click, 1 }, "Click", false));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::quantize, 1 }, "Quantize", false));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::qGrid, 1 }, "Quantize Grid", notelengths::names(), notelengths::kDefaultIndex));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::takeLimit, 1 }, "Take Length", takeLimitNames(), takeLimitNames().size() - 1));

    // Beat pads and loop
    juce::StringArray anyNames { "Off" };
    for (int i = 0; i < kNumDrumSlots; ++i) anyNames.add ("Pad " + juce::String (i + 1));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::anyPad, 1 }, "Any Sound To Pad", anyNames, 0));
    layout.add (std::make_unique<APC> (juce::ParameterID { ParamIDs::seqBars, 1 }, "Loop Length", juce::StringArray { "2 Bars", "4 Bars" }, 0));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::seqOverdub, 1 }, "Loop Overdub", false));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::seqRefresh, 1 }, "Loop Refresh", false));
    layout.add (std::make_unique<APB> (juce::ParameterID { ParamIDs::seqPlay, 1 }, "Loop Playback", true));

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

    startTimerHz (30);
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
    chord.prepare (sampleRate, &chordTimbre);
    beat.prepare (sampleRate, &drumModel);
    click.prepare (sampleRate);
    lastMode = -1;
}

Mode Vox2MidiProcessor::getMode() const
{
    return (Mode) juce::jlimit (0, 2, (int) std::lround (param (ParamIDs::mode)));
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

void Vox2MidiProcessor::setBpm (double v)
{
    if (auto* p = apvts.getParameter (ParamIDs::bpm))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 ((float) juce::jlimit (20.0, 300.0, v)));
        p->endChangeGesture();
    }
}

Quantize Vox2MidiProcessor::getQuantize() const
{
    Quantize q;
    q.on = param (ParamIDs::quantize) > 0.5f;
    q.grid = notelengths::beatsAt ((int) std::lround (param (ParamIDs::qGrid)));
    return q;
}

MelodySettings Vox2MidiProcessor::getMelodySettings() const
{
    MelodySettings s;
    s.gateDb          = param (ParamIDs::mGate);
    s.minConfidence   = param (ParamIDs::mConf);
    s.stabilityMs     = param (ParamIDs::mStability);
    s.releaseMs       = param (ParamIDs::mRelease);
    s.octave          = (int) param (ParamIDs::mOctave);
    s.pitchBend       = param (ParamIDs::mBend) > 0.5f;
    s.bendRange       = (int) param (ParamIDs::mBendRange);
    s.dynamicVelocity = param (ParamIDs::dynVel) > 0.5f;
    s.fixedVelocity   = (int) param (ParamIDs::velocity);
    s.channel         = (int) param (ParamIDs::channel);
    s.mono            = param (ParamIDs::mMono) > 0.5f;
    return s;
}

ChordSettings Vox2MidiProcessor::getChordSettings() const
{
    ChordSettings s;
    s.gateDb          = param (ParamIDs::cGate);
    s.minMatch        = param (ParamIDs::cMatch);
    s.stabilityMs     = param (ParamIDs::cStability);
    s.releaseMs       = param (ParamIDs::cRelease);
    s.octave          = (int) param (ParamIDs::cOctave);
    s.dynamicVelocity = param (ParamIDs::dynVel) > 0.5f;
    s.fixedVelocity   = (int) param (ParamIDs::velocity);
    s.channel         = (int) param (ParamIDs::cChannel);
    s.listen          = chordListen.load();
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
    s.enabled = 0;
    for (int i = 0; i < kNumDrumSlots; ++i)
    {
        s.notes[(size_t) i] = (int) get (ParamIDs::bNote (i));
        if (get (ParamIDs::bIn (i)) > 0.5f) s.enabled |= 1u << i;
    }
    s.trainSlot = trainSlot.load();
    s.anySlot = (int) std::lround (get (ParamIDs::anyPad)) - 1;
    return s;
}

// ---------------------------------------------------------------------------
// Pads
// ---------------------------------------------------------------------------
juce::String Vox2MidiProcessor::getPadName (int slot) const
{
    const auto names = apvts.state.getChildWithName ("PadNames");
    const auto s = names.getProperty ("p" + juce::String (slot)).toString();
    return s.isNotEmpty() ? s : juce::String (drumSlotName (slot));
}

void Vox2MidiProcessor::setPadName (int slot, const juce::String& name)
{
    auto names = apvts.state.getOrCreateChildWithName ("PadNames", nullptr);
    const auto clean = name.trim().substring (0, 24);
    if (clean.isEmpty() || clean == drumSlotName (slot)) names.removeProperty ("p" + juce::String (slot), nullptr);
    else names.setProperty ("p" + juce::String (slot), clean, nullptr);
}

int Vox2MidiProcessor::getPadSet() const
{
    return juce::jlimit (0, kNumDrumSlots / kPadsPerSet - 1, (int) apvts.state.getProperty ("padSet", 0));
}

void Vox2MidiProcessor::setPadSet (int s)
{
    apvts.state.setProperty ("padSet", juce::jlimit (0, kNumDrumSlots / kPadsPerSet - 1, s), nullptr);
}

bool Vox2MidiProcessor::isPadInputOn (int slot) const
{
    return apvts.getRawParameterValue (ParamIDs::bIn (slot))->load() > 0.5f;
}

void Vox2MidiProcessor::setPadInputOn (int slot, bool on)
{
    if (auto* p = apvts.getParameter (ParamIDs::bIn (slot)))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (on ? 1.0f : 0.0f);
        p->endChangeGesture();
    }
}

ChordTimbreData Vox2MidiProcessor::copyChordTimbre()
{
    const juce::SpinLock::ScopedLockType sl (chordTimbre.lock);
    return chordTimbre.data;
}

void Vox2MidiProcessor::clearChordTimbre()
{
    const juce::SpinLock::ScopedLockType sl (chordTimbre.lock);
    chordTimbre.data.clear();
}

double Vox2MidiProcessor::getResumeBeat() const
{
    const double c = beatClock.load();
    if (! isRunning() && ! isHostControlled())
        return std::ceil (c / 16.0 - 1.0e-9) * 16.0;   // Play starts at the next 4-bar line
    return std::ceil (c / 4.0 - 1.0e-9) * 4.0;
}

// ---------------------------------------------------------------------------
// Preview
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::startPreview (std::shared_ptr<const juce::AudioBuffer<float>> buf, double fileRate,
                                      juce::int64 from, juce::int64 to, float gain)
{
    const juce::SpinLock::ScopedLockType sl (previewLock);
    previewBuf = std::move (buf);
    previewRate = fileRate > 0.0 ? fileRate : 44100.0;
    const juce::int64 len = previewBuf != nullptr ? previewBuf->getNumSamples() : 0;
    previewFrom = juce::jlimit<juce::int64> (0, len, from);
    previewTo = juce::jlimit<juce::int64> (previewFrom, len, to <= 0 ? len : to);
    previewGain = gain;
    previewPos.store ((double) previewFrom);
    previewOn.store (previewBuf != nullptr && previewTo > previewFrom);
}

void Vox2MidiProcessor::stopPreview()
{
    const juce::SpinLock::ScopedLockType sl (previewLock);
    previewOn.store (false);
    previewBuf.reset();
}

void Vox2MidiProcessor::renderPreview (juce::AudioBuffer<float>& buffer)
{
    if (! previewOn.load() || buffer.getNumChannels() == 0)
        return;
    const juce::SpinLock::ScopedTryLockType sl (previewLock);
    if (! sl.isLocked() || previewBuf == nullptr)
        return;

    const auto& src = *previewBuf;
    const double step = previewRate / currentSampleRate;
    double pos = previewPos.load();
    const int outCh = buffer.getNumChannels(), srcCh = src.getNumChannels();
    for (int i = 0; i < buffer.getNumSamples(); ++i)
    {
        const auto p = (juce::int64) pos;
        if (p + 1 >= previewTo) { previewOn.store (false); break; }
        const float frac = (float) (pos - (double) p);
        for (int ch = 0; ch < outCh; ++ch)
        {
            const float* s = src.getReadPointer (std::min (ch, srcCh - 1));
            buffer.addSample (ch, i, previewGain * (s[p] + frac * (s[p + 1] - s[p])));
        }
        pos += step;
    }
    previewPos.store (pos);
}

// ---------------------------------------------------------------------------
// Take length
// ---------------------------------------------------------------------------
namespace { const double takeLimitSeconds[] { 11.0, 30.0, 60.0, 120.0, 300.0, 660.0 }; }

juce::StringArray Vox2MidiProcessor::takeLimitNames()
{
    return { "11 sec", "30 sec", "1 min", "2 min", "5 min", "11 min" };
}

double Vox2MidiProcessor::getTakeLimitBeats() const
{
    const int i = juce::jlimit (0, 5, (int) std::lround (param (ParamIDs::takeLimit)));
    const double beats = takeLimitSeconds[i] * getBpm() / 60.0;
    return getQuantize().on ? std::max (1.0, std::round (beats)) : beats;   // quantized: on the closest beat
}

juce::File Vox2MidiProcessor::takesFolder()
{
    const auto custom = juce::SystemStats::getEnvironmentVariable ("V2M_TAKES_DIR", {});   // tests
    auto dir = custom.isNotEmpty() ? juce::File (custom)
                                   : juce::File::getSpecialLocation (juce::File::userDocumentsDirectory).getChildFile ("Vox2Midi").getChildFile ("Takes");
    dir.createDirectory();
    return dir;
}

void Vox2MidiProcessor::checkTakeLimit()
{
    if (take.getOrigin() < 0.0)
        return;
    const double cut = take.getOrigin() + getTakeLimitBeats();
    if (beatClock.load() < cut)
        return;

    // Full: save what was played up to the limit, keep going in a new take.
    const auto done = take.splitBefore (cut);
    const auto q = getQuantize();
    const auto stamp = juce::Time::getCurrentTime().formatted ("%Y-%m-%d %H%M%S");
    int saved = 0;
    for (auto kind : { NoteKind::Melody, NoteKind::Chord, NoteKind::Beat })
    {
        const auto seq = done.toSequence (kind, false, q, cut);
        if (seq.getNumEvents() == 0)
            continue;
        const juce::String kindName = kind == NoteKind::Beat ? "Beat" : kind == NoteKind::Chord ? "Chords" : "Melody";
        const auto tmp = midifile::writeBeats (seq, getBpm(), "Vox2Midi " + kindName + " take " + stamp);
        if (tmp.existsAsFile() && tmp.moveFileTo (takesFolder().getNonexistentChildFile (tmp.getFileNameWithoutExtension(), ".mid", false)))
            ++saved;
    }

    const int i = juce::jlimit (0, 5, (int) std::lround (param (ParamIDs::takeLimit)));
    autoSaveMessage = "The take reached " + takeLimitNames()[i] + ": "
                    + (saved > 0 ? "saved to " + takesFolder().getFullPathName() + ", " : juce::String())
                    + "a new take has started";
    ++autoSaveCount;
}

// ---------------------------------------------------------------------------
// Tempo and the take clock
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::updateClock (int numSamples, double& blockStartBeat, double& beatsPerSample)
{
    std::optional<double> hostBpm, hostPpq;
    bool hostPlaying = false, hostTransport = false;
    if (auto* ph = getPlayHead())
        if (auto pos = ph->getPosition())
        {
            if (auto b = pos->getBpm()) hostBpm = *b;
            hostPlaying = pos->getIsPlaying();
            hostTransport = wrapperType != wrapperType_Standalone;
            if (auto p = pos->getPpqPosition()) hostPpq = *p;
        }

    if (hostBpm.has_value())
        hostTempoSeen.store (true);

    const bool sync = param (ParamIDs::sync) > 0.5f && hostBpm.has_value() && *hostBpm > 0.0;
    const double bpm = juce::jlimit (20.0, 400.0, sync ? *hostBpm : (double) param (ParamIDs::bpm));
    effectiveBpm.store (bpm);
    syncedToHost.store (sync);
    hostControlled.store (hostTransport);

    // In a DAW the clock runs while the DAW plays; on its own, with Play/Stop.
    const bool run = hostTransport ? hostPlaying : manualRun.load();
    running.store (run);

    if (run && ! wasRunning && ! hostTransport)
    {
        // Starting again: from the next 4-bar line, so the loop starts at its top.
        takeClock = std::ceil (takeClock / 16.0 - 1.0e-9) * 16.0;
    }
    wasRunning = run;

    beatsPerSample = run ? bpm / 60.0 / currentSampleRate : 0.0;

    if (run && sync && hostPlaying && hostPpq.has_value())
    {
        // Put the take clock on the DAW's grid whenever the DAW starts or
        // jumps, without ever moving it backwards: the next 4-bar line, plus
        // where the DAW is inside its 4 bars (so loop bar 1 = DAW bar 1).
        if (! followingHost || std::abs (*hostPpq - expectedHostPpq) > 0.05)
        {
            const double phase = *hostPpq - std::floor (*hostPpq / 16.0) * 16.0;
            double t = std::ceil (takeClock / 16.0 - 1.0e-9) * 16.0 + phase;
            if (t < takeClock) t += 16.0;
            takeClock = t;
        }
        expectedHostPpq = *hostPpq + numSamples * beatsPerSample;
        followingHost = true;
    }
    else
        followingHost = false;

    blockStartBeat = takeClock;
    takeClock += numSamples * beatsPerSample;
    beatClock.store (takeClock);
}

// Mono mix of the inputs. A channel far quieter than the loudest one (an
// interface with the mic on input 1 and nothing on input 2) is left out, so
// it doesn't halve the level the gates see.
void Vox2MidiProcessor::mixToMono (const juce::AudioBuffer<float>& buffer, int numIn, int start, int n)
{
    auto* m = mono.getWritePointer (0);
    numIn = std::min (numIn, buffer.getNumChannels());
    if (numIn <= 0)
    {
        juce::FloatVectorOperations::clear (m, n);
        return;
    }

    std::array<float, 8> rms {};
    float loudest = 0.0f;
    for (int ch = 0; ch < std::min (numIn, 8); ++ch)
    {
        rms[(size_t) ch] = buffer.getRMSLevel (ch, start, n);
        loudest = std::max (loudest, rms[(size_t) ch]);
    }

    int used = 0;
    juce::FloatVectorOperations::clear (m, n);
    for (int ch = 0; ch < std::min (numIn, 8); ++ch)
        if (rms[(size_t) ch] >= loudest * 0.125f)   // within 18 dB of the loudest
        {
            juce::FloatVectorOperations::add (m, buffer.getReadPointer (ch, start), n);
            ++used;
        }
    if (used > 1)
        juce::FloatVectorOperations::multiply (m, 1.0f / (float) used, n);
}

void Vox2MidiProcessor::renderClick (juce::AudioBuffer<float>& buffer, double blockStartBeat, double beatsPerSample)
{
    if (buffer.getNumChannels() == 0)
        return;
    float* L = buffer.getWritePointer (0);
    float* R = buffer.getNumChannels() > 1 ? buffer.getWritePointer (1) : nullptr;
    const int n = buffer.getNumSamples();

    int from = 0;
    if (param (ParamIDs::click) > 0.5f && beatsPerSample > 0.0)
    {
        for (double k = std::ceil (blockStartBeat - 1.0e-9);; k += 1.0)
        {
            const int pos = (int) ((k - blockStartBeat) / beatsPerSample);
            if (pos >= n)
                break;
            click.render (L, R, from, std::max (from, pos));
            click.trigger (((long long) std::llround (k)) % 4 == 0);
            from = std::max (from, pos);
        }
    }
    click.render (L, R, from, n);
}

// ---------------------------------------------------------------------------
// Processing
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels();

    midi.clear();

    double blockStartBeat = 0.0, beatsPerSample = 0.0;
    updateClock (numSamples, blockStartBeat, beatsPerSample);

    const auto mode = getMode();
    if ((int) mode != lastMode)
    {
        melody.allNotesOff (midi, 0);
        chord.allNotesOff (midi, 0);
        beat.allNotesOff (midi, 0);
        melody.reset();
        chord.reset();
        beat.reset();
        lastMode = (int) mode;
    }

    const auto melodySettings = getMelodySettings();
    const auto chordSettings = getChordSettings();
    const auto beatSettings = getBeatSettings();

    // Work through the block in chunks that fit the mono scratch buffer.
    for (int start = 0; start < numSamples;)
    {
        const int n = std::min (numSamples - start, mono.getNumSamples());
        mixToMono (buffer, numIn, start, n);
        auto* m = mono.getWritePointer (0);

        const double chunkStartBeat = blockStartBeat + start * beatsPerSample;
        juce::MidiBuffer chunk;
        if (mode == Mode::Melody)
            melody.process (m, n, chunk, melodySettings);
        else if (mode == Mode::Chord)
        {
            chord.process (m, n, chunk, chordSettings);
            for (int i = 0; isRunning() && i < chord.getNumChanges(); ++i)
            {
                const auto& c = chord.getChange (i);
                TakeEvent e;
                e.type = TakeEvent::Chord;
                e.kind = (int) NoteKind::Chord;
                e.beat = chunkStartBeat + c.samplePos * beatsPerSample;
                e.chord = c.chord;
                e.bassPc = c.bassPc;
                pushTakeEvent (e);
            }
        }
        else
        {
            beat.process (m, n, chunk, beatSettings);
            if (isRunning() && beatSettings.trainSlot < 0)
                recordHits (beatSettings, chunkStartBeat, beatsPerSample);
        }

        midi.addEvents (chunk, 0, n, start);
        start += n;
    }

    pushTakeEvents (midi, mode, beatSettings, blockStartBeat, beatsPerSample);

    // The beat loop plays after the take has been fed: it's playback, not playing.
    runLoop (midi, numSamples, beatSettings, blockStartBeat, beatsPerSample);
    samplesDone += numSamples;

    if (param (ParamIDs::passThrough) < 0.5f)
        buffer.clear();

    renderClick (buffer, blockStartBeat, beatsPerSample);
    renderPreview (buffer);

    if (virtualOut != nullptr && ! midi.isEmpty())
        virtualOut->sendBlockOfMessagesNow (midi);
    if (winVirtualOut != nullptr && ! midi.isEmpty())
        winVirtualOut->send (midi);
}

// ---------------------------------------------------------------------------
// The take
// ---------------------------------------------------------------------------
void Vox2MidiProcessor::pushTakeEvent (const TakeEvent& e)
{
    const auto scope = takeFifo.write (1);
    if (scope.blockSize1 + scope.blockSize2 == 0)
        return; // message thread not keeping up: drop
    takeBuffer[(size_t) (scope.blockSize1 > 0 ? scope.startIndex1 : scope.startIndex2)] = e;
}

void Vox2MidiProcessor::pushTakeEvents (const juce::MidiBuffer& midi, Mode mode, const BeatSettings& s,
                                        double blockStartBeat, double beatsPerSample)
{
    juce::ignoreUnused (s);
    for (const auto meta : midi)
    {
        const auto msg = meta.getMessage();
        TakeEvent e;
        e.beat = blockStartBeat + meta.samplePosition * beatsPerSample;
        e.kind = (int) mode;
        e.channel = msg.getChannel();

        if (msg.isPitchWheel())
        {
            if (mode != Mode::Melody || ! isRunning())
                continue;
            e.type = TakeEvent::Bend;
            e.value = msg.getPitchWheelValue();
            pushTakeEvent (e);
            continue;
        }
        if (! msg.isNoteOnOrOff())
            continue;

        e.note = msg.getNoteNumber();
        if (msg.isNoteOn())
        {
            if (! isRunning())
                continue;   // stopped: live MIDI only, nothing is recorded
            if (mode == Mode::Beat)
                continue;   // beat hits go in from recordHits (with their pad and where the sound started)
            e.type = TakeEvent::NoteOn;
            e.velocity = msg.getVelocity();
        }
        else
            e.type = TakeEvent::NoteOff;

        pushTakeEvent (e);
    }
}

void Vox2MidiProcessor::drainTake()
{
    const auto scope = takeFifo.read (takeFifo.getNumReady());
    for (int i = 0; i < scope.blockSize1; ++i) take.apply (takeBuffer[(size_t) (scope.startIndex1 + i)]);
    for (int i = 0; i < scope.blockSize2; ++i) take.apply (takeBuffer[(size_t) (scope.startIndex2 + i)]);
    checkTakeLimit();
}

// ---------------------------------------------------------------------------
// Beat loop
// ---------------------------------------------------------------------------
// The beat engine's hits, at the time the sound started (the MIDI goes out a
// little later, once the hit has been recognised): into the take, and into
// the loop (on the grid when quantizing).
void Vox2MidiProcessor::recordHits (const BeatSettings& s, double chunkStartBeat, double beatsPerSample)
{
    const bool overdub = param (ParamIDs::seqOverdub) > 0.5f;
    const auto q = getQuantize();
    loop.setBars (param (ParamIDs::seqBars) > 0.5f ? 4 : 2);
    for (int h = 0; h < beat.getNumHits(); ++h)
    {
        const auto& hit = beat.getHit (h);
        const double at = chunkStartBeat + hit.onset * beatsPerSample;

        TakeEvent e;
        e.type = TakeEvent::NoteOn;
        e.kind = (int) NoteKind::Beat;
        e.beat = at;
        e.channel = s.channel;
        e.note = juce::jlimit (0, 127, s.notes[(size_t) hit.slot]);
        e.velocity = hit.velocity;
        e.lane = hit.slot;
        pushTakeEvent (e);

        loop.record (q.snap (at), hit.slot, hit.velocity, overdub);
    }
}

void Vox2MidiProcessor::flushLoopNotes (juce::MidiBuffer& midi, int numSamples, bool all)
{
    for (int i = 0; i < numLoopOffs;)
    {
        const auto& o = loopOffs[(size_t) i];
        if (all || o.time < samplesDone + numSamples)
        {
            const int pos = all ? 0 : (int) juce::jlimit<juce::int64> (0, numSamples - 1, o.time - samplesDone);
            midi.addEvent (juce::MidiMessage::noteOff (o.channel, o.note), pos);
            TakeEvent e;
            e.type = TakeEvent::NoteOff;
            e.kind = (int) NoteKind::Beat;
            e.beat = loopBlockStart + pos * loopBeatsPerSample;
            e.channel = o.channel;
            e.note = o.note;
            pushTakeEvent (e);
            loopOffs[(size_t) i] = loopOffs[(size_t) --numLoopOffs];
        }
        else
            ++i;
    }
}

void Vox2MidiProcessor::runLoop (juce::MidiBuffer& midi, int numSamples, const BeatSettings& s,
                                 double blockStartBeat, double beatsPerSample)
{
    if (seqClearRequest.exchange (false))
        loop.clear();
    loop.setBars (param (ParamIDs::seqBars) > 0.5f ? 4 : 2);
    loopBlockStart = blockStartBeat;
    loopBeatsPerSample = beatsPerSample;

    const bool active = isRunning() && getMode() == Mode::Beat && s.trainSlot < 0;
    const double blockEnd = blockStartBeat + numSamples * beatsPerSample;

    // Refresh switches on at the top of the next pass (a pass half-played
    // when it was clicked keeps its notes); off is right away.
    double refreshFrom = blockStartBeat;
    if (param (ParamIDs::seqRefresh) < 0.5f)
        refreshActive.store (false);
    else if (! refreshActive.load())
    {
        const double loopBeats = loop.pattern().loopBeats();
        const double top = std::ceil (blockStartBeat / loopBeats - 1.0e-9) * loopBeats;
        if (! active || top < blockEnd)
        {
            refreshActive.store (true);
            refreshFrom = active ? top : blockStartBeat;
        }
    }

    if (! active)
        flushLoopNotes (midi, numSamples, true);
    else
    {
        const bool refresh = refreshActive.load();
        loop.advance (refreshFrom, blockEnd, refresh);

        if (param (ParamIDs::seqPlay) > 0.5f && beatsPerSample > 0.0)
        {
            const auto q = getQuantize();
            const auto length = std::max<juce::int64> (1, (juce::int64) (s.noteLengthMs * 0.001 * currentSampleRate));
            loop.forEachPlayback (blockStartBeat, blockEnd, refresh, q.on ? q.grid : 0.0, [&] (double t, int lane, int velocity)
            {
                if (lane < 0 || lane >= kNumDrumSlots) return;   // "Any" only redirects input: every lane still plays
                const int note = s.notes[(size_t) lane];
                const int pos = juce::jlimit (0, numSamples - 1, (int) ((t - blockStartBeat) / beatsPerSample));

                for (int i = 0; i < numLoopOffs; ++i)   // same note still ringing: end it first
                    if (loopOffs[(size_t) i].note == note)
                    {
                        midi.addEvent (juce::MidiMessage::noteOff (s.channel, note), pos);
                        TakeEvent off;
                        off.type = TakeEvent::NoteOff;
                        off.kind = (int) NoteKind::Beat;
                        off.beat = t;
                        off.channel = s.channel;
                        off.note = note;
                        pushTakeEvent (off);
                        loopOffs[(size_t) i] = loopOffs[(size_t) --numLoopOffs];
                        break;
                    }
                midi.addEvent (juce::MidiMessage::noteOn (s.channel, note, (juce::uint8) juce::jlimit (1, 127, velocity)), pos);

                // What the loop plays is part of the take too.
                TakeEvent e;
                e.type = TakeEvent::NoteOn;
                e.kind = (int) NoteKind::Beat;
                e.beat = t;
                e.channel = s.channel;
                e.note = note;
                e.velocity = velocity;
                e.lane = lane;
                pushTakeEvent (e);

                if (numLoopOffs < (int) loopOffs.size())
                    loopOffs[(size_t) numLoopOffs++] = { samplesDone + pos + length, note, s.channel };
            });
        }
        flushLoopNotes (midi, numSamples, false);
    }

    // A copy for the UI (skipped if the UI is reading it right now).
    const juce::SpinLock::ScopedTryLockType sl (patternLock);
    if (sl.isLocked())
        patternCopy = loop.pattern();
}

void Vox2MidiProcessor::copyPattern (SeqPattern& dest)
{
    const juce::SpinLock::ScopedLockType sl (patternLock);
    dest = patternCopy;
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
    xml->addChildElement (copyChordTimbre().toXml().release());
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

    if (auto* timbreXml = xml->getChildByName ("ChordTimbre"))
    {
        ChordTimbreData loaded;
        loaded.fromXml (*timbreXml);
        const juce::SpinLock::ScopedLockType sl (chordTimbre.lock);
        chordTimbre.data = loaded;
        xml->removeChildElement (timbreXml, true);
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
