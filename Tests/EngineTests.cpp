// Headless checks for the detection engines, using synthetic audio.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
#include "dsp/ChordEngine.h"
#include "dsp/AudioAnalysis.h"
#include "Take.h"
#include "MidiFileUtils.h"
#include <set>
#include "TestSignals.h"

using namespace testsig;

using namespace v2m;

namespace
{
int failures = 0;

void check (bool ok, const juce::String& what)
{
    std::cout << (ok ? "  [PASS] " : "  [FAIL] ") << what << "\n";
    if (! ok) ++failures;
}

struct Event { double time; bool on; int note; int vel; };

template <typename Engine, typename Settings>
std::vector<Event> run (Engine& engine, const std::vector<float>& audio, double sr, const Settings& s)
{
    std::vector<Event> events;
    juce::MidiBuffer buf;
    const int block = 256;
    for (int start = 0; start < (int) audio.size(); start += block)
    {
        const int n = std::min (block, (int) audio.size() - start);
        buf.clear();
        engine.process (audio.data() + start, n, buf, s);
        for (const auto m : buf)
        {
            auto msg = m.getMessage();
            if (msg.isNoteOnOrOff())
                events.push_back ({ (start + m.samplePosition) / sr, msg.isNoteOn(), msg.getNoteNumber(), msg.getVelocity() });
        }
    }
    return events;
}

void testMelody (double sr)
{
    std::cout << "Melody @ " << sr << " Hz\n";
    juce::Random rng (1);
    const std::vector<float> notes { 48, 55, 60, 62, 64, 67, 72, 76 };
    std::vector<float> audio ((size_t) (sr * (0.4 * notes.size() + 0.5)), 0.0f);
    for (size_t i = 0; i < notes.size(); ++i)
        addVoice (audio, sr, 0.1 + 0.4 * (double) i, 0.3, notes[i], 0.3f, rng);
    addNoiseFloor (audio, 0.001f, rng);

    MelodyEngine engine;
    engine.prepare (sr);
    MelodySettings s;
    auto ev = run (engine, audio, sr, s);

    std::vector<int> ons;
    double firstLatency = -1;
    for (auto& e : ev) if (e.on) { ons.push_back (e.note); if (firstLatency < 0) firstLatency = e.time - 0.1; }

    juce::String got;
    for (auto n : ons) got << n << " ";
    check ((int) ons.size() == (int) notes.size(), "note count " + juce::String ((int) ons.size()) + " (want " + juce::String ((int) notes.size()) + ") got: " + got);

    bool allMatch = ons.size() == notes.size();
    for (size_t i = 0; allMatch && i < notes.size(); ++i)
        allMatch = ons[i] == (int) notes[i];
    check (allMatch, "pitches match");

    int offs = 0;
    for (auto& e : ev) offs += e.on ? 0 : 1;
    check (offs == (int) ons.size(), "every note-on has a note-off");
    check (firstLatency >= 0 && firstLatency < 0.08, "first-note latency " + juce::String (firstLatency * 1000.0, 1) + " ms");
}

void testSlide (double sr)
{
    std::cout << "Held note with drifting pitch (no flicker)\n";
    juce::Random rng (7);
    std::vector<float> audio ((size_t) (sr * 1.2), 0.0f);
    // A note sung slightly sharp (60.45) should hold as a single note.
    addVoice (audio, sr, 0.1, 1.0, 60.45f, 0.3f, rng);
    MelodyEngine engine;
    engine.prepare (sr);
    MelodySettings s;
    auto ev = run (engine, audio, sr, s);
    int ons = 0;
    for (auto& e : ev) { ons += e.on ? 1 : 0; if (std::getenv ("V2M_DEBUG")) std::cout << "    " << e.time << (e.on ? " on " : " off ") << e.note << "\n"; }
    check (ons == 1, "single note-on, got " + juce::String (ons));
}

std::vector<int> classifyPattern (double sr, DrumModel* model, const juce::String& pattern, float var, int seed, int& countOut)
{
    juce::Random rng (seed);
    const double step = 0.22;
    std::vector<float> audio ((size_t) (sr * (step * pattern.length() + 0.5)), 0.0f);
    for (int i = 0; i < pattern.length(); ++i)
    {
        const double t = 0.1 + step * i;
        const float g = 0.25f + 0.2f * rng.nextFloat();
        switch (pattern[i])
        {
            case 'K': addKick  (audio, sr, t, g * 1.6f, rng, var); break;
            case 'S': addSnare (audio, sr, t, g, rng, var); break;
            case 'H': addHat   (audio, sr, t, g * 0.8f, rng, var); break;
            case 'k': addVocalKick  (audio, sr, t, g * 1.3f, rng, var * (rng.nextFloat() * 2 - 1)); break;
            case 's': addVocalSnare (audio, sr, t, g * 1.3f, rng, var * (rng.nextFloat() * 2 - 1)); break;
            case 'h': addVocalHat   (audio, sr, t, g * 0.9f, rng, var * (rng.nextFloat() * 2 - 1), 1.0f + 3.0f * rng.nextFloat()); break;
            default: break;
        }
    }
    addNoiseFloor (audio, 0.002f, rng);

    BeatEngine engine;
    engine.prepare (sr, model);
    BeatSettings s;
    auto ev = run (engine, audio, sr, s);

    std::vector<int> slots;
    for (auto& e : ev)
        if (e.on)
            slots.push_back (e.note == 36 ? 0 : e.note == 38 ? 1 : e.note == 42 ? 2 : 3);
    countOut = (int) slots.size();
    return slots;
}

void testBeat (double sr)
{
    std::cout << "Beat (heuristic) @ " << sr << " Hz\n";
    const juce::String pattern = "KHSHKKSHKHSHKSSH";
    int count = 0;
    auto slots = classifyPattern (sr, nullptr, pattern, 0.0f, 3, count);

    check (count == pattern.length(), "hit count " + juce::String (count) + " (want " + juce::String (pattern.length()) + ")");

    if (count == pattern.length())
    {
        int correct = 0;
        juce::String got;
        for (int i = 0; i < count; ++i)
        {
            const int want = pattern[i] == 'K' ? 0 : pattern[i] == 'S' ? 1 : 2;
            correct += slots[(size_t) i] == want ? 1 : 0;
            got << "KSHP"[slots[(size_t) i]];
        }
        check (correct >= count - 1, "classification " + juce::String (correct) + "/" + juce::String (count) + " got " + got);
    }
}

void testTraining (double sr)
{
    std::cout << "Beat (trained model) @ " << sr << " Hz\n";
    DrumModel model;

    // Train: feed each sound alone with the train slot set.
    auto train = [&] (int slot, char sound)
    {
        juce::Random rng (100 + slot);
        std::vector<float> audio ((size_t) (sr * 2.0), 0.0f);
        for (int i = 0; i < 6; ++i)
        {
            const float var = (rng.nextFloat() - 0.5f) * 0.4f;
            if (sound == 'K') addKick (audio, sr, 0.1 + 0.3 * i, 0.4f, rng, var);
            if (sound == 'S') addSnare (audio, sr, 0.1 + 0.3 * i, 0.35f, rng, var);
            if (sound == 'H') addHat (audio, sr, 0.1 + 0.3 * i, 0.3f, rng, var);
        }
        BeatEngine engine;
        engine.prepare (sr, &model);
        BeatSettings s;
        s.trainSlot = slot;
        auto ev = run (engine, audio, sr, s);
        if (std::getenv ("V2M_DEBUG")) for (auto& e : ev) if (e.on) std::cout << "    train " << sound << " " << e.time << "\n";
    };
    train (0, 'K'); train (1, 'S'); train (2, 'H');
    check (model.data.count[0] == 6 && model.data.count[1] == 6 && model.data.count[2] == 6,
           "examples captured: " + juce::String (model.data.count[0]) + "/" + juce::String (model.data.count[1]) + "/" + juce::String (model.data.count[2]));

    const juce::String pattern = "KSHKHSKKHSSH";
    int count = 0;
    auto slots = classifyPattern (sr, &model, pattern, 0.15f, 9, count);
    int correct = 0;
    for (int i = 0; i < std::min (count, pattern.length()); ++i)
        correct += slots[(size_t) i] == (pattern[i] == 'K' ? 0 : pattern[i] == 'S' ? 1 : 2) ? 1 : 0;
    check (count == pattern.length() && correct >= count - 1, "trained classification " + juce::String (correct) + "/" + juce::String (pattern.length()));

    // Serialisation round-trip
    auto xml = model.data.toXml();
    DrumModelData copy;
    copy.fromXml (*xml);
    check (copy.count == model.data.count, "model XML round-trip");
}

// Beatbox kit with hats that carry a breath puff (looks like a kick at first).
// Built-in detection and a trained model must both keep the hats apart.
void testVocalKit (double sr, bool trained)
{
    std::cout << "Beatbox kick / snare / hat with breath puffs @ " << sr << " Hz (" << (trained ? "trained" : "built-in") << ")\n";
    DrumModel model;
    if (trained)
    {
        auto train = [&] (int slot, char sound, int seed)
        {
            juce::Random rng (seed);
            std::vector<float> audio ((size_t) (sr * 3.0), 0.0f);
            for (int i = 0; i < 8; ++i)
            {
                const float var = (rng.nextFloat() - 0.5f) * 0.6f;
                const float g = 0.3f + 0.15f * rng.nextFloat();
                if (sound == 'k') addVocalKick  (audio, sr, 0.1 + 0.3 * i, g, rng, var);
                if (sound == 's') addVocalSnare (audio, sr, 0.1 + 0.3 * i, g, rng, var);
                if (sound == 'h') addVocalHat   (audio, sr, 0.1 + 0.3 * i, g, rng, var, 1.0f + 3.0f * rng.nextFloat());
            }
            addNoiseFloor (audio, 0.002f, rng);
            BeatEngine engine;
            engine.prepare (sr, &model);
            BeatSettings s;
            s.trainSlot = slot;
            run (engine, audio, sr, s);
        };
        train (0, 'k', 300); train (1, 's', 301); train (2, 'h', 302);
    }

    const juce::String pattern = "khshkhshkkhshhsh";
    int correct = 0, count = 0, total = 0, hatAsKick = 0;
    juce::String got;
    for (int seed : { 21, 22, 23 })
    {
        auto slots = classifyPattern (sr, trained ? &model : nullptr, pattern, 0.6f, seed, count);
        total += pattern.length();
        if (count != pattern.length()) { got << "(" << count << " hits) "; continue; }
        for (int i = 0; i < count; ++i)
        {
            const int want = pattern[i] == 'k' ? 0 : pattern[i] == 's' ? 1 : 2;
            correct += slots[(size_t) i] == want ? 1 : 0;
            hatAsKick += (want == 2 && slots[(size_t) i] == 0) ? 1 : 0;
            got << "KSHP"[slots[(size_t) i]];
        }
        got << " ";
    }
    check (correct >= total - (trained ? 1 : 3) && hatAsKick == 0,
           "kit " + juce::String (correct) + "/" + juce::String (total) + ", hats heard as kick: " + juce::String (hatAsKick) + "  got " + got);
}

// Beatbox kick vs snare that share the same mouth click.// Beatbox kick vs snare that share the same mouth click. Optionally one
// kick-like hit sneaks into the snare training (a stray double trigger or a
// wrong sound), which must not make kicks come out as snares.
void testVocalKickSnare (double sr, bool strayExample)
{
    std::cout << "Beatbox kick vs snare @ " << sr << " Hz" << (strayExample ? " (one stray example in snare training)" : "") << "\n";
    DrumModel model;

    auto train = [&] (int slot, const juce::String& sounds, int seed)
    {
        juce::Random rng (seed);
        std::vector<float> audio ((size_t) (sr * (0.3 * sounds.length() + 0.5)), 0.0f);
        for (int i = 0; i < sounds.length(); ++i)
        {
            const float var = (rng.nextFloat() - 0.5f) * 0.6f;
            const float g = 0.3f + 0.15f * rng.nextFloat();
            if (sounds[i] == 'k') addVocalKick  (audio, sr, 0.1 + 0.3 * i, g, rng, var);
            if (sounds[i] == 's') addVocalSnare (audio, sr, 0.1 + 0.3 * i, g, rng, var);
        }
        addNoiseFloor (audio, 0.002f, rng);
        BeatEngine engine;
        engine.prepare (sr, &model);
        BeatSettings s;
        s.trainSlot = slot;
        run (engine, audio, sr, s);
    };
    train (0, "kkkkkkkk", 200);
    train (1, strayExample ? "sssksss" : "sssssss", 201);

    const juce::String pattern = "kskkskskkssksksk";
    int correct = 0, kickAsSnare = 0, count = 0;
    juce::String got;
    for (int seed : { 11, 12, 13 })
    {
        auto slots = classifyPattern (sr, &model, pattern, 0.6f, seed, count);
        for (int i = 0; i < std::min (count, pattern.length()); ++i)
        {
            const int want = pattern[i] == 'k' ? 0 : 1;
            correct += slots[(size_t) i] == want ? 1 : 0;
            kickAsSnare += (want == 0 && slots[(size_t) i] == 1) ? 1 : 0;
            got << "KSHP"[slots[(size_t) i]];
        }
        got << " ";
    }
    const int total = pattern.length() * 3;
    check (correct >= total - 1 && kickAsSnare == 0,
           "kick/snare " + juce::String (correct) + "/" + juce::String (total) + ", kicks heard as snare: "
           + juce::String (kickAsSnare) + "  got " + got);
}

// Chords played as string-like tones, each held ~1 s. Every chord must come
// out once, with exactly its pitch classes.
struct ChordCase { const char* name; std::vector<int> notes; };

const std::vector<ChordCase>& chordCases()
{
    static const std::vector<ChordCase> c {
        { "C",     { 60, 64, 67 } },
        { "Am",    { 45, 52, 57, 60, 64 } },
        { "F",     { 53, 57, 60, 65 } },
        { "G7",    { 43, 47, 50, 53 } },
        { "Dm7",   { 50, 57, 60, 65 } },
        { "E",     { 40, 47, 52, 56, 59, 64 } },
        { "Cmaj7", { 48, 55, 59, 64 } },
        { "Bb",    { 46, 53, 58, 62 } },
        { "F#m",   { 54, 57, 61, 66 } },
        { "Dsus4", { 50, 55, 57, 62 } },
    };
    return c;
}

std::vector<float> makeChords (double sr, int seed, float gain)
{
    juce::Random rng (seed);
    const double len = 1.1;
    std::vector<float> audio ((size_t) (sr * (len * (double) chordCases().size() + 0.6)), 0.0f);
    for (size_t i = 0; i < chordCases().size(); ++i)
        for (auto n : chordCases()[i].notes)
            addTone (audio, sr, 0.1 + len * (double) i + 0.004 * rng.nextDouble(), len - 0.15, n,
                     gain * (0.8f + 0.4f * rng.nextFloat()), rng);
    addNoiseFloor (audio, 0.001f, rng);
    return audio;
}

void testChords (double sr, int seed, float gain)
{
    std::cout << "Chords @ " << sr << " Hz (take " << seed << ", level " << gain << ")\n";
    ChordEngine engine;
    engine.prepare (sr);
    ChordSettings s;
    auto ev = run (engine, makeChords (sr, seed, gain), sr, s);

    // Group note-ons that start together.
    std::vector<std::pair<double, std::set<int>>> groups;
    for (auto& e : ev)
        if (e.on)
        {
            if (groups.empty() || e.time - groups.back().first > 0.01)
                groups.push_back ({ e.time, {} });
            groups.back().second.insert (e.note % 12);
            if (std::getenv ("V2M_DEBUG")) std::cout << "    " << juce::String (e.time, 3) << " on " << e.note << "\n";
        }

    juce::String got;
    int correct = 0;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        juce::String g;
        for (auto pc : groups[i].second) g << chords::pitchClassName (pc) << ".";
        got << g << " ";
        if (i < chordCases().size())
        {
            std::set<int> want;
            for (auto n : chordCases()[i].notes) want.insert (n % 12);
            correct += groups[i].second == want ? 1 : 0;
        }
    }
    const int total = (int) chordCases().size();
    check ((int) groups.size() == total && correct == total,
           "chords " + juce::String (correct) + "/" + juce::String (total) + " (" + juce::String ((int) groups.size()) + " triggered) got: " + got);

