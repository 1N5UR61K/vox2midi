#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <atomic>
#include <vector>
#include <array>
#include <algorithm>
#include "Biquad.h"
#include "YinPitch.h"

namespace v2m
{

struct MelodySettings
{
    float gateDb          = -45.0f; // below this input level nothing plays
    float minConfidence   = 0.75f;  // YIN periodicity needed to count as "pitched"
    float stabilityMs     = 20.0f;  // a pitch must hold this long before it triggers
    float releaseMs       = 60.0f;  // how long the voice may drop out before note-off
    int   octave          = 0;
    bool  pitchBend       = false;
    int   bendRange       = 2;      // semitones, must match the receiving synth
    bool  dynamicVelocity = true;
    int   fixedVelocity   = 100;
    int   channel         = 1;
    bool  mono            = true;   // off: a new note starts before the old one ends (legato, so synths can glide)
};

// Monophonic audio -> MIDI notes. Real-time safe after prepare().
class MelodyEngine
{
public:
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        decim = std::max (1, (int) std::lround (sr / 12000.0));
        dsr = sr / decim;

        const double fc = dsr * 0.4;
        lp1.setLowpass (sr, fc, 0.5412);
        lp2.setLowpass (sr, fc, 1.3066);

        // ~16 ms integration window, lags down to 55 Hz, analysis every ~3 ms.
        yin.prepare ((int) std::lround (0.016 * dsr), (int) std::ceil (dsr / 55.0));
        windowSize = yin.frameLength();
        hop = std::max (8, (int) std::lround (0.003 * dsr));
        ring.assign ((size_t) windowSize, 0.0f);
        frame.assign ((size_t) windowSize, 0.0f);

        envRelease = (float) std::exp (-1.0 / (0.05 * sr));
        hopMs = 1000.0 * hop / dsr;
        reset();
    }

    void reset()
    {
        lp1.reset(); lp2.reset();
        std::fill (ring.begin(), ring.end(), 0.0f);
        writePos = decimCount = hopCount = 0;
        env = 0.0f;
        activeNote = -1;
        voicedHops = 0;
        unvoicedHops = 0;
        lastBend = 8192;
        legatoNote = -1;
        sampleCount = 0;
        currentPitch.store (-1.0f);
        currentNote.store (-1);
        levelDb.store (-100.0f);
    }

    // Emits note-offs for anything still sounding.
    void allNotesOff (juce::MidiBuffer& out, int samplePos)
    {
        endLegato (out, samplePos);
        if (activeNote >= 0)
            noteOff (out, samplePos);
    }

    void process (const float* x, int numSamples, juce::MidiBuffer& out, const MelodySettings& s)
    {
        if (activeNote >= 0 && s.channel != activeChannel)
            noteOff (out, 0);

        for (int i = 0; i < numSamples; ++i)
        {
            const float v = x[i];
            const float a = std::abs (v);
            env = a > env ? a : env * envRelease;

            const float y = lp2.process (lp1.process (v));

            if (legatoNote >= 0 && ++sampleCount >= legatoOffAt)
                endLegato (out, i);

            if (++decimCount >= decim)
            {
                decimCount = 0;
                ring[(size_t) writePos] = y;
                writePos = (writePos + 1) % windowSize;

                if (++hopCount >= hop)
                {
                    hopCount = 0;
                    analyse (out, i, s);
                }
            }
        }
    }

