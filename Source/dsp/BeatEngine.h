#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <vector>
#include "DrumModel.h"
#include "Biquad.h"

namespace v2m
{

struct BeatSettings
{
    float gateDb          = -40.0f;
    float sensitivity     = 0.5f;   // 0..1, higher = more hits
    float retriggerMs     = 60.0f;  // minimum gap between hits
    float noteLengthMs    = 80.0f;
    std::array<int, kNumDrumSlots> notes { 36, 38, 42, 37, 39, 40, 46, 45, 48, 50, 47, 41, 49, 51, 54, 56 }; // GM drums
    bool  dynamicVelocity = true;
    int   fixedVelocity   = 100;
    int   channel         = 10;
    int   trainSlot       = -1;     // >= 0 while the user is training a slot
    int   anySlot         = -1;     // >= 0: every hit goes to this pad (the others stop listening)
    uint32_t enabled      = kAllPads; // pads whose input is on (a bit per pad)
};

// Percussive audio -> drum hits. Spectral-flux onset detection, then a short
// spectral snapshot classifies each hit. Real-time safe after prepare().
class BeatEngine
{
public:
    void prepare (double sampleRate, DrumModel* sharedModel)
    {
        sr = sampleRate;
        model = sharedModel;

        fftOrder = sr > 60000.0 ? 10 : 9;            // 512 @ 44.1/48k, 1024 @ 88.2/96k
        fftSize = 1 << fftOrder;
        hop = fftSize / 4;
        fft = std::make_unique<juce::dsp::FFT> (fftOrder);
        classifyFft = std::make_unique<juce::dsp::FFT> (fftOrder + 1); // zero-padded
        classifyLen = fftSize * 3 / 2;  // ~16 ms @ 48k: the attack plus the start of the body

        window.resize ((size_t) fftSize);
        for (int i = 0; i < fftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) (fftSize - 1));

        classifyWindow.resize ((size_t) classifyLen);
        for (int i = 0; i < classifyLen; ++i)
            classifyWindow[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) (classifyLen - 1));
        snap.assign ((size_t) classifyLen, 0.0f);

        ringSize = juce::nextPowerOfTwo (fftSize * 8);
        ringMask = ringSize - 1;
        ring.assign ((size_t) ringSize, 0.0f);

        fftBuf.assign ((size_t) fftSize * 2, 0.0f);
        classifyBuf.assign ((size_t) fftSize * 4, 0.0f);
        prevLog.assign ((size_t) fftSize / 2 + 1, 0.0f);

        histLen = std::max (8, (int) std::lround (0.25 * sr / hop));
        onsetOffset = hop / 2;   // measured: the transient sits about half a hop after pendingStart
        odfHist.assign ((size_t) histLen, 0.0f);

