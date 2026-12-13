#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
#include "dsp/ChordEngine.h"
#include "dsp/WoodClick.h"
#include "dsp/NoteLengths.h"
#include "dsp/LoopSequencer.h"
#include "Take.h"
#include "WinVirtualMidi.h"

namespace v2m
{

// Parameter values (kept in this order so older saved states still load).
enum class Mode { Melody = 0, Beat = 1, Chord = 2 };

namespace ParamIDs
{
    inline constexpr const char* mode        = "mode";
    inline constexpr const char* channel     = "channel";
    inline constexpr const char* passThrough = "passThrough";
    inline constexpr const char* dynVel      = "dynVel";
    inline constexpr const char* velocity    = "velocity";

    inline constexpr const char* mGate      = "mGate";
    inline constexpr const char* mConf      = "mConf";
    inline constexpr const char* mStability = "mStability";
    inline constexpr const char* mRelease   = "mRelease";
    inline constexpr const char* mOctave    = "mOctave";
    inline constexpr const char* mBend      = "mBend";
    inline constexpr const char* mBendRange = "mBendRange";

    inline constexpr const char* cGate      = "cGate";
    inline constexpr const char* cMatch     = "cMatch";
    inline constexpr const char* cStability = "cStability";
    inline constexpr const char* cRelease   = "cRelease";
    inline constexpr const char* cOctave    = "cOctave";
    inline constexpr const char* cChannel   = "cChannel";

    inline constexpr const char* bGate      = "bGate";
    inline constexpr const char* bSens      = "bSens";
    inline constexpr const char* bRetrigger = "bRetrigger";
    inline constexpr const char* bLength    = "bLength";
    inline constexpr const char* bChannel   = "bChannel";
    inline juce::String bNote (int slot) { return "bNote" + juce::String (slot); }
    inline juce::String bIn (int slot)   { return "bIn" + juce::String (slot); }   // pad input on/off
    inline constexpr const char* mMono      = "mMono";

    inline constexpr const char* bpm        = "bpm";
    inline constexpr const char* sync       = "sync";
    inline constexpr const char* click      = "click";
    inline constexpr const char* quantize   = "quantize";
    inline constexpr const char* qGrid      = "qGrid";
    inline constexpr const char* takeLimit  = "takeLimit";

