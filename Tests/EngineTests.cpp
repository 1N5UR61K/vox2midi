// Headless checks for the detection engines, using synthetic audio.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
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

void testScaleSnap()
{
    std::cout << "Scale snapping\n";
    check (scales::snap (61.4f, 0, 1) == 62, "61.4 in C major -> D (62)");
    check (scales::snap (61.4f, 0, 0) == 61, "61.4 chromatic -> C# (61)");
    check (scales::snap (63.2f, 9, 5) == 64, "63.2 in A minor pentatonic -> E (64)");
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

// Beatbox kick vs snare that share the same mouth click. Optionally one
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
}
} // namespace

int main()
{

    testScaleSnap();
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testMelody (sr);
        testBeat (sr);
    }
    testSlide (48000.0);
    testTraining (48000.0);
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        testVocalKickSnare (sr, false);
        testVocalKickSnare (sr, true);
    }
    testSilence (48000.0);

    std::cout << (failures == 0 ? "\nALL TESTS PASSED\n" : "\nFAILURES: ") << (failures == 0 ? "" : juce::String (failures).toStdString()) << "\n";
    return failures == 0 ? 0 : 1;
}
