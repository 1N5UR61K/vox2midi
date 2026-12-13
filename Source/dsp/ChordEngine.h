#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <atomic>
#include <vector>
#include <array>
#include <algorithm>
#include "Biquad.h"
#include "Chords.h"

namespace v2m
{

struct ChordSettings
{
    float gateDb          = -45.0f; // below this input level nothing plays
    float minMatch        = 0.80f;  // how closely the notes must fit a chord shape (0..1)
    float stabilityMs     = 70.0f;  // a chord must hold this long before it triggers
    float releaseMs       = 150.0f; // how long the chord can drop out before its notes end
    int   octave          = 0;
    bool  dynamicVelocity = true;
    int   fixedVelocity   = 100;
    int   channel         = 1;
};

// Polyphonic audio (guitar, keys, several voices) -> chords as MIDI notes.
//
// Every ~16 ms it looks at the last ~185 ms of audio (downsampled to ~11 kHz,
// 2048-point FFT) and finds the notes that are sounding: each candidate note
// gets a score from its fundamental and overtones; the strongest is taken,
// its overtones are removed from the spectrum, and so on (up to 6 notes).
// The notes' pitch classes are matched against chord shapes (major, minor,
// 7ths, sus...). When a chord holds steady it is played: the notes that were
// heard, plus any chord tone that was missed, above the bass note.
// Real-time safe after prepare().
class ChordEngine
{
public:
    static constexpr int kMaxNotes = 8;
    static constexpr int kLowestNote = 33;   // A1, 55 Hz
    static constexpr int kHighestNote = 96;  // C7

    struct Change { int samplePos; int chord; int bassPc; };

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        decim = std::max (1, (int) std::lround (sr / 11025.0));
        dsr = sr / decim;
        lp1.setLowpass (sr, dsr * 0.42, 0.5412);
        lp2.setLowpass (sr, dsr * 0.42, 1.3066);

        fft = std::make_unique<juce::dsp::FFT> (kFftOrder);
        window.resize ((size_t) kFftSize);
        for (int i = 0; i < kFftSize; ++i)
            window[(size_t) i] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) (kFftSize - 1));
        ring.assign ((size_t) kFftSize, 0.0f);
        fftBuf.assign ((size_t) kFftSize * 2, 0.0f);
        spec.assign ((size_t) kFftSize / 2 + 1, 0.0f);

        binHz = dsr / kFftSize;
        hop = std::max (16, (int) std::lround (0.016 * dsr));
        hopMs = 1000.0 * hop / dsr;
        envRelease = (float) std::exp (-1.0 / (0.08 * sr));
        reset();
    }

    void reset()
    {
        lp1.reset(); lp2.reset();
        std::fill (ring.begin(), ring.end(), 0.0f);
        writePos = decimCount = hopCount = 0;
        env = 0.0f;
        numActive = 0;
        activeChord = -1;
        candidate = -1;
        candidateHops = 0;
        silentHops = 0;
        numChanges = 0;
        currentChord.store (-1);
        currentBass.store (-1);
        levelDb.store (-100.0f);
    }

    void allNotesOff (juce::MidiBuffer& out, int samplePos)
    {
        if (numActive > 0 || activeChord >= 0)
            stopChord (out, samplePos);
    }

    void process (const float* x, int numSamples, juce::MidiBuffer& out, const ChordSettings& s)
    {
        numChanges = 0;
        if (numActive > 0 && s.channel != activeChannel)
            stopChord (out, 0);

        for (int i = 0; i < numSamples; ++i)
        {
            const float v = x[i];
            const float a = std::abs (v);
            env = a > env ? a : env * envRelease;

            const float y = lp2.process (lp1.process (v));
            if (++decimCount >= decim)
            {
                decimCount = 0;
                ring[(size_t) writePos] = y;
                writePos = (writePos + 1) % kFftSize;

                if (++hopCount >= hop)
                {
                    hopCount = 0;
                    analyse (out, i, s);
                }
            }
        }
    }

    // Chord changes during the last process() call (for the take view).
    int getNumChanges() const { return numChanges; }
    const Change& getChange (int i) const { return changes[(size_t) i]; }

    // Monitoring for the UI (written on the audio thread).
    std::atomic<int>   currentChord { -1 };
    std::atomic<int>   currentBass  { -1 };
    std::atomic<float> levelDb      { -100.0f };

    // Notes heard in one frame (exposed for the tests).
    struct Detection { int numNotes = 0; std::array<int, 6> notes {}; std::array<float, 6> weight {}; };

    Detection lastDetection;   // last frame, for the tests
    int lastFrameChord = -1;

    // Finds the notes in a (compressed) magnitude spectrum.
    static Detection findNotes (const std::vector<float>& sp, double binHz, double nyquist)
    {
        Peaks peaks;
        findPeaks (sp, binHz, peaks);

        Detection d;
        float firstScore = 0.0f, meanScore = 0.0f;

        for (int round = 0; round < 6; ++round)
        {
            int bestNote = -1;
            float best = 0.0f, sum = 0.0f;
            int count = 0;
            for (int n = kLowestNote; n <= kHighestNote; ++n)
            {
                const float sc = salience (peaks, nyquist, n);
                sum += sc;
                ++count;
                if (sc > best)
                {
                    bool taken = false;
                    for (int k = 0; k < d.numNotes; ++k) taken |= d.notes[(size_t) k] == n;
                    if (! taken) { best = sc; bestNote = n; }
                }
            }

            if (round == 0)
            {
                meanScore = sum / (float) std::max (1, count);
                firstScore = best;
                if (bestNote < 0 || best < 3.0f * meanScore)
                    break;
            }
            else if (bestNote < 0 || best < 0.2f * firstScore || best < 2.0f * meanScore)
                break;

            d.notes[(size_t) d.numNotes] = bestNote;
            d.weight[(size_t) d.numNotes] = best / firstScore;
            ++d.numNotes;
            removeHarmonics (peaks, nyquist, bestNote);
        }
        return d;
    }

