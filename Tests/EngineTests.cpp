// Headless checks for the detection engines, using synthetic audio.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
#include "dsp/ChordEngine.h"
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
    testSilence (48000.0);

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILURES: ") << (failures == 0 ? "" : juce::String (failures).toStdString()) << "\n";
    return failures == 0 ? 0 : 1;
}