    double latency = groups.empty() ? -1.0 : groups.front().first - 0.1;
    check (latency > 0 && latency < 0.25, "first chord latency " + juce::String (latency * 1000.0, 0) + " ms");

    int offs = 0, ons = 0;
    for (auto& e : ev) (e.on ? ons : offs)++;
    check (ons == offs, "every chord note-on has a note-off");
}

// Debug helper (V2M_CHORDDEBUG=1): what the detector hears in each chord,
// sampled every 100 ms.
void debugChordFrames (double sr)
{
    ChordEngine engine;
    engine.prepare (sr);
    ChordSettings s;
    const auto audio = makeChords (sr, 21, 0.12f);
    juce::MidiBuffer buf;
    const int block = (int) (sr * 0.1);
    for (int start = 0; start + block <= (int) audio.size(); start += block)
    {
        buf.clear();
        engine.process (audio.data() + start, block, buf, s);
        const double t = (start + block) / sr;
        const int idx = (int) ((t - 0.1) / 1.1);
        juce::String line;
        line << juce::String (t, 1) << "s [" << (idx < (int) chordCases().size() ? chordCases()[(size_t) idx].name : "-") << "] heard:";
        for (int k = 0; k < engine.lastDetection.numNotes; ++k)
            line << " " << engine.lastDetection.notes[(size_t) k] << "(" << juce::String (engine.lastDetection.weight[(size_t) k], 2) << ")";
        line << "  -> " << chords::name (engine.lastFrameChord);
        std::cout << "    " << line << "\n";
    }
}

