#pragma once

#include <juce_core/juce_core.h>
#include <array>

namespace v2m::notelengths
{

// Quantize grid values, the same set as Sourceweaver: longest to shortest,
// dotted = x1.5, triplet = x2/3. Lengths are in quarter-note beats.
struct NoteLength { const char* name; double beats; };

inline const std::array<NoteLength, 19>& all()
{
    static const std::array<NoteLength, 19> l {{
        { "1/1",   4.0 },
        { "1/2D",  3.0 },
        { "1/2",   2.0 },
        { "1/2T",  4.0 / 3.0 },
        { "1/4D",  1.5 },
        { "1/4",   1.0 },
        { "1/4T",  2.0 / 3.0 },
        { "1/8D",  0.75 },
        { "1/8",   0.5 },
        { "1/8T",  1.0 / 3.0 },
        { "1/16D", 0.375 },
        { "1/16",  0.25 },
        { "1/16T", 1.0 / 6.0 },
        { "1/32D", 0.1875 },
        { "1/32",  0.125 },
        { "1/32T", 1.0 / 12.0 },
        { "1/64",  0.0625 },
        { "1/64T", 1.0 / 24.0 },
        { "1/128", 0.03125 },
    }};
    return l;
}

inline constexpr int kDefaultIndex = 11; // 1/16

inline juce::StringArray names()
{
    juce::StringArray n;
    for (auto& l : all()) n.add (l.name);
    return n;
}

inline double beatsAt (int index)
{
    return all()[(size_t) juce::jlimit (0, (int) all().size() - 1, index)].beats;
}

} // namespace v2m::notelengths