    // Monitoring values for the UI (written on the audio thread).
    std::atomic<float> currentPitch { -1.0f }; // fractional MIDI pitch, -1 when unvoiced
    std::atomic<int>   currentNote  { -1 };
    std::atomic<float> levelDb      { -100.0f };

private:
    void analyse (juce::MidiBuffer& out, int samplePos, const MelodySettings& s)
    {
        for (int k = 0; k < windowSize; ++k)
            frame[(size_t) k] = ring[(size_t) ((writePos + k) % windowSize)];

        float conf = 0.0f;
        const float f0 = yin.detect (frame.data(), dsr, conf, 55.0f, 1600.0f);
        const float lvl = juce::Decibels::gainToDecibels (env, -100.0f);
        levelDb.store (lvl);

        const bool voiced = lvl > s.gateDb && f0 > 0.0f && conf >= s.minConfidence;

        if (! voiced)
        {
            currentPitch.store (-1.0f);
            voicedHops = 0;

            if (activeNote >= 0 && (double) ++unvoicedHops * hopMs >= s.releaseMs)
                noteOff (out, samplePos);
            return;
        }

        unvoicedHops = 0;
        const float pitch = 69.0f + 12.0f * std::log2 (f0 / 440.0f) + 12.0f * (float) s.octave;
        currentPitch.store (pitch);

        history[(size_t) (historyPos++ % kHistory)] = pitch;
        voicedHops = std::min (voicedHops + 1, kHistory);

        // A pitch counts as stable when the last `needed` estimates agree to
        // within half a semitone; their median is the pitch we act on.
        const int needed = juce::jlimit (1, kHistory, (int) std::ceil (s.stabilityMs / hopMs));
        if (voicedHops < needed)
            return;

        std::array<float, kHistory> recent {};
        for (int k = 0; k < needed; ++k)
            recent[(size_t) k] = history[(size_t) ((historyPos - 1 - k + kHistory * 4) % kHistory)];
        std::sort (recent.begin(), recent.begin() + needed);
        const float spread = recent[(size_t) needed - 1] - recent[0];
        const float median = recent[(size_t) needed / 2];

        if (spread <= 0.6f)
        {
            const int target = juce::jlimit (0, 127, (int) std::lround (median));

            if (activeNote < 0)
            {
                noteOn (out, samplePos, target, velocityFor (lvl, s), s);
            }
            else if (target != activeNote)
            {
                // Hysteresis: the new note must be clearly closer than the old
                // one, otherwise a voice hovering between two notes flickers.
                const float distOld = std::abs (median - (float) activeNote);
                const float distNew = std::abs (median - (float) target);
                if (distOld - distNew > 0.3f)
                {
                    if (s.mono)
                    {
                        noteOff (out, samplePos);
                        noteOn (out, samplePos, target, velocityFor (lvl, s), s);
                    }
                    else
                    {
                        // Legato: the new note first, the old one ends a moment later.
                        endLegato (out, samplePos);
                        const int old = activeNote;
                        noteOn (out, samplePos, target, velocityFor (lvl, s), s);
                        legatoNote = old;
                        sampleCount = 0;
                        legatoOffAt = (juce::int64) (0.012 * sr);
                    }
                }
            }
        }

        if (s.pitchBend && activeNote >= 0)
        {
            const float semis = juce::jlimit (-(float) s.bendRange, (float) s.bendRange, pitch - (float) activeNote);
            const int bend = juce::jlimit (0, 16383, 8192 + (int) std::lround (semis / (float) s.bendRange * 8191.0f));
            if (std::abs (bend - lastBend) > 16)
            {
                out.addEvent (juce::MidiMessage::pitchWheel (activeChannel, bend), samplePos);
                lastBend = bend;
            }
        }
    }

    static int velocityFor (float lvl, const MelodySettings& s)
    {
        if (! s.dynamicVelocity)
            return juce::jlimit (1, 127, s.fixedVelocity);
        return juce::jlimit (1, 127, (int) juce::jmap (lvl, s.gateDb, -3.0f, 30.0f, 127.0f));
    }

    void noteOn (juce::MidiBuffer& out, int pos, int note, int velocity, const MelodySettings& s)
    {
        activeChannel = s.channel;
        if (s.pitchBend && lastBend != 8192)
        {
            out.addEvent (juce::MidiMessage::pitchWheel (activeChannel, 8192), pos);
            lastBend = 8192;
        }
        out.addEvent (juce::MidiMessage::noteOn (activeChannel, note, (juce::uint8) velocity), pos);
        activeNote = note;
        currentNote.store (note);
    }

    void endLegato (juce::MidiBuffer& out, int pos)
    {
        if (legatoNote < 0) return;
        out.addEvent (juce::MidiMessage::noteOff (activeChannel, legatoNote), pos);
        legatoNote = -1;
    }

    void noteOff (juce::MidiBuffer& out, int pos)
    {
        endLegato (out, pos);
        out.addEvent (juce::MidiMessage::noteOff (activeChannel, activeNote), pos);
        if (lastBend != 8192)
        {
            out.addEvent (juce::MidiMessage::pitchWheel (activeChannel, 8192), pos);
            lastBend = 8192;
        }
        activeNote = -1;
        currentNote.store (-1);
    }

    double sr = 44100.0, dsr = 11025.0, hopMs = 5.0;
    int decim = 4, windowSize = 512, hop = 64;
    Biquad lp1, lp2;
    YinPitchDetector yin;
    std::vector<float> ring, frame;
    int writePos = 0, decimCount = 0, hopCount = 0;
    float env = 0.0f, envRelease = 0.999f;

    int activeNote = -1, activeChannel = 1;
    static constexpr int kHistory = 48;
    std::array<float, kHistory> history {};
    int historyPos = 0, voicedHops = 0, unvoicedHops = 0;
    int lastBend = 8192;
    int legatoNote = -1;                       // the old note, still held for a moment (mono off)
    juce::int64 sampleCount = 0, legatoOffAt = 0;
};

} // namespace v2m