void testChordSingleNote()
{
    std::cout << "Chord mode: a single sung note is not a chord\n";
    const double sr = 48000.0;
    juce::Random rng (4);
    std::vector<float> audio ((size_t) (sr * 2.0), 0.0f);
    addVoice (audio, sr, 0.1, 1.5, 57.0f, 0.3f, rng);
    addNoiseFloor (audio, 0.001f, rng);
    ChordEngine engine;
    engine.prepare (sr);
    auto ev = run (engine, audio, sr, ChordSettings {});
    int ons = 0;
    for (auto& e : ev) ons += e.on ? 1 : 0;
    check (ons == 0, "no chord from one voice, got " + juce::String (ons) + " notes");
}

// The take: keeping notes, quantize (applied on export, not stored), selection.
void testTake()
{
    std::cout << "Take: history, quantize, selection, export\n";
    Take take;
    auto on  = [&] (double b, int n, NoteKind k = NoteKind::Melody, int ch = 1) { take.apply ({ b, TakeEvent::NoteOn, (int) k, ch, n, 100 }); };
    auto off = [&] (double b, int n, int ch = 1) { take.apply ({ b, TakeEvent::NoteOff, 0, ch, n, 0 }); };

    on (0.1, 60); off (0.9, 60);
    on (1.05, 62); off (1.4, 62);
    on (2.0, 64);                       // still held
    check (take.count (NoteKind::Melody, false) == 3 && take.notes()[2].isHeld(), "notes kept, last one held");

    auto times = [] (const juce::MidiMessageSequence& s)
    {
        juce::String out;
        for (auto* e : s)
            if (e->message.isNoteOnOrOff())
                out << (e->message.isNoteOn() ? "+" : "-") << e->message.getNoteNumber() << "@" << juce::String (e->message.getTimeStamp(), 2) << " ";
        return out.trim();
    };

    Quantize q;
    auto raw = take.toSequence (NoteKind::Melody, false, q, 3.0);
    check (times (raw) == "+60@0.10 -60@0.90 +62@1.05 -62@1.40 +64@2.00 -64@3.00", "unquantized: " + times (raw));

    q.on = true; q.grid = 0.25;
    auto snapped = take.toSequence (NoteKind::Melody, false, q, 3.0);
    check (times (snapped) == "+60@0.00 -60@1.00 +62@1.00 -62@1.50 +64@2.00 -64@3.00", "quantized 1/16: " + times (snapped));
    check (take.notes()[0].start == 0.1, "quantize doesn't change the stored notes");

    take.notes()[1].selected = true;
    auto sel = take.toSequence (NoteKind::Melody, true, q, 3.0);
    check (times (sel) == "+62@1.00 -62@1.50", "selected only: " + times (sel));

    // Drum hits keep their length when quantized; the export starts at the bar line.
    on (6.07, 36, NoteKind::Beat, 10); off (6.17, 36, 10);
    auto drums = take.toSequence (NoteKind::Beat, false, q, 7.0);
    check (times (drums) == "+36@2.00 -36@2.10", "drum hit snapped, length kept, from bar 2: " + times (drums));

    // Two notes of the same pitch snapped onto the same spot become one.
    on (8.01, 67); off (8.03, 67); on (8.05, 67); off (8.3, 67);
    auto dup = take.toSequence (NoteKind::Melody, false, q, 9.0);
    int count67 = 0;
    for (auto* e : dup) count67 += e->message.isNoteOn() && e->message.getNoteNumber() == 67 ? 1 : 0;
    check (count67 == 1, "duplicate after quantize removed, got " + juce::String (count67));

    // Delete the selection (the held note stays).
    take.selectAll (NoteKind::Melody, true);
    take.deleteSelected (NoteKind::Melody);
    bool heldLeft = false;
    for (auto& n : take.notes()) heldLeft |= n.kind == NoteKind::Melody && n.isHeld();
    check (take.count (NoteKind::Melody, false) == 1 && heldLeft,
           "delete selected keeps the held note, left: " + juce::String (take.count (NoteKind::Melody, false)));
    check (take.count (NoteKind::Beat, false) == 1, "other kinds untouched");

    // Written file: beats -> ticks at 960 per quarter note.
    auto f = midifile::writeBeats (snapped, 100.0, "v2m take test");
    juce::MidiFile mf;
    juce::FileInputStream in (f);
    int tick62 = -1;
    if (in.openedOk() && mf.readFrom (in))
        for (int t = 0; t < mf.getNumTracks(); ++t)
            for (auto* e : *mf.getTrack (t))
                if (e->message.isNoteOn() && e->message.getNoteNumber() == 62)
                    tick62 = (int) e->message.getTimeStamp();
    check (tick62 == 960, "file: note on beat 1 is at tick " + juce::String (tick62));
    f.deleteFile();
}

