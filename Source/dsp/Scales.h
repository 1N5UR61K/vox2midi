#pragma once

#include <juce_audio_basics/juce_audio_basics.h>
#include <array>
#include <cmath>

namespace v2m::scales
{

struct Scale
{
    const char* name;
    std::array<int, 12> degrees; // 1 = in scale
};

inline const std::array<Scale, 10>& all()
{
    static const std::array<Scale, 10> s {{
        { "Chromatic",        { 1,1,1,1,1,1,1,1,1,1,1,1 } },
        { "Major",            { 1,0,1,0,1,1,0,1,0,1,0,1 } },
        { "Natural Minor",    { 1,0,1,1,0,1,0,1,1,0,1,0 } },
        { "Harmonic Minor",   { 1,0,1,1,0,1,0,1,1,0,0,1 } },
        { "Major Pentatonic", { 1,0,1,0,1,0,0,1,0,1,0,0 } },
        { "Minor Pentatonic", { 1,0,0,1,0,1,0,1,0,0,1,0 } },
        { "Blues",            { 1,0,0,1,0,1,1,1,0,0,1,0 } },
        { "Dorian",           { 1,0,1,1,0,1,0,1,0,1,1,0 } },
        { "Mixolydian",       { 1,0,1,0,1,1,0,1,0,1,1,0 } },
        { "Phrygian",         { 1,1,0,1,0,1,0,1,1,0,1,0 } },
    }};
    return s;
}

inline juce::StringArray names()
{
    juce::StringArray n;
    for (auto& s : all())
        n.add (s.name);
    return n;
}

inline juce::StringArray keyNames()
{
    return { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
}

inline bool inScale (int note, int key, int scaleIndex)
{
    const auto& sc = all()[(size_t) juce::jlimit (0, (int) all().size() - 1, scaleIndex)];
    const int pc = ((note - key) % 12 + 12) % 12;
    return sc.degrees[(size_t) pc] != 0;
}

// Nearest MIDI note to a fractional pitch that lies in the given key/scale.
inline int snap (float midiPitch, int key, int scaleIndex)
{
    const int base = (int) std::lround (midiPitch);
    int best = base;
    float bestDist = 1.0e9f;

    for (int d = -6; d <= 6; ++d)
    {
        const int n = base + d;
        if (inScale (n, key, scaleIndex))
        {
            const float dist = std::abs (midiPitch - (float) n);
            if (dist < bestDist)
            {
                bestDist = dist;
                best = n;
            }
        }
    }
    return juce::jlimit (0, 127, best);
}

inline juce::String noteName (int note)
{
    return juce::MidiMessage::getMidiNoteName (note, true, true, 4);
}

} // namespace v2m::scales