    inline constexpr const char* anyPad     = "anyPad";
    inline constexpr const char* seqBars    = "seqBars";
    inline constexpr const char* seqOverdub = "seqOverdub";
    inline constexpr const char* seqRefresh = "seqRefresh";
    inline constexpr const char* seqPlay    = "seqPlay";
}

class Vox2MidiProcessor : public juce::AudioProcessor,
                          private juce::Timer
{
public:
    Vox2MidiProcessor();
    ~Vox2MidiProcessor() override;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override  { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void*, int) override;

    // ---- Used by the editor and the offline converter ------------------------
    juce::AudioProcessorValueTreeState apvts;

    Mode getMode() const;
    void setMode (Mode);
    MelodySettings getMelodySettings() const;
    ChordSettings getChordSettings() const;
    BeatSettings getBeatSettings() const;

    MelodyEngine& getMelodyEngine() { return melody; }
    ChordEngine&  getChordEngine()  { return chord; }
    BeatEngine&   getBeatEngine()   { return beat; }

    DrumModel& getDrumModel() { return drumModel; }
    DrumModelData copyDrumModel();
    void clearTraining (int slot); // -1 = all

    std::atomic<int> trainSlot { -1 };

    // Pads: names (click to rename) and which set of 4 is shown. Kept in the state.
    juce::String getPadName (int slot) const;
    void setPadName (int slot, const juce::String&);
    int getPadSet() const;
    void setPadSet (int);
    bool isPadInputOn (int slot) const;
    void setPadInputOn (int slot, bool);

    // Chord mode's Listen: learns the instrument from single notes.
    std::atomic<bool> chordListen { false };
    ChordTimbreData copyChordTimbre();
    void clearChordTimbre();

    // ---- Audio file preview (the file browser and the waveform) --------------
    void startPreview (std::shared_ptr<const juce::AudioBuffer<float>>, double fileRate,
                       juce::int64 from, juce::int64 to, float gain);
    void stopPreview();
    bool isPreviewing() const { return previewOn.load(); }
    double getPreviewPosition() const { return previewPos.load(); }   // in file samples

    // ---- Tempo ---------------------------------------------------------------
    double getBpm() const { return effectiveBpm.load(); }   // the tempo in use (host's when synced)
    bool isSyncedToHost() const { return syncedToHost.load(); }
    bool hostHasTempo() const { return hostTempoSeen.load(); }
    void setBpm (double);                                   // the tempo used when not synced
    Quantize getQuantize() const;

    // Take clock, in quarter-note beats: follows the DAW's bar grid while it
    // plays (when synced), otherwise runs freely at the tempo. Never goes back,
    // and stands still while the transport is stopped.
    double getBeatClock() const { return beatClock.load(); }

    // ---- Transport -------------------------------------------------------------
    // In a DAW the clock runs while the DAW plays. On its own (Standalone) it
    // has its own Play/Stop. Notes are only recorded while it runs; the live
    // MIDI always goes out.
    bool isRunning() const { return running.load(); }
    bool isHostControlled() const { return hostControlled.load(); }
    void setRunning (bool r) { manualRun.store (r); }   // ignored while a DAW is in charge

    // ---- The take: every note played, kept until cleared ---------------------
    Take& getTake() { return take; }
    void drainTake();   // message thread: moves new notes from the audio thread into the take

    // Longest take, in beats at the current tempo (whole beats when quantizing).
    // When a take gets that long it is saved as .mid and a new one starts.
    double getTakeLimitBeats() const;
    static juce::StringArray takeLimitNames();
    static juce::File takesFolder();
    int getAutoSaveCount() const { return autoSaveCount; }
    juce::String getAutoSaveMessage() const { return autoSaveMessage; }

    // Where recording goes on after an edit like Crop: the next bar line while
    // running, else where Play will start.
    double getResumeBeat() const;

    // ---- Beat loop ---------------------------------------------------------------
    void copyPattern (SeqPattern& dest);       // message thread: what to draw
    void eraseLoop() { seqClearRequest.store (true); }
    bool isRefreshActive() const { return refreshActive.load(); }   // Refresh waits for the top of the loop

    bool hasVirtualMidiOut() const { return virtualOut != nullptr || winVirtualOut != nullptr; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    void timerCallback() override { drainTake(); }
    void updateClock (int numSamples, double& blockStartBeat, double& beatsPerSample);
    void mixToMono (const juce::AudioBuffer<float>&, int numIn, int start, int n);
    void renderClick (juce::AudioBuffer<float>&, double blockStartBeat, double beatsPerSample);
    void pushTakeEvents (const juce::MidiBuffer&, Mode, const BeatSettings&, double blockStartBeat, double beatsPerSample);
    void pushTakeEvent (const TakeEvent&);
    void recordHits (const BeatSettings&, double chunkStartBeat, double beatsPerSample);
    void renderPreview (juce::AudioBuffer<float>&);
    void runLoop (juce::MidiBuffer&, int numSamples, const BeatSettings&, double blockStartBeat, double beatsPerSample);
    void flushLoopNotes (juce::MidiBuffer&, int numSamples, bool all);
    void checkTakeLimit();
    float param (const char* id) const { return apvts.getRawParameterValue (id)->load(); }

    MelodyEngine melody;
    ChordEngine chord;
    BeatEngine beat;
    DrumModel drumModel;
    ChordTimbre chordTimbre;
    WoodClick click;

    juce::AudioBuffer<float> mono;
    double currentSampleRate = 44100.0;
    int lastMode = -1;

    // Tempo, clock and transport
    std::atomic<double> effectiveBpm { 120.0 }, beatClock { 0.0 };
    std::atomic<bool> syncedToHost { false }, hostTempoSeen { false };
    std::atomic<bool> running { true }, manualRun { true }, hostControlled { false };
    double takeClock = 0.0, expectedHostPpq = 0.0;
    bool followingHost = false, wasRunning = false;
    juce::int64 samplesDone = 0;

    // Audio thread -> message thread
    juce::AbstractFifo takeFifo { 4096 };
    std::vector<TakeEvent> takeBuffer = std::vector<TakeEvent> (4096);
    Take take;
    int autoSaveCount = 0;
    juce::String autoSaveMessage;

    // Beat loop (audio thread), and the copy the UI draws
    LoopSequencer loop;
    std::atomic<bool> seqClearRequest { false }, refreshActive { false };
    struct LoopOff { juce::int64 time; int note, channel; };
    std::array<LoopOff, 128> loopOffs {};
    int numLoopOffs = 0;
    double loopBlockStart = 0.0, loopBeatsPerSample = 0.0;
    juce::SpinLock patternLock;
    SeqPattern patternCopy;

    // Preview
    juce::SpinLock previewLock;
    std::shared_ptr<const juce::AudioBuffer<float>> previewBuf;
    double previewRate = 44100.0;
    juce::int64 previewFrom = 0, previewTo = 0;
    float previewGain = 1.0f;
    std::atomic<bool> previewOn { false };
    std::atomic<double> previewPos { 0.0 };

    std::unique_ptr<juce::MidiOutput> virtualOut;
    std::unique_ptr<WinVirtualMidiPort> winVirtualOut;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Vox2MidiProcessor)
};

} // namespace v2m