// Undo / redo, duplicate, transpose, crop.
void testTakeEditing()
{
    std::cout << "Take: undo / redo, duplicate, transpose, crop\n";
    Take take;
    auto on  = [&] (double b, int n, NoteKind k = NoteKind::Melody) { take.apply ({ b, TakeEvent::NoteOn, (int) k, 1, n, 100 }); };
    auto off = [&] (double b, int n) { take.apply ({ b, TakeEvent::NoteOff, 0, 1, n, 0 }); };
    on (0.0, 60); off (1.0, 60);
    on (1.0, 62); off (2.0, 62);
    on (4.5, 64); off (5.0, 64);
    on (0.0, 36, NoteKind::Beat); off (0.1, 36);

    auto pitches = [&]
    {
        juce::String s;
        for (auto& n : take.notes()) if (n.kind == NoteKind::Melody) s << n.note << "@" << juce::String (n.start, 2) << " ";
        return s.trim();
    };
    const auto before = pitches();

    // Edit: delete the first note.
    take.notes()[0].selected = true;
    take.checkpoint (NoteKind::Melody);
    take.deleteSelected (NoteKind::Melody);
    check (take.count (NoteKind::Melody, false) == 2 && take.canUndo (NoteKind::Melody), "deleted one, can undo");
    check (! take.canUndo (NoteKind::Beat), "the beat take has its own history");

    // A note recorded after the edit must survive the undo.
    on (6.0, 67); off (6.5, 67);
    check (take.undo (NoteKind::Melody), "undo");
    check (pitches() == before + " 67@6.00", "undo brings the note back, keeps the new one: " + pitches());
    check (take.count (NoteKind::Beat, false) == 1, "undo leaves the beat take alone");
    check (take.redo (NoteKind::Melody) && take.count (NoteKind::Melody, false) == 3, "redo deletes it again: " + pitches());
    take.undo (NoteKind::Melody);

    // Duplicate the selection one bar later; the copies become the selection.
    take.selectAll (NoteKind::Melody, false);
    for (auto& n : take.notes()) n.selected = n.kind == NoteKind::Melody && n.start < 2.0;
    take.checkpoint (NoteKind::Melody);
    const int dup = take.duplicateSelected (NoteKind::Melody, 4.0);
    int selected = 0, at4 = 0;
    for (auto& n : take.notes()) { selected += n.selected ? 1 : 0; at4 += (n.kind == NoteKind::Melody && n.start == 4.0 && n.note == 60) ? 1 : 0; }
    check (dup == 2 && selected == 2 && at4 == 1, "duplicate: 2 copies a bar later, selected: " + pitches());

    // Octave up, and the edge of the MIDI range.
    take.checkpoint (NoteKind::Melody);
    take.transposeSelected (NoteKind::Melody, 12);
    bool up = false;
    for (auto& n : take.notes()) up |= n.selected && n.note == 72;
    check (up, "transpose an octave up: " + pitches());
    take.undo (NoteKind::Melody);
    take.undo (NoteKind::Melody);
    check (pitches() == before + " 67@6.00", "two undos: back to before the duplicate: " + pitches());

    // Crop to bar 2 (beats 4..8), moved to start at beat 12.
    take.checkpoint (NoteKind::Melody);
    take.crop (NoteKind::Melody, 4.0, 8.0, 12.0);
    check (pitches() == "64@12.50 67@14.00", "crop keeps bar 2, moved to beat 12: " + pitches());
    check (take.count (NoteKind::Beat, false) == 1, "crop leaves other modes alone");
    take.undo (NoteKind::Melody);
    check (pitches() == before + " 67@6.00", "crop is undoable: " + pitches());

    // A note longer than the crop is cut at its end.
    on (20.0, 70); off (30.0, 70);
    take.crop (NoteKind::Melody, 20.0, 24.0, 0.0);
    check (take.count (NoteKind::Melody, false) == 1 && std::abs (take.notes().back().end - 4.0) < 1e-9, "long note cut at the crop's end");

    // Clear (as the Clear button does it) and undo.
    take.checkpoint (NoteKind::Melody);
    take.clear (NoteKind::Melody);
    check (take.count (NoteKind::Melody, false) == 0, "cleared");
    take.undo (NoteKind::Melody);
    check (take.count (NoteKind::Melody, false) == 1, "clear is undoable");
}