        reset();
    }

    void reset()
    {
        std::fill (ring.begin(), ring.end(), 0.0f);
        std::fill (prevLog.begin(), prevLog.end(), 0.0f);
        std::fill (odfHist.begin(), odfHist.end(), 0.0f);
        writePos = 0;
        hopCount = 0;
        histPos = 0;
        prevOdf = 0.0f;
        samplesSinceHit = 1 << 30;
        pending = false;
        numPendingOffs = 0;
        totalSamples = 0;
        levelDb.store (-100.0f);
    }

    void allNotesOff (juce::MidiBuffer& out, int samplePos)
    {
        for (int i = 0; i < numPendingOffs; ++i)
            out.addEvent (juce::MidiMessage::noteOff (pendingOffs[(size_t) i].channel, pendingOffs[(size_t) i].note), samplePos);
        numPendingOffs = 0;
        pending = false;
    }

    // A hit found during the last process() call. `onset` is where the sound
    // started, in samples from the start of that call (it can be negative: the
    // hit is only sent once enough of it has been heard to tell what it is).
    struct Hit { int samplePos; int onset; int slot; int velocity; };
    int getNumHits() const { return numHits; }
    const Hit& getHit (int i) const { return hits[(size_t) i]; }

    void process (const float* x, int numSamples, juce::MidiBuffer& out, const BeatSettings& s)
    {
        numHits = 0;
        for (int i = 0; i < numSamples; ++i)
        {
            ring[(size_t) (writePos & ringMask)] = x[i];
            ++writePos;
            ++samplesSinceHit;

            if (pending && writePos - pendingStart >= classifyLen)
            {
                pending = false;
                fireHit (out, i, s);
            }

            if (++hopCount >= hop)
            {
                hopCount = 0;
                analyseFrame (s);
            }

            if (numPendingOffs > 0)
                flushNoteOffs (out, i, totalSamples + i);
        }
        totalSamples += numSamples;
    }

    // Tests only: every hit's features (+ low ratio, high ratio, centroid).
    static inline std::vector<std::array<float, kFeatureDim + 3>>* debugLog = nullptr;

    // Monitoring for the UI
    std::atomic<float> levelDb { -100.0f };
    std::array<std::atomic<int>, kNumDrumSlots> hitCounter {};
    std::atomic<int> lastSlot { -1 };

    // Extracts the classification features from `len` samples. Public so the
    // tests can reach it.
    static DrumFeature computeFeatures (const float* mags, int numBins, double binHz,
                                        float& lowRatio, float& highRatio, float& centroidHz)
    {
        static constexpr float edges[] { 0.0f, 150.0f, 300.0f, 600.0f, 1200.0f, 2400.0f, 4800.0f, 9600.0f, 1.0e9f };
        std::array<float, 8> band {};
        float total = 1.0e-12f, weighted = 0.0f, logSum = 0.0f;

        for (int b = 1; b < numBins; ++b)
        {
            const float hz = (float) (b * binHz);
            const float p = mags[b] * mags[b];
            total += p;
            weighted += p * hz;
            logSum += std::log (p + 1.0e-12f);

            for (int k = 0; k < 8; ++k)
                if (hz >= edges[k] && hz < edges[k + 1]) { band[(size_t) k] += p; break; }
        }

        DrumFeature f {};
        for (int k = 0; k < 8; ++k)
            f[(size_t) k] = std::log10 (band[(size_t) k] / total + 1.0e-3f) / 3.0f; // ~[-1, 0]

        centroidHz = weighted / total;
        f[8] = juce::jlimit (-1.5f, 1.5f, std::log2 (std::max (centroidHz, 20.0f) / 1000.0f) / 3.0f);

        const float geo = std::exp (logSum / (float) (numBins - 1));
        f[9] = juce::jlimit (0.0f, 1.0f, geo / (total / (float) (numBins - 1)));

        lowRatio  = (band[0] + band[1]) / total;
        highRatio = (band[6] + band[7]) / total;
        return f;
    }

    // Features over time, from the raw samples of the hit: how noisy it is
    // (zero crossings), how much low end the attack and the body each have,
    // and how fast it decays. A beatbox kick and snare often start with the
    // same mouth click; these tell them apart by what comes right after.
    static void addTimeFeatures (const float* x, int len, double sampleRate, DrumFeature& f)
    {
        Biquad lp1, lp2;
        lp1.setLowpass (sampleRate, 200.0, 0.7071);
        lp2.setLowpass (sampleRate, 200.0, 0.7071);

        std::array<float, 2> energy {}, low {};
        int crossings = 0;
        for (int i = 0; i < len; ++i)
        {
            const float v = x[i];
            const float l = lp2.process (lp1.process (v));
            const size_t half = (size_t) (i * 2 >= len ? 1 : 0);
            energy[half] += v * v;
            low[half] += l * l;
            if (i > 0 && ((v >= 0.0f) != (x[i - 1] >= 0.0f)))
                ++crossings;
        }

        const float zcHz = (float) crossings * (float) sampleRate / (2.0f * (float) len);
        f[10] = juce::jlimit (-1.5f, 1.5f, std::log2 (std::max (zcHz, 50.0f) / 1000.0f) / 3.0f);
        f[11] = std::log10 (low[0] / (energy[0] + 1.0e-12f) + 1.0e-3f) / 3.0f;
        f[12] = std::log10 (low[1] / (energy[1] + 1.0e-12f) + 1.0e-3f) / 3.0f;
        f[13] = juce::jlimit (-1.5f, 1.5f, std::log10 ((energy[1] + 1.0e-9f) / (energy[0] + 1.0e-9f)) / 2.0f);
    }

    // Built-in kick / snare / hat, used until the user trains two pads.
    //  - A hat is hiss: most of its energy above 4.8 kHz, and very noisy
    //    (zero crossings). A beatbox "ts" into a close mic also carries a
    //    breath puff that is pure low end, so low end alone can't make a kick.
    //  - A kick has its energy low *and* stays smooth (few zero crossings),
    //    with low end still there in the body after the attack.
    //  - Everything else is a snare (its hiss sits lower, around 1.5-4 kHz).
    static int heuristicSlot (const DrumFeature& f, float lowRatio, float highRatio, float centroidHz)
    {
        const float zc = f[10];        // log2(zero-crossing rate / 1 kHz) / 3: 0.33 = 2 kHz, 1.0 = 8 kHz
        const float bodyLow = f[12];   // log share of low end after the attack: 0 = all of it

        if (highRatio > 0.45f || (zc > 1.0f && highRatio > 0.3f))
            return 2;                                                        // hi-hat
        if (centroidHz < 350.0f || (lowRatio > 0.55f && zc < 0.75f) || (bodyLow > -0.12f && zc < 0.6f && highRatio < 0.15f))
            return 0;                                                        // kick
        return 1;                                                            // snare
    }

