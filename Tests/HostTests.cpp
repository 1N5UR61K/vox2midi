// End-to-end checks against the *built* plugin:
//  1. the offline converter: WAV file in -> .mid file out (read back and checked)
//  2. the VST3 loaded in a host: audio in -> MIDI out, in both modes
//
// Usage: Vox2MidiHostTests <path/to/Vox2Midi.vst3>
#include <juce_audio_utils/juce_audio_utils.h>
#include "OfflineConverter.h"
#include "TestSignals.h"
#include <set>

using namespace testsig;

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  [PASS] " : "  [FAIL] ") << what << "\n";
    if (! ok) ++failures;
}

const std::vector<int> melodyNotes { 55, 57, 59, 60, 62, 64, 62, 60 };
const juce::String beatPattern = "KHSHKKSHKHSH";

std::vector<float> makeMelody (double sr)
{
    juce::Random rng (11);
    std::vector<float> a ((size_t) (sr * (0.35 * (double) melodyNotes.size() + 0.4)), 0.0f);
    for (size_t i = 0; i < melodyNotes.size(); ++i)
        addVoice (a, sr, 0.1 + 0.35 * (double) i, 0.28, (float) melodyNotes[i], 0.3f, rng);
    addNoiseFloor (a, 0.001f, rng);
    return a;
}

std::vector<float> makeBeat (double sr)
{
    juce::Random rng (12);
    std::vector<float> a ((size_t) (sr * (0.22 * beatPattern.length() + 0.4)), 0.0f);
    for (int i = 0; i < beatPattern.length(); ++i)
    {
        const double t = 0.1 + 0.22 * i;
        if (beatPattern[i] == 'K') addKick (a, sr, t, 0.6f, rng);
        if (beatPattern[i] == 'S') addSnare (a, sr, t, 0.35f, rng);
        if (beatPattern[i] == 'H') addHat (a, sr, t, 0.3f, rng);
    }
    addNoiseFloor (a, 0.002f, rng);
    return a;
}

// C, Am, F, G7 as string-like tones, ~1 s each.
const std::vector<std::vector<int>> chordProgression { { 48, 55, 60, 64 }, { 45, 52, 57, 60, 64 }, { 41, 48, 53, 57, 60 }, { 43, 47, 50, 53, 59 } };

std::vector<float> makeChordAudio (double sr)
{
    juce::Random rng (13);
    std::vector<float> a ((size_t) (sr * (1.1 * (double) chordProgression.size() + 0.5)), 0.0f);
    for (size_t i = 0; i < chordProgression.size(); ++i)
        for (auto n : chordProgression[i])
            addTone (a, sr, 0.1 + 1.1 * (double) i, 0.95, n, 0.12f, rng);
    addNoiseFloor (a, 0.001f, rng);
    return a;
}

// The pitch classes of each group of notes that start together.
std::vector<std::set<int>> chordGroups (const juce::MidiMessageSequence& seq)
{
    std::vector<std::set<int>> groups;
    double last = -1.0;
    for (auto* e : seq)
        if (e->message.isNoteOn())
        {
            if (groups.empty() || e->message.getTimeStamp() - last > 0.01)
                groups.push_back ({});
            last = e->message.getTimeStamp();
            groups.back().insert (e->message.getNoteNumber() % 12);
        }
    return groups;
}

std::vector<std::set<int>> wantedChordGroups()
{
    std::vector<std::set<int>> want;
    for (auto& c : chordProgression)
    {
        std::set<int> s;
        for (auto n : c) s.insert (n % 12);
        want.push_back (s);
    }
    return want;
}

juce::File writeWav (const std::vector<float>& a, double sr, const juce::String& name)
{
    auto f = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile (name);
    f.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::AudioFormatWriter> w (wav.createWriterFor (new juce::FileOutputStream (f), sr, 1, 24, {}, 0));
    const float* chans[] { a.data() };
    w->writeFromFloatArrays (chans, 1, (int) a.size());
    return f;
}

std::vector<int> noteOnsInMidiFile (const juce::File& f)
{
    juce::MidiFile mf;
    juce::FileInputStream in (f);
    std::vector<int> notes;
    if (! in.openedOk() || ! mf.readFrom (in))
        return notes;
    for (int t = 0; t < mf.getNumTracks(); ++t)
        for (auto* e : *mf.getTrack (t))
            if (e->message.isNoteOn())
                notes.push_back (e->message.getNoteNumber());
    return notes;
}

juce::String join (const std::vector<int>& v)
{
    juce::String s;
    for (auto n : v) s << n << " ";
    return s.trim();
}