// Hits are reported at the moment the sound starts, not when it was recognised.
void testOnsetTiming (double sr)
{
    std::cout << "Beat onset timing @ " << sr << " Hz\n";
    juce::Random rng (40);
    const juce::String pattern = "KSHKSHKSHKSH";
    std::vector<double> times;
    std::vector<float> audio ((size_t) (sr * 4.0), 0.0f);
    for (int i = 0; i < pattern.length(); ++i)
    {
        const double t = 0.2 + 0.3 * i + 0.013 * (i % 3);
        times.push_back (t);
        if (pattern[i] == 'K') addKick (audio, sr, t, 0.5f, rng);
        if (pattern[i] == 'S') addSnare (audio, sr, t, 0.4f, rng);
        if (pattern[i] == 'H') addHat (audio, sr, t, 0.3f, rng);
    }
    addNoiseFloor (audio, 0.001f, rng);

    BeatEngine engine;
    engine.prepare (sr, nullptr);
    BeatSettings s;
    juce::MidiBuffer buf;
    std::vector<double> onsets, fired;
    for (int start = 0; start < (int) audio.size(); start += 256)
    {
        const int n = std::min (256, (int) audio.size() - start);
        buf.clear();
        engine.process (audio.data() + start, n, buf, s);
        for (int h = 0; h < engine.getNumHits(); ++h)
        {
            onsets.push_back ((start + engine.getHit (h).onset) / sr);
            fired.push_back ((start + engine.getHit (h).samplePos) / sr);
        }
    }
    double worst = 0.0, mean = 0.0, worstFired = 0.0;
    const size_t m = std::min (onsets.size(), times.size());
    for (size_t i = 0; i < m; ++i)
    {
        worst = std::max (worst, std::abs (onsets[i] - times[i]));
        mean += (onsets[i] - times[i]) / (double) m;
        worstFired = std::max (worstFired, fired[i] - times[i]);
    }
    check (onsets.size() == times.size() && worst < 0.006,
           juce::String ((int) onsets.size()) + " hits, onset error mean " + juce::String (mean * 1000.0, 1) + " ms, worst "
           + juce::String (worst * 1000.0, 1) + " ms (MIDI goes out up to " + juce::String (worstFired * 1000.0, 1) + " ms after)");
}

