// End-to-end checks against the *built* plugin:
//  1. the offline converter: WAV file in -> .mid file out (read back and checked)
//  2. the VST3 loaded in a host: audio in -> MIDI out, in both modes
//
// Usage: Vox2MidiHostTests <path/to/Vox2Midi.vst3>
#include <juce_audio_utils/juce_audio_utils.h>
#include "OfflineConverter.h"
#include "TestSignals.h"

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
        req.beatMode = true;
        auto res = v2m::convertAudioFile (req);
        check (res.ok, "beat conversion: " + res.message);
        auto notes = noteOnsInMidiFile (res.midiFile);
        check (notes == drumNotes(), "beat .mid notes: " + join (notes));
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

    setParamByName (*plugin, "Mode", 1.0f);
    // Let the mode switch take effect on the next block
    auto beat = runThroughPlugin (*plugin, makeBeat (sr), channel);
    check (beat == drumNotes(), "beat mode notes: " + join (beat));
    check (channel == 10, "beat on MIDI channel 10");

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
