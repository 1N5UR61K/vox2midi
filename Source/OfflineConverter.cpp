#include "OfflineConverter.h"
#include "MidiFileUtils.h"

namespace v2m
{

juce::String supportedAudioWildcard()
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    return fm.getWildcardForAllFormats();
}

std::shared_ptr<juce::AudioBuffer<float>> readAudioFile (const juce::File& file, double& rate, double maxSeconds)
{
    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (file));
    if (reader == nullptr || reader->sampleRate <= 0 || reader->lengthInSamples <= 0)
        return nullptr;
    rate = reader->sampleRate;
    const auto len = (int) std::min<juce::int64> (reader->lengthInSamples, (juce::int64) (maxSeconds * rate));
    auto buf = std::make_shared<juce::AudioBuffer<float>> ((int) juce::jlimit (1u, 2u, reader->numChannels), len);
    reader->read (buf.get(), 0, len, 0, true, buf->getNumChannels() > 1);
    return buf;
}

ConversionResult convertAudioFile (const ConversionRequest& req, std::atomic<float>* progress)
{
    ConversionResult result;

    // The audio: in memory already, or read from the file.
    auto audio = req.audio;
    double sr = req.audioRate;
    if (audio == nullptr)
    {
        audio = readAudioFile (req.audioFile, sr);
        if (audio == nullptr)
        {
            result.message = "Couldn't open " + req.audioFile.getFileName();
            return result;
        }
    }

    const juce::int64 len = audio->getNumSamples();
    const juce::int64 from = juce::jlimit<juce::int64> (0, len, req.from);
    const juce::int64 to = req.to < 0 ? len : juce::jlimit<juce::int64> (from, len, req.to);
    const juce::int64 total = to - from;
    const int channels = audio->getNumChannels();
    result.seconds = sr > 0 ? (double) total / sr : 0.0;

    if (total <= 0 || sr <= 0)
    {
        result.message = "The file has no audio";
        return result;
    }

    MelodyEngine melody;
    ChordEngine chord;
    BeatEngine beat;
    DrumModel model;
    model.data = req.drumModel;
    ChordTimbre timbre;
    timbre.data = req.chordTimbre;

    auto beatSettings = req.beat;
    beatSettings.trainSlot = -1;
    auto chordSettings = req.chord;
    chordSettings.listen = false;

    const bool beatMode = req.kind == NoteKind::Beat, chordMode = req.kind == NoteKind::Chord;
    if (beatMode)       beat.prepare (sr, &model);
    else if (chordMode) chord.prepare (sr, &timbre);
    else                melody.prepare (sr);

    juce::MidiBuffer midi;
    const double beatsPerSecond = juce::jlimit (20.0, 400.0, req.bpm) / 60.0;
    auto toBeat = [&] (juce::int64 sample) { return (double) sample / sr * beatsPerSecond; };

    auto runEngine = [&] (const float* x, int n, juce::int64 offset)
    {
        if (beatMode)
        {
            beat.process (x, n, midi, beatSettings);
            for (int h = 0; h < beat.getNumHits(); ++h)
            {
                const auto& hit = beat.getHit (h);
                TakeNote t;
                t.kind = NoteKind::Beat;
                t.start = toBeat (std::max<juce::int64> (0, offset + hit.onset));
                t.end = t.start + beatSettings.noteLengthMs * 0.001 * beatsPerSecond;
                t.lane = hit.slot;
                t.note = beatSettings.notes[(size_t) hit.slot];
                t.velocity = hit.velocity;
                t.channel = beatSettings.channel;
                result.notes.push_back (t);
            }
        }
        else if (chordMode)
        {
            chord.process (x, n, midi, chordSettings);
            for (int i = 0; i < chord.getNumChanges(); ++i)
            {
                const auto& c = chord.getChange (i);
                result.marks.push_back ({ toBeat (offset + c.samplePos), c.chord, c.bassPc });
            }
        }
        else
            melody.process (x, n, midi, req.melody);
    };

    constexpr int block = 1024;
    std::vector<float> mono (block);
    juce::MidiMessageSequence seq;

    auto collect = [&] (juce::int64 offset)
    {
        for (const auto meta : midi)
        {
            auto msg = meta.getMessage();
            msg.setTimeStamp ((double) (offset + meta.samplePosition) / sr);
            seq.addEvent (msg);

            // Melody / chord notes and bends for the take (beat hits come from the engine above).
            if (beatMode) continue;
            const double b = toBeat (offset + meta.samplePosition);
            if (msg.isNoteOn())
            {
                TakeNote t;
                t.kind = req.kind;
                t.start = b;
                t.note = msg.getNoteNumber();
                t.velocity = msg.getVelocity();
                t.channel = msg.getChannel();
                result.notes.push_back (t);
            }
            else if (msg.isNoteOff())
            {
                for (auto it = result.notes.rbegin(); it != result.notes.rend(); ++it)
                    if (it->isHeld() && it->note == msg.getNoteNumber() && it->channel == msg.getChannel())
                    {
                        it->end = std::max (b, it->start);
                        break;
                    }
            }
            else if (msg.isPitchWheel() && ! chordMode)
                result.bends.push_back ({ b, msg.getPitchWheelValue(), msg.getChannel() });
        }
        midi.clear();
    };

    for (juce::int64 pos = 0; pos < total; pos += block)
    {
        const int n = (int) std::min<juce::int64> (block, total - pos);
        std::fill (mono.begin(), mono.end(), 0.0f);
        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::addWithMultiply (mono.data(), audio->getReadPointer (ch, (int) (from + pos)),
                                                          req.gain / (float) channels, n);

        runEngine (mono.data(), n, pos);
        collect (pos);

        if (progress != nullptr)
            progress->store ((float) ((double) (pos + n) / (double) total));
    }

    // Let trailing notes finish, then close anything still open.
    std::vector<float> silence ((size_t) block, 0.0f);
    juce::int64 pos = total;
    for (int i = 0; i < (int) (sr * 0.5) / block + 1; ++i, pos += block)
    {
        runEngine (silence.data(), block, pos);
        collect (pos);
    }
    if (beatMode)       beat.allNotesOff (midi, 0);
    else if (chordMode) chord.allNotesOff (midi, 0);
    else                melody.allNotesOff (midi, 0);
    collect (pos);
    for (auto& t : result.notes)
        if (t.isHeld()) t.end = toBeat (pos);

    result.numNotes = midifile::countNotes (seq);
    if (result.numNotes == 0)
    {
        result.message = beatMode  ? "No hits found. Try lowering the Gate or raising Sensitivity."
                       : chordMode ? "No chords found. Try lowering the Gate or Match."
                                   : "No notes found. Try lowering the Gate or Pitch Confidence.";
        return result;
    }

    const auto name = (req.audioFile != juce::File() ? req.audioFile.getFileNameWithoutExtension() : juce::String ("Audio"))
                      + (beatMode ? " (Beat)" : chordMode ? " (Chords)" : " (Melody)");
    result.midiFile = midifile::write (seq, req.bpm, name);
    result.ok = result.midiFile.existsAsFile();
    result.message = result.ok ? juce::String (result.numNotes) + (beatMode ? " hits" : " notes") + " from "
                                     + juce::String (result.seconds, 1) + " s of audio"
                               : juce::String ("Couldn't write the MIDI file");
    return result;
}

} // namespace v2m