// A pad whose input is off never gets a hit: kick/snare/hat go to a close pad, others are dropped.
void testPadInputOff (double sr)
{
    std::cout << "Pad input off\n";
    BeatSettings s;
    s.enabled = kAllPads & ~1u;   // kick off
    juce::Random rng (41);
    std::vector<float> audio ((size_t) (sr * 3.0), 0.0f);
    for (int i = 0; i < 8; ++i)
        (i % 2 == 0 ? addKick : addSnare) (audio, sr, 0.2 + 0.3 * i, 0.45f, rng, 0.0f);
    addNoiseFloor (audio, 0.001f, rng);
    BeatEngine engine;
    engine.prepare (sr, nullptr);
    auto ev = run (engine, audio, sr, s);
    int kicks = 0, snares = 0, ons = 0;
    for (auto& e : ev)
        if (e.on) { ++ons; kicks += e.note == 36 ? 1 : 0; snares += e.note == 38 ? 1 : 0; }
    check (kicks == 0 && ons == 8 && snares == 8, "kick input off: " + juce::String (kicks) + " kicks, " + juce::String (snares)
                                                     + " snares of " + juce::String (ons) + " hits (kicks went to the snare)");

    s.enabled = kAllPads & ~3u;   // kick and snare off: kicks go to the hat, snares to the hat
    BeatEngine e2;
    e2.prepare (sr, nullptr);
    auto ev2 = run (e2, audio, sr, s);
    int bad = 0, n2 = 0;
    for (auto& e : ev2) if (e.on) { ++n2; bad += (e.note == 36 || e.note == 38) ? 1 : 0; }
    check (bad == 0, "kick and snare off: none of the " + juce::String (n2) + " hits went to them");
}

