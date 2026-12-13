// Drives the real processor + editor with test audio, in (roughly) real time
// so the editor's timers run, then checks the take and saves a picture of the
// editor for each mode.
//
// Usage: Vox2MidiUiTests [output folder for the pictures]
#include <juce_audio_utils/juce_audio_utils.h>
#include "PluginProcessor.h"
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

std::vector<float> makeMelody (double sr, float gain)
{
    const std::vector<int> notes { 55, 57, 59, 60, 62, 64, 62, 60 };
    juce::Random rng (11);
    std::vector<float> a ((size_t) (sr * (0.35 * (double) notes.size() + 0.4)), 0.0f);
    for (size_t i = 0; i < notes.size(); ++i)
        addVoice (a, sr, 0.1 + 0.35 * (double) i, 0.28, (float) notes[i], gain, rng);
    addNoiseFloor (a, 0.001f * gain / 0.3f, rng);
    return a;
}

std::vector<float> makeChords (double sr)
{
    const std::vector<std::vector<int>> prog { { 48, 55, 60, 64 }, { 45, 52, 57, 60, 64 }, { 41, 48, 53, 57, 60 }, { 43, 47, 50, 53, 59 } };
    juce::Random rng (13);
    std::vector<float> a ((size_t) (sr * (1.1 * (double) prog.size() + 0.5)), 0.0f);
    for (size_t i = 0; i < prog.size(); ++i)
        for (auto n : prog[i])
            addTone (a, sr, 0.1 + 1.1 * (double) i, 0.95, n, 0.12f, rng);
    addNoiseFloor (a, 0.001f, rng);
    return a;
}

void setParam (v2m::Vox2MidiProcessor& p, const juce::String& id, float value)
{
    auto* prm = p.apvts.getParameter (id);
    prm->setValueNotifyingHost (prm->convertTo0to1 (value));
}

// Plays the audio through the processor block by block, letting the message
// loop run in between (so timers fire) at about real-time speed.
void play (v2m::Vox2MidiProcessor& p, const std::vector<float>& audio, int block)
{
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    const double sr = p.getSampleRate();
    const auto t0 = juce::Time::getMillisecondCounterHiRes();
    for (size_t pos = 0; pos < audio.size(); pos += (size_t) block)
    {
        buf.clear();
        for (int i = 0; i < block && pos + (size_t) i < audio.size(); ++i)
            buf.setSample (0, i, audio[pos + (size_t) i]), buf.setSample (1, i, audio[pos + (size_t) i]);
        midi.clear();
        p.processBlock (buf, midi);

        const double due = t0 + 1000.0 * (double) (pos + (size_t) block) / sr;
        const int wait = (int) (due - juce::Time::getMillisecondCounterHiRes());
        if (wait > 0) juce::Thread::sleep (wait);
    }
    juce::Thread::sleep (200);
}

// Runs f on the message thread and waits for it.
void onMessageThread (std::function<void()> f)
{
    juce::WaitableEvent done;
    juce::MessageManager::callAsync ([&] { f(); done.signal(); });
    done.wait();
}

// Fast (not real-time) processing; returns the MIDI note-ons with their time in seconds.
struct NoteOut { double time; int note; };
std::vector<NoteOut> feed (v2m::Vox2MidiProcessor& p, const std::vector<float>& audio, int block, bool leftOnly = false)
{
    std::vector<NoteOut> out;
    juce::AudioBuffer<float> buf (2, block);
    juce::MidiBuffer midi;
    for (size_t pos = 0; pos < audio.size(); pos += (size_t) block)
    {
        buf.clear();
        for (int i = 0; i < block && pos + (size_t) i < audio.size(); ++i)
        {
            buf.setSample (0, i, audio[pos + (size_t) i]);
            if (! leftOnly) buf.setSample (1, i, audio[pos + (size_t) i]);
        }
        midi.clear();
        p.processBlock (buf, midi);
        for (const auto m : midi)
            if (m.getMessage().isNoteOn())
                out.push_back ({ (double) (pos + (size_t) m.samplePosition) / p.getSampleRate(), m.getMessage().getNoteNumber() });
    }
    return out;
}

int loopNotes (v2m::Vox2MidiProcessor& p)
{
    v2m::SeqPattern pat;
    p.copyPattern (pat);
    int n = 0;
    for (int s = 0; s < pat.loopSteps(); ++s) n += pat.steps[(size_t) s].count;
    return n;
}

