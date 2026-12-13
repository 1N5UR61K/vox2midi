#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <cmath>

namespace v2m::chords
{

// Chord shapes the detector knows, as pitch classes above the root.
struct Quality
{
    const char* suffix;   // e.g. "m7"
    int numTones;
    std::array<int, 4> tones;
};

inline const std::array<Quality, 11>& qualities()
{
    static const std::array<Quality, 11> q {{
        { "",     3, { 0, 4, 7, 0 } },
        { "m",    3, { 0, 3, 7, 0 } },
        { "dim",  3, { 0, 3, 6, 0 } },
        { "aug",  3, { 0, 4, 8, 0 } },
        { "sus2", 3, { 0, 2, 7, 0 } },
        { "sus4", 3, { 0, 5, 7, 0 } },
        { "7",    4, { 0, 4, 7, 10 } },
        { "maj7", 4, { 0, 4, 7, 11 } },
        { "m7",   4, { 0, 3, 7, 10 } },
        { "m7b5", 4, { 0, 3, 6, 10 } },
        { "5",    2, { 0, 7, 0, 0 } },
    }};
    return q;
}

// A chord is stored as one int: root (0..11) + 12 * quality index. -1 = none.
inline int makeId (int root, int quality)   { return root + 12 * quality; }
inline int rootOf (int id)                  { return id % 12; }
inline int qualityOf (int id)               { return id / 12; }

inline bool contains (int id, int pitchClass)
{
    const auto& q = qualities()[(size_t) qualityOf (id)];
    for (int i = 0; i < q.numTones; ++i)
        if ((rootOf (id) + q.tones[(size_t) i]) % 12 == ((pitchClass % 12) + 12) % 12)
            return true;
    return false;
}

inline juce::String pitchClassName (int pc)
{
    static const char* names[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    return names[((pc % 12) + 12) % 12];
}

// "Am7", or "C/E" when the lowest note isn't the root (bass = -1 to leave it out).
inline juce::String name (int id, int bassPitchClass = -1)
{
    if (id < 0)
        return {};
    juce::String s = pitchClassName (rootOf (id)) + qualities()[(size_t) qualityOf (id)].suffix;
    if (bassPitchClass >= 0 && bassPitchClass % 12 != rootOf (id))
        s << "/" << pitchClassName (bassPitchClass);
    return s;
}

// Best-matching chord for a 12-bin pitch-class profile. `bassPc` (or -1) gets
// a small bonus as the root. Returns the chord id, or -1 when nothing matches
// at least `minMatch` (cosine similarity, 0..1).
inline int match (const std::array<float, 12>& chroma, int bassPc, float minMatch, float* scoreOut = nullptr)
{
    float norm = 0.0f;
    for (auto v : chroma) norm += v * v;
    norm = std::sqrt (norm);
    if (scoreOut != nullptr) *scoreOut = 0.0f;
    if (norm <= 1.0e-9f)
        return -1;

    int best = -1;
    float bestScore = -1.0f, bestRaw = 0.0f;
    const auto& qs = qualities();
    for (int qi = 0; qi < (int) qs.size(); ++qi)
    {
        const auto& q = qs[(size_t) qi];
        for (int root = 0; root < 12; ++root)
        {
            float dot = 0.0f;
            for (int t = 0; t < q.numTones; ++t)
                dot += chroma[(size_t) ((root + q.tones[(size_t) t]) % 12)];
            const float raw = dot / (norm * std::sqrt ((float) q.numTones));

            // Prefer the common shapes slightly, and the bass note as the root.
            float score = raw;
            if (q.numTones == 4) score -= 0.015f;
            if (q.numTones == 2) score -= 0.03f;
            if (qi == 2 || qi == 3) score -= 0.01f; // dim / aug
            if (root == bassPc) score += 0.03f;

            if (score > bestScore) { bestScore = score; bestRaw = raw; best = makeId (root, qi); }
        }
    }

    if (scoreOut != nullptr) *scoreOut = bestRaw;
    return bestRaw >= minMatch ? best : -1;
}

} // namespace v2m::chords
