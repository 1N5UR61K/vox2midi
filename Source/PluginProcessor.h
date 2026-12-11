#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_audio_devices/juce_audio_devices.h>
#include "dsp/MelodyEngine.h"
#include "dsp/BeatEngine.h"
#include "WinVirtualMidi.h"

namespace v2m
{

enum class Mode { Melody = 0, Beat = 1 };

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
    inline constexpr const char* mKey       = "mKey";
    inline constexpr const char* mScale     = "mScale";
    inline constexpr const char* mBend      = "mBend";
    inline constexpr const char* mBendRange = "mBendRange";

    inline constexpr const char* bGate      = "bGate";
    inline constexpr const char* bSens      = "bSens";
    inline constexpr const char* bRetrigger = "bRetrigger";
    inline constexpr const char* bLength    = "bLength";
    inline constexpr const char* bChannel   = "bChannel";
    inline juce::String bNote (int slot) { return "bNote" + juce::String (slot); }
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
    BeatSettings getBeatSettings() const;

    MelodyEngine& getMelodyEngine() { return melody; }
    BeatEngine&   getBeatEngine()   { return beat; }

    DrumModel& getDrumModel() { return drumModel; }
    DrumModelData copyDrumModel();
    void clearTraining (int slot); // -1 = all

    std::atomic<int> trainSlot { -1 };
    double getHostBpm() const { return hostBpm.load(); }

    // Beat hits for the editor's sequencer view (audio thread -> FIFO -> message thread).
    // Positions are in quarter-note beats: the DAW's song position while it plays,
    // otherwise a free-running clock at the current tempo.
    struct BeatHit { int slot; float velocity; double beat; };
    int popBeatHits (BeatHit* dest, int maxHits);
    double getBeatClock() const { return beatClock.load(); }

    // Live recording of the generated MIDI (drag it out when done).
    void startRecording();
    juce::File stopRecording(); // returns the written .mid (or an invalid File if empty)
    bool isRecording() const { return recording.load(); }
    double getRecordingSeconds() const;

    bool hasVirtualMidiOut() const { return virtualOut != nullptr || winVirtualOut != nullptr; }

    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();

private:
    void timerCallback() override;
    void drainRecordFifo();

    MelodyEngine melody;
    BeatEngine beat;
    DrumModel drumModel;

    juce::AudioBuffer<float> mono;
    double currentSampleRate = 44100.0;
    int lastMode = -1;
    std::atomic<double> hostBpm { 120.0 };

    void pushBeatHits (const juce::MidiBuffer& chunk, const BeatSettings&, double chunkStartBeat, double beatsPerSample);
    juce::AbstractFifo hitFifo { 512 };
    std::array<BeatHit, 512> hitBuffer {};
    std::atomic<double> beatClock { 0.0 };
    double freeRunningBeats = 0.0;

    // Recording: audio thread -> FIFO -> message thread
    struct RecEvent { juce::int64 time; juce::uint8 bytes[3]; int size; };
    juce::AbstractFifo recFifo { 4096 };
    std::vector<RecEvent> recBuffer = std::vector<RecEvent> (4096);
    std::atomic<bool> recording { false };
    std::atomic<juce::int64> recSamplePos { 0 };
    juce::MidiMessageSequence recSequence; // timestamps in seconds
    std::array<std::array<bool, 128>, 16> recHeld {};

    std::unique_ptr<juce::MidiOutput> virtualOut;
    std::unique_ptr<WinVirtualMidiPort> winVirtualOut;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (Vox2MidiProcessor)
};

} // namespace v2m