// Mono off: each new note starts before the old one ends (legato), and still one note-off each.
void testLegato (double sr)
{
    std::cout << "Melody legato (Mono off)\n";
    juce::Random rng (42);
    const std::vector<float> notes { 60, 62, 64, 65, 67 };
    std::vector<float> audio ((size_t) (sr * 2.0), 0.0f);
    // A continuous line: every note runs straight into the next.
    for (size_t i = 0; i < notes.size(); ++i)
        addVoice (audio, sr, 0.1 + 0.3 * (double) i, 0.31, notes[i], 0.3f, rng);
    addNoiseFloor (audio, 0.001f, rng);

    for (bool mono : { true, false })
    {
        MelodyEngine engine;
        engine.prepare (sr);
        MelodySettings s;
        s.mono = mono;
        auto ev = run (engine, audio, sr, s);
        int overlaps = 0, ons = 0, offs = 0, maxHeld = 0, held = 0;
        for (auto& e : ev)
        {
            if (e.on) { ++ons; ++held; overlaps += held > 1 ? 1 : 0; }
            else { ++offs; --held; }
            maxHeld = std::max (maxHeld, held);
        }
        if (mono)
            check (ons == 5 && maxHeld == 1, "mono: 5 notes, never two at once (" + juce::String (ons) + " notes, max held " + juce::String (maxHeld) + ")");
        else
            check (ons == 5 && offs == 5 && overlaps == 4 && maxHeld == 2,
                   "legato: 5 notes, each of the 4 changes overlaps (" + juce::String (overlaps) + " overlaps, " + juce::String (offs) + " offs)");
    }
}

// Listen learns single notes (at most 5), plays nothing, and chords still come out right afterwards.
void testChordListen (double sr)
{
    std::cout << "Chord Listen\n";
    ChordTimbre timbre;
    ChordEngine engine;
    engine.prepare (sr, &timbre);
    ChordSettings s;
    s.listen = true;

    juce::Random rng (43);
    const std::vector<int> learn { 48, 52, 55, 60, 64, 67, 57 };
    std::vector<float> audio ((size_t) (sr * (0.8 * (double) learn.size() + 0.3)), 0.0f);
    for (size_t i = 0; i < learn.size(); ++i)
        addTone (audio, sr, 0.1 + 0.8 * (double) i, 0.6, learn[i], 0.25f, rng);
    addNoiseFloor (audio, 0.001f, rng);
    auto ev = run (engine, audio, sr, s);
    check (ev.empty(), "listening plays no MIDI (" + juce::String ((int) ev.size()) + " events)");
    check (engine.learnedCount.load() == (int) learn.size(), "learned every note once: " + juce::String (engine.learnedCount.load()));
    check (timbre.data.count == ChordTimbreData::kMaxExamples, "keeps the last 5: " + juce::String (timbre.data.count));

    auto xml = timbre.data.toXml();
    ChordTimbreData copy;
    copy.fromXml (*xml);
    auto byAge = [] (const ChordTimbreData& d)
    {
        juce::String s;
        for (int e = 0; e < d.count; ++e)
            s << d.notes[(size_t) ((d.next - d.count + e + 2 * ChordTimbreData::kMaxExamples) % ChordTimbreData::kMaxExamples)] << " ";
        return s;
    };
    check (copy.count == timbre.data.count && byAge (copy) == byAge (timbre.data),
           "learned notes XML round-trip: " + byAge (timbre.data) + "-> " + byAge (copy));

    // With what it learned, the chord test still passes.
    ChordEngine after;
    after.prepare (sr, &timbre);
    ChordSettings cs;
    auto ev2 = run (after, makeChords (sr, 21, 0.12f), sr, cs);
    std::vector<std::set<int>> groups;
    double last = -1.0;
    for (auto& e : ev2)
        if (e.on)
        {
            if (groups.empty() || e.time - last > 0.01) groups.push_back ({});
            last = e.time;
            groups.back().insert (e.note % 12);
        }
    int correct = 0;
    for (size_t i = 0; i < std::min (groups.size(), chordCases().size()); ++i)
    {
        std::set<int> want;
        for (auto n : chordCases()[i].notes) want.insert (n % 12);
        correct += groups[i] == want ? 1 : 0;
    }
    check ((int) groups.size() == (int) chordCases().size() && correct == (int) chordCases().size(),
           "chords after Listen: " + juce::String (correct) + "/" + juce::String ((int) chordCases().size()));
}

