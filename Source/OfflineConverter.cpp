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

ConversionResult convertAudioFile (const ConversionRequest& req, std::atomic<float>* progress)
{
    ConversionResult result;

    juce::AudioFormatManager fm;
    fm.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader (fm.createReaderFor (req.audioFile));

    if (reader == nullptr)
    {
        result.message = "Couldn't open " + req.audioFile.getFileName();
        return result;
    }

    const double sr = reader->sampleRate;
    const auto total = reader->lengthInSamples;
    const int channels = (int) std::max (1u, reader->numChannels);
    result.seconds = (double) total / sr;

    if (total <= 0 || sr <= 0)
    {
        result.message = "The file has no audio";
        return result;
    }

    MelodyEngine melody;
    BeatEngine beat;
    DrumModel model;
    model.data = req.drumModel;

    auto beatSettings = req.beat;
    beatSettings.trainSlot = -1;

    if (req.beatMode) beat.prepare (sr, &model);
    else              melody.prepare (sr);

    constexpr int block = 1024;
    juce::AudioBuffer<float> buf (channels, block);
    std::vector<float> mono (block);
    juce::MidiBuffer midi;
    juce::MidiMessageSequence seq;

    auto collect = [&] (juce::int64 offset)
    {
        for (const auto meta : midi)
        {
            auto msg = meta.getMessage();
            msg.setTimeStamp ((double) (offset + meta.samplePosition) / sr);
            seq.addEvent (msg);
        }
        midi.clear();
    };

    for (juce::int64 pos = 0; pos < total; pos += block)
    {
        const int n = (int) std::min<juce::int64> (block, total - pos);
        reader->read (&buf, 0, n, pos, true, true);

        std::fill (mono.begin(), mono.end(), 0.0f);
        for (int ch = 0; ch < channels; ++ch)
            juce::FloatVectorOperations::addWithMultiply (mono.data(), buf.getReadPointer (ch), 1.0f / (float) channels, n);

        if (req.beatMode) beat.process (mono.data(), n, midi, beatSettings);
        else              melody.process (mono.data(), n, midi, req.melody);
        collect (pos);

        if (progress != nullptr)
            progress->store ((float) ((double) (pos + n) / (double) total));
    }

    // Let trailing notes finish, then close anything still open.
    std::vector<float> silence ((size_t) block, 0.0f);
    juce::int64 pos = total;
    for (int i = 0; i < (int) (sr * 0.5) / block + 1; ++i, pos += block)
    {
        if (req.beatMode) beat.process (silence.data(), block, midi, beatSettings);
        else              melody.process (silence.data(), block, midi, req.melody);
        collect (pos);
    }
    if (req.beatMode) beat.allNotesOff (midi, 0);
    else              melody.allNotesOff (midi, 0);
    collect (pos);

    result.numNotes = midifile::countNotes (seq);
    if (result.numNotes == 0)
    {
        result.message = req.beatMode ? "No hits found. Try lowering the Gate or raising Sensitivity."
                                      : "No notes found. Try lowering the Gate or Pitch Confidence.";
        return result;
    }

    const auto name = req.audioFile.getFileNameWithoutExtension() + (req.beatMode ? " (Beat)" : " (Melody)");
    result.midiFile = midifile::write (seq, req.bpm, name);
    result.ok = result.midiFile.existsAsFile();
    result.message = result.ok ? juce::String (result.numNotes) + (req.beatMode ? " hits" : " notes") + " from "
                                     + juce::String (result.seconds, 1) + " s of audio"
                               : juce::String ("Couldn't write the MIDI file");
    return result;
}

} // namespace v2m