std::vector<int> drumNotes()
{
    std::vector<int> want;
    for (auto c : beatPattern)
        want.push_back (c == 'K' ? 36 : c == 'S' ? 38 : 42);
    return want;
}

void testOfflineConverter()
{
    std::cout << "Offline converter (WAV -> .mid)\n";
    const double sr = 44100.0;

    {
        v2m::ConversionRequest req;
        req.audioFile = writeWav (makeMelody (sr), sr, "v2m_test_melody.wav");
        req.bpm = 100.0;
        auto res = v2m::convertAudioFile (req);
        check (res.ok, "melody conversion: " + res.message);
        auto notes = noteOnsInMidiFile (res.midiFile);
        check (notes == melodyNotes, "melody .mid notes: " + join (notes));
    }
    {
        v2m::ConversionRequest req;
        req.audioFile = writeWav (makeBeat (sr), sr, "v2m_test_beat.wav");
        req.kind = v2m::NoteKind::Beat;
        auto res = v2m::convertAudioFile (req);
        check (res.ok, "beat conversion: " + res.message);
        auto notes = noteOnsInMidiFile (res.midiFile);
        check (notes == drumNotes(), "beat .mid notes: " + join (notes));
    }
    {
        v2m::ConversionRequest req;
        req.audioFile = writeWav (makeChordAudio (sr), sr, "v2m_test_chords.wav");
        req.kind = v2m::NoteKind::Chord;
        auto res = v2m::convertAudioFile (req);
        check (res.ok, "chord conversion: " + res.message);
        juce::MidiFile mf;
        juce::FileInputStream in (res.midiFile);
        juce::MidiMessageSequence all;
        if (in.openedOk() && mf.readFrom (in))
            for (int t = 0; t < mf.getNumTracks(); ++t) all.addSequence (*mf.getTrack (t), 0.0);
        all.sort();
        check (chordGroups (all) == wantedChordGroups(), "chord .mid: C Am F G7 (" + juce::String ((int) chordGroups (all).size()) + " chords)");
    }
}

std::vector<int> runThroughPlugin (juce::AudioPluginInstance& p, const std::vector<float>& audio, int& channelOut)
{
    const int block = 512;
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    std::vector<int> notes;
    int held = 0;
    for (size_t start = 0; start < audio.size(); start += block)
    {
        const int n = (int) std::min<size_t> (block, audio.size() - start);
        buf.clear();
        for (int ch = 0; ch < 2; ++ch)
            buf.copyFrom (ch, 0, audio.data() + start, n);
        midi.clear();
        juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
        p.processBlock (view, midi);
        for (const auto m : midi)
        {
            const auto msg = m.getMessage();
            if (msg.isNoteOn()) { notes.push_back (msg.getNoteNumber()); channelOut = msg.getChannel(); ++held; }
            else if (msg.isNoteOff()) --held;
        }
    }
    return notes;
}

void setParamByName (juce::AudioPluginInstance& p, const juce::String& name, float normalisedValue)
{
    for (auto* param : p.getParameters())
        if (param->getName (64) == name)
        {
            param->setValueNotifyingHost (normalisedValue);
            return;
        }
    std::cout << "  (parameter " << name << " not found)\n";
}