private:
    struct PendingOff { juce::int64 time; int note; int channel; };

    void analyseFrame (const BeatSettings& s)
    {
        float sumSq = 0.0f;
        for (int k = 0; k < fftSize; ++k)
        {
            const float v = ring[(size_t) ((writePos - fftSize + k) & ringMask)];
            sumSq += v * v;
            fftBuf[(size_t) k] = v * window[(size_t) k];
        }
        std::fill (fftBuf.begin() + fftSize, fftBuf.end(), 0.0f);

        const float lvl = juce::Decibels::gainToDecibels (std::sqrt (sumSq / (float) fftSize) * 1.414f, -100.0f);
        levelDb.store (lvl);

        fft->performFrequencyOnlyForwardTransform (fftBuf.data(), true);

        const int bins = fftSize / 2 + 1;
        float flux = 0.0f;
        for (int b = 1; b < bins; ++b)
        {
            const float L = std::log1p (100.0f * fftBuf[(size_t) b]);
            const float d = L - prevLog[(size_t) b];
            if (d > 0.0f) flux += d;
            prevLog[(size_t) b] = L;
        }
        flux /= (float) bins;

        float mean = 0.0f;
        for (auto v : odfHist) mean += v;
        mean /= (float) histLen;

        const float sens = juce::jlimit (0.0f, 1.0f, s.sensitivity);
        const float threshold = mean * juce::jmap (sens, 4.0f, 1.4f) + juce::jmap (sens, 0.25f, 0.03f);

        odfHist[(size_t) histPos] = flux;
        histPos = (histPos + 1) % histLen;

        const bool rising = flux > prevOdf;
        prevOdf = flux;

        // While training, ignore quick double triggers (a mouth click followed
        // by its tail) so they don't end up as examples.
        const double gapMs = s.trainSlot >= 0 ? std::max (150.0, (double) s.retriggerMs) : (double) s.retriggerMs;
        const auto retrigger = (juce::int64) (gapMs * 0.001 * sr);

        if (! pending && rising && flux > threshold && lvl > s.gateDb && samplesSinceHit >= retrigger)
        {
            pending = true;
            pendingStart = writePos - hop - hop / 2; // just before the transient
            samplesSinceHit = 0;
        }
    }

    void fireHit (juce::MidiBuffer& out, int samplePos, const BeatSettings& s)
    {
        // Snapshot the first classifyLen samples of the hit, zero-padded.
        float peak = 0.0f;
        std::fill (classifyBuf.begin(), classifyBuf.end(), 0.0f);
        for (int k = 0; k < classifyLen; ++k)
        {
            const float v = ring[(size_t) ((pendingStart + k) & ringMask)];
            snap[(size_t) k] = v;
            peak = std::max (peak, std::abs (v));
            classifyBuf[(size_t) k] = v * classifyWindow[(size_t) k];
        }
        classifyFft->performFrequencyOnlyForwardTransform (classifyBuf.data(), true);

        const int padded = fftSize * 2;
        float lowR = 0, highR = 0, centroid = 0;
        auto feature = computeFeatures (classifyBuf.data(), padded / 2 + 1, sr / padded, lowR, highR, centroid);
        addTimeFeatures (snap.data(), classifyLen, sr, feature);

        int slot = -1;
        if (s.trainSlot >= 0 && s.trainSlot < kNumDrumSlots)
        {
            slot = s.trainSlot;
            if (model != nullptr)
            {
                const juce::GenericScopedTryLock<juce::SpinLock> sl (model->lock);
                if (sl.isLocked())
                    model->data.add (slot, feature);
            }
        }
        else if (s.anySlot >= 0 && s.anySlot < kNumDrumSlots)
        {
            slot = s.anySlot;   // "Any": whatever the sound, this pad plays
        }
        else if (model != nullptr)
        {
            const juce::GenericScopedTryLock<juce::SpinLock> sl (model->lock);
            if (sl.isLocked())
                slot = model->data.classify (feature);
        }

        if (debugLog != nullptr)
        {
            std::array<float, kFeatureDim + 3> row {};
            std::copy (feature.begin(), feature.end(), row.begin());
            row[kFeatureDim] = lowR; row[kFeatureDim + 1] = highR; row[kFeatureDim + 2] = centroid;
            debugLog->push_back (row);
        }

        if (slot < 0)
            slot = heuristicSlot (feature, lowR, highR, centroid);

        // A pad whose input is off doesn't take hits: the built-in guess goes
        // to the next likely pad (kick <-> snare <-> hat), else it's dropped.
        if (s.trainSlot < 0 && s.anySlot < 0 && (s.enabled & (1u << slot)) == 0)
        {
            static constexpr int alternatives[3][2] { { 1, 2 }, { 0, 2 }, { 1, 0 } };
            int next = -1;
            if (slot < 3)
                for (int a : alternatives[slot])
                    if (next < 0 && (s.enabled & (1u << a)) != 0) next = a;
            if (next < 0)
                return;
            slot = next;
        }

        const int note = juce::jlimit (0, 127, s.notes[(size_t) slot]);
        const int velocity = s.dynamicVelocity
            ? juce::jlimit (1, 127, (int) juce::jmap (juce::Decibels::gainToDecibels (peak, -100.0f), s.gateDb, -3.0f, 30.0f, 127.0f))
            : juce::jlimit (1, 127, s.fixedVelocity);

        const juce::int64 now = totalSamples + samplePos;

        // If the same note is still held, end it before re-triggering.
        for (int i = 0; i < numPendingOffs; ++i)
        {
            auto& p = pendingOffs[(size_t) i];
            if (p.note == note && p.channel == s.channel)
            {
                out.addEvent (juce::MidiMessage::noteOff (p.channel, p.note), samplePos);
                pendingOffs[(size_t) i] = pendingOffs[(size_t) --numPendingOffs];
                break;
            }
        }

        out.addEvent (juce::MidiMessage::noteOn (s.channel, note, (juce::uint8) velocity), samplePos);

        if (numPendingOffs < (int) pendingOffs.size())
            pendingOffs[(size_t) numPendingOffs++] = { now + std::max<juce::int64> (1, (juce::int64) (s.noteLengthMs * 0.001 * sr)), note, s.channel };
        else
            out.addEvent (juce::MidiMessage::noteOff (s.channel, note), samplePos);

        if (numHits < (int) hits.size())
            hits[(size_t) numHits++] = { samplePos, samplePos - (int) (writePos - (pendingStart + onsetOffset)), slot, velocity };

        lastSlot.store (slot);
        hitCounter[(size_t) slot].fetch_add (1);
    }

    void flushNoteOffs (juce::MidiBuffer& out, int samplePos, juce::int64 now)
    {
        for (int i = 0; i < numPendingOffs;)
        {
            auto& p = pendingOffs[(size_t) i];
            if (p.time <= now)
            {
                out.addEvent (juce::MidiMessage::noteOff (p.channel, p.note), samplePos);
                pendingOffs[(size_t) i] = pendingOffs[(size_t) --numPendingOffs];
            }
            else
                ++i;
        }
    }

    double sr = 44100.0;
    DrumModel* model = nullptr;

    int fftOrder = 9, fftSize = 512, hop = 128, classifyLen = 768;
    std::unique_ptr<juce::dsp::FFT> fft, classifyFft;
    std::vector<float> window, classifyWindow, snap, ring, fftBuf, classifyBuf, prevLog, odfHist;
    int ringSize = 4096, ringMask = 4095;
    juce::int64 writePos = 0, pendingStart = 0, samplesSinceHit = 0, totalSamples = 0;
    int hopCount = 0, histLen = 32, histPos = 0;
    float prevOdf = 0.0f;
    bool pending = false;

    std::array<PendingOff, 32> pendingOffs {};
    int numPendingOffs = 0;
    std::array<Hit, 32> hits {};
    int numHits = 0;
    int onsetOffset = 0;   // samples from pendingStart to where the sound really starts
};

} // namespace v2m