// Tempo (the Recursive sampler's detector) and key of a synthetic loop.
void testTempoAndKey()
{
    std::cout << "Tempo and key detection\n";
    const double sr = 44100.0;
    for (double bpm : { 92.0, 128.0, 140.0 })
    {
        juce::Random rng (44);
        const double beat = 60.0 / bpm;
        std::vector<float> audio ((size_t) (sr * beat * 32.0), 0.0f);
        for (int b = 0; b < 32; ++b)
        {
            const double t = b * beat;
            if (b % 2 == 0) addKick (audio, sr, t, 0.5f, rng);
            else            addSnare (audio, sr, t, 0.4f, rng);
            addHat (audio, sr, t + beat * 0.5, 0.2f, rng);
        }
        double conf = 0.0;
        const double got = analysis::detectTempo (audio.data(), nullptr, (int) audio.size(), sr, &conf);
        check (std::abs (got - bpm) < 0.6, "loop at " + juce::String (bpm, 0) + " BPM: heard " + juce::String (got, 2)
                                               + " (confidence " + juce::String (conf, 1) + ")");
    }

    // A melody in A minor (A C E, D F A, E G# B, A C E...), and one in Eb major.
    auto keyOf = [&] (const std::vector<std::vector<int>>& chords)
    {
        juce::Random rng (45);
        std::vector<float> audio ((size_t) (sr * 1.0 * (double) chords.size() + sr * 0.2), 0.0f);
        for (size_t i = 0; i < chords.size(); ++i)
            for (int n : chords[i])
                addTone (audio, sr, 1.0 * (double) i, 0.95, n, 0.15f, rng);
        return analysis::keyName (analysis::detectKey (audio.data(), (int) audio.size(), sr));
    };
    const auto aMinor = keyOf ({ { 45, 57, 60, 64 }, { 50, 62, 65, 69 }, { 52, 56, 59, 64 }, { 45, 57, 60, 64 }, { 53, 60, 65, 69 }, { 52, 59, 64, 68 }, { 45, 57, 64, 72 } });
    check (aMinor == "Am", "A minor progression: " + aMinor);
    const auto ebMajor = keyOf ({ { 39, 55, 58, 63 }, { 44, 56, 60, 63 }, { 46, 58, 62, 65 }, { 39, 55, 58, 63 }, { 36, 55, 60, 63 }, { 46, 58, 62, 65 }, { 39, 58, 63, 67 } });
    check (ebMajor == "Eb", "Eb major progression: " + ebMajor);
}

void testSilence (double sr)
{
    std::cout << "Silence / noise floor\n";
    juce::Random rng (5);
    std::vector<float> audio ((size_t) (sr * 2.0), 0.0f);
    addNoiseFloor (audio, 0.003f, rng);
    {
        MelodyEngine e; e.prepare (sr);
        check (run (e, audio, sr, MelodySettings{}).empty(), "melody: no notes from noise floor");
    }
    {
        BeatEngine e; e.prepare (sr, nullptr);
        check (run (e, audio, sr, BeatSettings{}).empty(), "beat: no hits from noise floor");
    }
    {
        ChordEngine e; e.prepare (sr);
        ChordSettings s;
        s.gateDb = -60.0f; // even with the gate open, noise is not a chord
        check (run (e, audio, sr, s).empty(), "chord: no chords from noise floor");
    }
}
} // namespace

void dumpFeatures()
{
    const double sr = 48000.0;
    std::vector<std::array<float, kFeatureDim + 3>> log;
    BeatEngine::debugLog = &log;
    for (char c : juce::String ("khs"))
    {
        log.clear();
        int count = 0;
        juce::String pat; for (int i = 0; i < 12; ++i) pat << c;
        classifyPattern (sr, nullptr, pat, 0.6f, 5, count);
        std::cout << "sound " << c << "\n";
        for (auto& r : log)
        {
            for (auto v : r) std::cout << juce::String (v, 2).paddedLeft (' ', 8);
            std::cout << "\n";
        }
    }
    BeatEngine::debugLog = nullptr;
}

int main()
{
    if (std::getenv ("V2M_FEAT")) { dumpFeatures(); return 0; }    if (std::getenv ("V2M_CHORDDEBUG")) { debugChordFrames (48000.0); return 0; }

    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testMelody (sr);
        testBeat (sr);
    }
    testSlide (48000.0);
    testTraining (48000.0);
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testVocalKit (sr, false);
        testVocalKit (sr, true);
    }
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testVocalKickSnare (sr, false);
        testVocalKickSnare (sr, true);
    }
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testChords (sr, 21, 0.12f);
        testChords (sr, 33, 0.3f);
    }
    testChordSingleNote();
    testTake();
    testTakeEditing();
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        testOnsetTiming (sr);
    testPadInputOff (48000.0);
    testLegato (48000.0);
    testChordListen (48000.0);
    testTempoAndKey();
    testSilence (48000.0);

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILURES: ") << (failures == 0 ? "" : juce::String (failures).toStdString()) << "\n";
    return failures == 0 ? 0 : 1;
}