void testVst3 (const juce::String& path)
{
    std::cout << "VST3 hosted: " << path << "\n";
    juce::AudioPluginFormatManager fm;
    fm.addFormat (new juce::VST3PluginFormat());

    juce::OwnedArray<juce::PluginDescription> found;
    juce::VST3PluginFormat vst3;
    vst3.findAllTypesForFile (found, path);
    check (found.size() == 1, "plugin found in bundle");
    if (found.isEmpty()) return;

    const auto& desc = *found[0];
    check (desc.isInstrument == false, "registers as an effect");

    juce::String err;
    const double sr = 48000.0;
    auto plugin = fm.createPluginInstance (desc, sr, 512, err);
    check (plugin != nullptr, "instantiates " + err);
    if (plugin == nullptr) return;

    check (plugin->producesMidi(), "reports MIDI output");

    plugin->enableAllBuses();
    plugin->prepareToPlay (sr, 512);

    int channel = 0;
    auto melody = runThroughPlugin (*plugin, makeMelody (sr), channel);
    check (melody == melodyNotes, "melody mode notes: " + join (melody));
    check (channel == 1, "melody on MIDI channel 1");

    setParamByName (*plugin, "Mode", 0.5f);   // Melody, Beat, Chord
    // Let the mode switch take effect on the next block
    auto beat = runThroughPlugin (*plugin, makeBeat (sr), channel);
    check (beat == drumNotes(), "beat mode notes: " + join (beat));
    check (channel == 10, "beat on MIDI channel 10");

    // Chord mode
    {
        setParamByName (*plugin, "Mode", 1.0f);
        const int block = 512;
        const auto audio = makeChordAudio (sr);
        juce::AudioBuffer<float> buf (2, block);
        juce::MidiBuffer midi;
        juce::MidiMessageSequence seq;
        for (size_t start = 0; start < audio.size(); start += block)
        {
            const int n = (int) std::min<size_t> (block, audio.size() - start);
            buf.clear();
            for (int ch = 0; ch < 2; ++ch) buf.copyFrom (ch, 0, audio.data() + start, n);
            midi.clear();
            juce::AudioBuffer<float> view (buf.getArrayOfWritePointers(), 2, n);
            plugin->processBlock (view, midi);
            for (const auto m : midi)
            {
                auto msg = m.getMessage();
                msg.setTimeStamp ((double) (start + (size_t) m.samplePosition) / sr);
                seq.addEvent (msg);
            }
        }
        check (chordGroups (seq) == wantedChordGroups(), "chord mode: C Am F G7 (" + juce::String ((int) chordGroups (seq).size()) + " chords)");
        setParamByName (*plugin, "Mode", 0.5f);
        runThroughPlugin (*plugin, std::vector<float> ((size_t) sr / 2, 0.0f), channel); // back to beat mode
    }

    // Metronome and transport. The DAW's transport is in charge: stopped =
    // the clock stands still and there's no click; playing at 100 BPM = a
    // click every 0.6 s. (Input muted, so the output is only the click.)
    {
        struct TestPlayHead : juce::AudioPlayHead
        {
            bool playing = false;
            double ppq = 0.0;
            juce::Optional<PositionInfo> getPosition() const override
            {
                PositionInfo info;
                info.setBpm (100.0);
                info.setIsPlaying (playing);
                info.setPpqPosition (ppq);
                info.setTimeSignature (juce::AudioPlayHead::TimeSignature {});
                return info;
            }
        } head;
        plugin->setPlayHead (&head);

        setParamByName (*plugin, "Audio Pass-Through", 0.0f);
        setParamByName (*plugin, "Click", 1.0f);
        const int block = 480;
        juce::AudioBuffer<float> buf (2, block);
        juce::MidiBuffer midi;

        auto clicks = [&] (double seconds)
        {
            std::vector<double> onsets;
            bool loud = false;
            for (int b = 0; b < (int) (sr * seconds) / block; ++b)
            {
                buf.clear();
                midi.clear();
                plugin->processBlock (buf, midi);
                if (head.playing) head.ppq += block / sr * 100.0 / 60.0;
                for (int i = 0; i < block; ++i)
                {
                    const bool now = std::abs (buf.getSample (0, i)) > 0.02f;
                    if (now && ! loud) onsets.push_back ((b * block + i) / sr);
                    if (now) loud = true;
                    else if (loud && i % 64 == 0 && buf.getMagnitude (0, i, std::min (64, block - i)) < 0.001f) loud = false;
                }
            }
            return onsets;
        };

        const auto stopped = clicks (1.5);
        check (stopped.empty(), "DAW stopped: no click (" + juce::String ((int) stopped.size()) + ")");

        head.playing = true;
        const auto onsets = clicks (3.0);
        bool even = onsets.size() >= 4;
        for (size_t i = 1; i < onsets.size(); ++i)
            even = even && std::abs ((onsets[i] - onsets[i - 1]) - 0.6) < 0.01;
        juce::String got;
        for (auto t : onsets) got << juce::String (t, 3) << " ";
        check (even, "DAW playing at 100 BPM: click every 0.6 s: " + got);

        plugin->setPlayHead (nullptr);
        setParamByName (*plugin, "Click", 0.0f);
        setParamByName (*plugin, "Audio Pass-Through", 1.0f);
    }
    // State round trip keeps the mode
    juce::MemoryBlock state;
    plugin->getStateInformation (state);
    auto second = fm.createPluginInstance (desc, sr, 512, err);
    second->setStateInformation (state.getData(), (int) state.getSize());
    second->prepareToPlay (sr, 512);
    auto beat2 = runThroughPlugin (*second, makeBeat (sr), channel);
    check (beat2 == drumNotes(), "restored instance is still in beat mode");

    plugin->releaseResources();
    second->releaseResources();
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;

    testOfflineConverter();
    if (argc > 1)
        testVst3 (argv[1]);

    std::cout << (failures == 0 ? "\nALL HOST TESTS PASSED\n" : "\nHOST TEST FAILURES\n");
    return failures == 0 ? 0 : 1;
}