private:
    static constexpr int kFftOrder = 11, kFftSize = 1 << kFftOrder;
    static constexpr int kMaxPeaks = 128;

    struct Peaks
    {
        std::array<float, kMaxPeaks> hz {}, amp {};
        int count = 0;
    };

    static float noteHz (int n) { return 440.0f * std::pow (2.0f, (float) (n - 69) / 12.0f); }

    static int harmonicsFor (int note, double nyquist)
    {
        return juce::jlimit (1, 8, (int) (nyquist * 0.9 / noteHz (note)));
    }

    // Local maxima of the spectrum, with their exact frequency from a
    // parabola through the three bins around each (so a loud note's spill
    // into the neighbouring bins isn't mistaken for another note).
    static void findPeaks (const std::vector<float>& sp, double binHz, Peaks& p)
    {
        p.count = 0;
        const int first = std::max (2, (int) std::floor (45.0 / binHz));
        for (int b = first; b + 1 < (int) sp.size() && p.count < kMaxPeaks; ++b)
        {
            const float v = sp[(size_t) b];
            if (v < 0.04f || v <= sp[(size_t) b - 1] || v < sp[(size_t) b + 1])
                continue;
            const float a = std::log (sp[(size_t) b - 1] + 1.0e-6f);
            const float m = std::log (v + 1.0e-6f);
            const float c = std::log (sp[(size_t) b + 1] + 1.0e-6f);
            const float denom = a - 2.0f * m + c;
            const float offset = std::abs (denom) > 1.0e-9f ? juce::jlimit (-0.5f, 0.5f, 0.5f * (a - c) / denom) : 0.0f;
            p.hz[(size_t) p.count] = (float) (((double) b + offset) * binHz);
            p.amp[(size_t) p.count] = std::exp (m - 0.25f * (a - c) * offset);
            ++p.count;
        }
    }

    // Index of the strongest peak within `tolerance` (a fraction) of `hz`, or -1.
    static int peakNear (const Peaks& p, float hz, float tolerance)
    {
        const float lo = hz * (1.0f - tolerance), hi = hz * (1.0f + tolerance);
        int best = -1;
        float bestAmp = 0.0f;
        const auto* begin = p.hz.data();
        int i = (int) (std::lower_bound (begin, begin + p.count, lo) - begin);
        for (; i < p.count && p.hz[(size_t) i] <= hi; ++i)
            if (p.amp[(size_t) i] > bestAmp) { bestAmp = p.amp[(size_t) i]; best = i; }
        return best;
    }

    static float tolerenceFor (int h) { return h <= 3 ? 0.025f : 0.035f; }

    static float salience (const Peaks& p, double nyquist, int note)
    {
        const float f0 = noteHz (note);
        const int H = harmonicsFor (note, nyquist);
        float sum = 0.0f, strongest = 0.0f, fundamental = 0.0f;
        float w = 1.0f;
        for (int h = 1; h <= H; ++h)
        {
            const int i = peakNear (p, f0 * (float) h, tolerenceFor (h));
            const float a = i >= 0 ? p.amp[(size_t) i] : 0.0f;
            if (h == 1) fundamental = a;
            strongest = std::max (strongest, a);
            sum += w * a;
            w *= 0.8f;
        }
        // A note needs its own fundamental: this stops the octave below (whose
        // overtones are this note's overtones) from winning.
        if (fundamental < 0.15f * strongest)
            sum *= 0.15f;
        return sum;
    }

    // Takes a found note's overtones out of the peak list, but only as much as
    // a smooth overtone series would have: an overtone that is much louder
    // than its neighbours is probably also another note, which then remains.
    static void removeHarmonics (Peaks& p, double nyquist, int note)
    {
        const float f0 = noteHz (note);
        const int H = harmonicsFor (note, nyquist);
        std::array<int, 10> idx {};
        std::array<float, 10> amp {};
        for (int h = 1; h <= H; ++h)
        {
            idx[(size_t) h] = peakNear (p, f0 * (float) h, tolerenceFor (h));
            amp[(size_t) h] = idx[(size_t) h] >= 0 ? p.amp[(size_t) idx[(size_t) h]] : 0.0f;
        }

        for (int h = 1; h <= H; ++h)
        {
            const int i = idx[(size_t) h];
            if (i < 0)
                continue;
            float expected = amp[(size_t) h];
            if (h > 1)
            {
                const float prev = amp[(size_t) h - 1];
                const float next = h < H ? amp[(size_t) h + 1] : prev;
                expected = std::min (expected, 1.4f * std::max (prev, next));
            }
            p.amp[(size_t) i] = std::max (0.0f, p.amp[(size_t) i] - expected);
        }
    }

    void analyse (juce::MidiBuffer& out, int samplePos, const ChordSettings& s)
    {
        const float lvl = juce::Decibels::gainToDecibels (env, -100.0f);
        levelDb.store (lvl);

        int chord = -1, bassPc = -1;
        std::array<int, 6> heard {};
        int numHeard = 0;

        if (lvl > s.gateDb)
        {
            for (int k = 0; k < kFftSize; ++k)
                fftBuf[(size_t) k] = ring[(size_t) ((writePos + k) % kFftSize)] * window[(size_t) k];
            std::fill (fftBuf.begin() + kFftSize, fftBuf.end(), 0.0f);
            fft->performFrequencyOnlyForwardTransform (fftBuf.data(), true);

            // Compress the magnitudes so a few loud overtones don't dominate.
            float peak = 1.0e-9f;
            for (size_t b = 0; b < spec.size(); ++b) peak = std::max (peak, fftBuf[b]);
            for (size_t b = 0; b < spec.size(); ++b)
            {
                const double hz = (double) b * binHz;
                const float tilt = hz < 50.0 ? 0.0f : 1.0f;
                spec[b] = tilt * std::sqrt (fftBuf[b] / peak);
            }

            const auto d = findNotes (spec, binHz, dsr * 0.5);
            lastDetection = d;

            std::array<float, 12> chroma {};
            int lowest = 1000, distinct = 0;
            std::array<bool, 12> seen {};
            for (int k = 0; k < d.numNotes; ++k)
            {
                const int n = d.notes[(size_t) k];
                const int pc = n % 12;
                chroma[(size_t) pc] += d.weight[(size_t) k];
                if (! seen[(size_t) pc]) { seen[(size_t) pc] = true; ++distinct; }
                if (d.weight[(size_t) k] >= 0.3f && n < lowest) lowest = n;
                heard[(size_t) numHeard++] = n;
            }
            if (lowest < 1000) bassPc = lowest % 12;

            if (distinct >= 2)
                chord = chords::match (chroma, bassPc, s.minMatch);
        }

        lastFrameChord = chord;

        // Stability: the same chord for `needed` frames in a row.
        if (chord == candidate) candidateHops = std::min (candidateHops + 1, 1000);
        else { candidate = chord; candidateHops = 1; }

        const int needed = juce::jlimit (1, 100, (int) std::ceil (s.stabilityMs / hopMs));

        if (chord < 0)
        {
            if (activeChord >= 0 && (double) ++silentHops * hopMs >= s.releaseMs)
                stopChord (out, samplePos);
            return;
        }

        silentHops = 0;
        if (candidateHops >= needed && chord != activeChord)
        {
            if (activeChord >= 0)
                stopChord (out, samplePos);
            startChord (out, samplePos, chord, heard, numHeard, velocityFor (lvl, s), s);
        }
    }

    static int velocityFor (float lvl, const ChordSettings& s)
    {
        if (! s.dynamicVelocity)
            return juce::jlimit (1, 127, s.fixedVelocity);
        return juce::jlimit (1, 127, (int) juce::jmap (lvl, s.gateDb, -3.0f, 30.0f, 127.0f));
    }

    void startChord (juce::MidiBuffer& out, int pos, int chord, const std::array<int, 6>& heard, int numHeard,
                     int velocity, const ChordSettings& s)
    {
        // The notes that were heard and belong to the chord...
        std::array<int, kMaxNotes> notes {};
        int n = 0;
        int bass = 1000;
        for (int k = 0; k < numHeard; ++k)
            if (chords::contains (chord, heard[(size_t) k]))
            {
                notes[(size_t) n++] = heard[(size_t) k];
                bass = std::min (bass, heard[(size_t) k]);
            }
        if (n == 0)
            return;

        // ...plus any chord tone that was missed, just above the bass.
        const auto& q = chords::qualities()[(size_t) chords::qualityOf (chord)];
        for (int t = 0; t < q.numTones && n < kMaxNotes; ++t)
        {
            const int pc = (chords::rootOf (chord) + q.tones[(size_t) t]) % 12;
            bool have = false;
            for (int k = 0; k < n; ++k) have |= notes[(size_t) k] % 12 == pc;
            if (! have)
            {
                int note = bass + ((pc - bass % 12) + 12) % 12;
                if (note == bass) note += 12;
                notes[(size_t) n++] = note;
            }
        }

        std::sort (notes.begin(), notes.begin() + n);
        activeChannel = s.channel;
        numActive = 0;
        for (int k = 0; k < n; ++k)
        {
            const int note = juce::jlimit (0, 127, notes[(size_t) k] + 12 * s.octave);
            bool dup = false;
            for (int j = 0; j < numActive; ++j) dup |= active[(size_t) j] == note;
            if (dup) continue;
            out.addEvent (juce::MidiMessage::noteOn (activeChannel, note, (juce::uint8) velocity), pos);
            active[(size_t) numActive++] = note;
        }

        activeChord = chord;
        currentChord.store (chord);
        currentBass.store (bass % 12);
        addChange (pos, chord, bass % 12);
    }

    void stopChord (juce::MidiBuffer& out, int pos)
    {
        for (int k = 0; k < numActive; ++k)
            out.addEvent (juce::MidiMessage::noteOff (activeChannel, active[(size_t) k]), pos);
        numActive = 0;
        activeChord = -1;
        silentHops = 0;
        currentChord.store (-1);
        currentBass.store (-1);
        addChange (pos, -1, -1);
    }

    void addChange (int pos, int chord, int bassPc)
    {
        if (numChanges < (int) changes.size())
            changes[(size_t) numChanges++] = { pos, chord, bassPc };
    }

    double sr = 44100.0, dsr = 11025.0, binHz = 5.4, hopMs = 16.0;
    int decim = 4, hop = 176;
    Biquad lp1, lp2;
    std::unique_ptr<juce::dsp::FFT> fft;
    std::vector<float> window, ring, fftBuf, spec;
    int writePos = 0, decimCount = 0, hopCount = 0;
    float env = 0.0f, envRelease = 0.999f;

    std::array<int, kMaxNotes> active {};
    int numActive = 0, activeChannel = 1, activeChord = -1;
    int candidate = -1, candidateHops = 0, silentHops = 0;

    std::array<Change, 16> changes {};
    int numChanges = 0;
};

} // namespace v2m