void snapshot (juce::Component& c, const juce::File& f)
{
    auto img = c.createComponentSnapshot (c.getLocalBounds());
    f.deleteFile();
    juce::FileOutputStream out (f);
    juce::PNGImageFormat().writeImageToStream (img, out);
    std::cout << "  picture: " << f.getFullPathName() << "\n";
}
} // namespace

int main (int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI gui;
    const juce::File outDir = argc > 1 ? juce::File (argv[1]) : juce::File::getSpecialLocation (juce::File::tempDirectory);

    std::unique_ptr<juce::AudioProcessor> base (createPluginFilter());
    auto& p = dynamic_cast<v2m::Vox2MidiProcessor&> (*base);
    const double sr = 48000.0;
    const int block = 480;
    p.setRateAndBufferSizeDetails (sr, block);
    p.prepareToPlay (sr, block);

    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditorIfNeeded());
    ed->setSize (1100, 760);
    ed->setVisible (true);

    auto countKind = [&p] (v2m::NoteKind k)
    {
        int n = 0;
        onMessageThread ([&] { for (auto& t : p.getTake().notes()) n += t.kind == k ? 1 : 0; });
        return n;
    };
    auto shot = [&] (const char* name) { onMessageThread ([&] { snapshot (*ed, outDir.getChildFile (name)); }); };

    // The "audio thread": plays the test audio while the message loop runs on main.
    juce::Thread::launch ([&]
    {
        std::cout << "Melody through processor + editor\n";
        p.setMode (v2m::Mode::Melody);
        play (p, makeMelody (sr, 0.3f), block);
        check (countKind (v2m::NoteKind::Melody) == 8, "melody take has " + juce::String (countKind (v2m::NoteKind::Melody)) + " notes (want 8)");
        shot ("v2m_ui_melody.png");

        std::cout << "Quiet melody (-40 dBFS peaks)\n";
        onMessageThread ([&] { p.getTake().clear(); });
        play (p, makeMelody (sr, 0.01f), block);
        check (countKind (v2m::NoteKind::Melody) == 8, "quiet melody take has " + juce::String (countKind (v2m::NoteKind::Melody)) + " notes (want 8)");

        std::cout << "Chords through processor + editor\n";
        p.setMode (v2m::Mode::Chord);
        play (p, makeChords (sr), block);
        check (countKind (v2m::NoteKind::Chord) >= 12, "chord take has " + juce::String (countKind (v2m::NoteKind::Chord)) + " notes");
        int marks = 0;
        onMessageThread ([&] { marks = (int) p.getTake().chordMarks().size(); });
        check (marks >= 4, "chord marks: " + juce::String (marks));
        shot ("v2m_ui_chord.png");

        // ---- Mic on input 1 only, quiet: the empty input 2 must not halve the level
        std::cout << "Quiet melody on the left input only\n";
        p.setMode (v2m::Mode::Melody);
        onMessageThread ([&] { p.getTake().clear(); });
        feed (p, makeMelody (sr, 0.012f), block, true);
        onMessageThread ([&] { p.drainTake(); });
        check (countKind (v2m::NoteKind::Melody) == 8, "left-only quiet melody: " + juce::String (countKind (v2m::NoteKind::Melody)) + " notes (want 8)");

        // ---- Beat loop: record one pass, then silence plays it back
        std::cout << "Beat loop\n";
        setParam (p, v2m::ParamIDs::bpm, 120.0f);
        setParam (p, v2m::ParamIDs::seqBars, 0.0f);
        setParam (p, v2m::ParamIDs::seqOverdub, 0.0f);
        setParam (p, v2m::ParamIDs::seqRefresh, 0.0f);
        setParam (p, v2m::ParamIDs::seqPlay, 1.0f);
        setParam (p, v2m::ParamIDs::click, 0.0f);
        p.setMode (v2m::Mode::Beat);
        p.eraseLoop();
        feed (p, std::vector<float> ((size_t) (sr * 0.1), 0.0f), block);   // mode change settles

        // Wait for the top of a loop (8 beats = 4 s at 120), then 4 kicks a beat apart.
        const double loopSec = 4.0;
        const double now = p.getBeatClock() * 0.5;
        const double toTop = loopSec - std::fmod (now, loopSec);
        feed (p, std::vector<float> ((size_t) (sr * toTop), 0.0f), block);
        std::vector<float> pass ((size_t) (sr * loopSec), 0.0f);
        juce::Random rng (5);
        for (int i = 0; i < 4; ++i)
            addVocalKick (pass, sr, 0.1 + 1.0 * i, 0.4f, rng);
        const auto live = feed (p, pass, block);
        check (loopNotes (p) == 4, "loop has " + juce::String (loopNotes (p)) + " notes after one pass (want 4)");

        const auto back = feed (p, std::vector<float> ((size_t) (sr * loopSec), 0.0f), block);
        bool timesOk = back.size() == 4 && live.size() >= 4;
        for (size_t i = 0; timesOk && i < 4; ++i)
            timesOk = std::abs (back[i].time - live[i].time) < 0.02;
        check (timesOk && back.size() == 4, "silent pass plays the 4 kicks back on time (" + juce::String ((int) back.size()) + " notes)");

        // Replace: a pass with 2 snares at new places; with overdub off they replace only their own steps.
        std::vector<float> pass2 ((size_t) (sr * loopSec), 0.0f);
        addVocalSnare (pass2, sr, 0.6, 0.4f, rng);
        addVocalSnare (pass2, sr, 2.1, 0.4f, rng);   // same step as the 3rd kick
        feed (p, pass2, block);
        check (loopNotes (p) == 5, "replace: 4 kicks - 1 replaced + 2 snares = " + juce::String (loopNotes (p)) + " (want 5)");

        // Overdub: the same pass again adds to the same steps.
        setParam (p, v2m::ParamIDs::seqOverdub, 1.0f);
        feed (p, pass2, block);
        check (loopNotes (p) == 7, "overdub adds: " + juce::String (loopNotes (p)) + " (want 7)");
        setParam (p, v2m::ParamIDs::seqOverdub, 0.0f);

        // Refresh: a silent pass erases everything and plays nothing back.
        setParam (p, v2m::ParamIDs::seqRefresh, 1.0f);
        const auto refreshOut = feed (p, std::vector<float> ((size_t) (sr * (loopSec + 0.2)), 0.0f), block);
        check (loopNotes (p) == 0 && refreshOut.empty(), "refresh: silent pass leaves " + juce::String (loopNotes (p)) + " notes, played " + juce::String ((int) refreshOut.size()));
        setParam (p, v2m::ParamIDs::seqRefresh, 0.0f);

        // Erase
        feed (p, pass, block);
        p.eraseLoop();
        feed (p, std::vector<float> ((size_t) block, 0.0f), block);
        check (loopNotes (p) == 0, "erase all");

        // 8 notes per step at most, oldest replaced
        setParam (p, v2m::ParamIDs::seqOverdub, 1.0f);
        for (int k = 0; k < 10; ++k)
        {
            std::vector<float> one ((size_t) (sr * loopSec), 0.0f);
            addVocalKick (one, sr, 0.1, 0.4f, rng);
            feed (p, one, block);
        }
        check (loopNotes (p) == 8, "overdub caps a step at 8 notes: " + juce::String (loopNotes (p)));
        setParam (p, v2m::ParamIDs::seqOverdub, 0.0f);
        p.eraseLoop();

        // Any: only the input goes to the Any pad; what the other pads recorded keeps playing.
        {
            const double t0 = p.getBeatClock() * 0.5;
            feed (p, std::vector<float> ((size_t) (sr * (loopSec - std::fmod (t0, loopSec))), 0.0f), block);
            feed (p, pass, block);                                  // 4 kicks on the kick lane
            setParam (p, v2m::ParamIDs::anyPad, 2.0f);              // Any -> Snare
            std::vector<float> anyPass ((size_t) (sr * loopSec), 0.0f);
            addVocalKick (anyPass, sr, 0.6, 0.4f, rng);             // a kick sound at a new step
            feed (p, anyPass, block);
            const auto bs = p.getBeatSettings();
            const auto anyBack = feed (p, std::vector<float> ((size_t) (sr * loopSec), 0.0f), block);
            int kicks = 0, snares = 0;
            for (auto& n : anyBack) { kicks += n.note == bs.notes[0] ? 1 : 0; snares += n.note == bs.notes[1] ? 1 : 0; }
            check (kicks == 4 && snares == 1, "Any: kick lane still plays " + juce::String (kicks)
                                              + " (want 4), the new hit went to snare " + juce::String (snares) + " (want 1)");
            setParam (p, v2m::ParamIDs::anyPad, 0.0f);
            p.eraseLoop();
        }

        // ---- Stop: nothing recorded, the clock stands still
        std::cout << "Transport\n";
        onMessageThread ([&] { p.drainTake(); p.getTake().clear(); });
        p.setRunning (false);
        feed (p, std::vector<float> ((size_t) block, 0.0f), block);
        const double stoppedAt = p.getBeatClock();
        const auto liveWhileStopped = feed (p, pass, block);
        onMessageThread ([&] { p.drainTake(); });
        check (p.getBeatClock() == stoppedAt && countKind (v2m::NoteKind::Beat) == 0 && liveWhileStopped.size() >= 4,
               "stopped: clock still, live MIDI out (" + juce::String ((int) liveWhileStopped.size()) + "), take empty");
        p.setRunning (true);
        feed (p, std::vector<float> ((size_t) block, 0.0f), block);
        check (std::fmod (p.getBeatClock(), 16.0) < 0.1, "play starts at the top of the loop (clock " + juce::String (p.getBeatClock(), 2) + ")");

        // ---- Take length: 11 s at 120 BPM = 22 beats; save + new take
        std::cout << "Take length\n";
        const auto dir = juce::File::getSpecialLocation (juce::File::tempDirectory).getChildFile ("v2m_takes_test");
        dir.deleteRecursively();
        _putenv_s ("V2M_TAKES_DIR", dir.getFullPathName().toRawUTF8());
        setParam (p, v2m::ParamIDs::takeLimit, 0.0f);
        setParam (p, v2m::ParamIDs::quantize, 1.0f);
        const int saves = p.getAutoSaveCount();
        std::vector<float> long1 ((size_t) (sr * 12.0), 0.0f);
        for (int i = 0; i < 11; ++i) addVocalKick (long1, sr, 0.2 + 1.0 * i, 0.4f, rng);
        feed (p, long1, block);
        onMessageThread ([&] { p.drainTake(); });
        const int files = dir.getNumberOfChildFiles (juce::File::findFiles, "*.mid");
        check (p.getAutoSaveCount() == saves + 1 && files == 1, "11 s take saved (" + juce::String (files) + " file) and a new one started");
        check (std::abs (p.getTakeLimitBeats() - 22.0) < 1.0e-9, "limit on the closest beat when quantized: " + juce::String (p.getTakeLimitBeats()));
        setParam (p, v2m::ParamIDs::takeLimit, 5.0f);
        setParam (p, v2m::ParamIDs::quantize, 0.0f);
        dir.deleteRecursively();

        // ---- Click: quiet and short
        std::cout << "Click\n";
        setParam (p, v2m::ParamIDs::passThrough, 0.0f);
        setParam (p, v2m::ParamIDs::click, 1.0f);
        {
            juce::AudioBuffer<float> buf (2, block);
            juce::MidiBuffer midi;
            float peak = 0.0f;
            for (int b = 0; b < (int) (sr * 2.0) / block; ++b)
            {
                buf.clear();
                p.processBlock (buf, midi);
                peak = std::max (peak, buf.getMagnitude (0, 0, block));
            }
            check (peak > 0.03f && peak < 0.2f, "click peak " + juce::String (peak, 3) + " (quiet, still audible)");
        }
        setParam (p, v2m::ParamIDs::click, 0.0f);
        setParam (p, v2m::ParamIDs::passThrough, 1.0f);

        // A picture of the beat page with a loop in it (4 bars)
        setParam (p, v2m::ParamIDs::seqBars, 1.0f);
        p.eraseLoop();
        {
            std::vector<float> groove ((size_t) (sr * 8.0), 0.0f);
            for (int i = 0; i < 16; ++i)
            {
                const double t = 0.05 + 0.5 * i;
                if (i % 4 == 0) addVocalKick (groove, sr, t, 0.4f, rng);
                else if (i % 4 == 2) addVocalSnare (groove, sr, t, 0.4f, rng);
                else addVocalHat (groove, sr, t, 0.35f, rng, 0.0f, 1.0f);
            }
            play (p, groove, block);
        }
        shot ("v2m_ui_beat.png");

        juce::MessageManager::getInstance()->stopDispatchLoop();
    });
    juce::MessageManager::getInstance()->runDispatchLoop();
    ed.reset();
    p.releaseResources();
    std::cout << (failures == 0 ? "\nALL UI TESTS PASSED\n" : "\nUI TEST FAILURES: " + std::to_string (failures) + "\n");
    return failures == 0 ? 0 : 1;
}
