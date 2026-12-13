#include "MidiFileUtils.h"

namespace v2m::midifile
{

juce::File outputFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("Vox2Midi");
    dir.createDirectory();
    return dir;
}

int countNotes (const juce::MidiMessageSequence& sequence)
{
    int n = 0;
    for (auto* e : sequence)
        n += e->message.isNoteOn() ? 1 : 0;
    return n;
}

static juce::File writeTicks (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName, double ticksPerUnit);

juce::File write (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName)
{
    bpm = juce::jlimit (20.0, 400.0, bpm > 0 ? bpm : 120.0);
    return writeTicks (sequence, bpm, baseName, 960.0 * bpm / 60.0);
}

juce::File writeBeats (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName)
{
    bpm = juce::jlimit (20.0, 400.0, bpm > 0 ? bpm : 120.0);
    return writeTicks (sequence, bpm, baseName, 960.0);
}

static juce::File writeTicks (const juce::MidiMessageSequence& sequence, double bpm, const juce::String& baseName, double ticksPerUnit)
{
    constexpr int ppq = 960;

    juce::MidiMessageSequence track;
    track.addEvent (juce::MidiMessage::textMetaEvent (3, baseName), 0.0);
    track.addEvent (juce::MidiMessage::tempoMetaEvent ((int) std::lround (60000000.0 / bpm)), 0.0);
    track.addEvent (juce::MidiMessage::timeSignatureMetaEvent (4, 4), 0.0);

    for (auto* e : sequence)
    {
        auto m = e->message;
        m.setTimeStamp (std::round (std::max (0.0, m.getTimeStamp()) * ticksPerUnit));
        track.addEvent (m);
    }
    track.updateMatchedPairs();

    const double end = track.getEndTime();
    track.addEvent (juce::MidiMessage::endOfTrack(), end);

    juce::MidiFile file;
    file.setTicksPerQuarterNote (ppq);
    file.addTrack (track);

    auto safeName = juce::File::createLegalFileName (baseName.isEmpty() ? juce::String ("Vox2Midi") : baseName);
    auto target = outputFolder().getNonexistentChildFile (safeName, ".mid", false);

    juce::FileOutputStream out (target);
    if (! out.openedOk() || ! file.writeTo (out))
        return {};

    out.flush();
    return target;
}

} // namespace v2m::midifile
