#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <cmath>
#include <limits>

namespace v2m
{

constexpr int kNumDrumSlots   = 4;   // Kick, Snare, Hi-Hat, Perc
constexpr int kFeatureDim     = 10;  // 8 band ratios + centroid + flatness
constexpr int kMaxExamples    = 32;  // per slot

using DrumFeature = std::array<float, kFeatureDim>;

inline const char* drumSlotName (int slot)
{
    static const char* names[] { "Kick", "Snare", "Hi-Hat", "Perc" };
    return names[juce::jlimit (0, kNumDrumSlots - 1, slot)];
}

// Examples recorded by the user for each slot. Plain data, so it can be
// copied into the offline converter.
struct DrumModelData
{
    std::array<std::array<DrumFeature, kMaxExamples>, kNumDrumSlots> examples {};
    std::array<int, kNumDrumSlots> count {};
    std::array<int, kNumDrumSlots> next {};

    void add (int slot, const DrumFeature& f)
    {
        auto s = (size_t) slot;
        examples[s][(size_t) next[s]] = f;
        next[s] = (next[s] + 1) % kMaxExamples;
        count[s] = std::min (count[s] + 1, kMaxExamples);
    }

    void clear (int slot)          { count[(size_t) slot] = 0; next[(size_t) slot] = 0; }
    void clearAll()                { for (int i = 0; i < kNumDrumSlots; ++i) clear (i); }

    int numTrainedSlots() const
    {
        int n = 0;
        for (auto c : count) n += c > 0 ? 1 : 0;
        return n;
    }

    // Nearest-neighbour over the trained slots. Returns -1 when fewer than two
    // slots are trained (then the built-in heuristic is used instead).
    int classify (const DrumFeature& f) const
    {
        if (numTrainedSlots() < 2)
            return -1;

        int bestSlot = -1;
        float best = std::numeric_limits<float>::max();

        for (int s = 0; s < kNumDrumSlots; ++s)
        {
            for (int e = 0; e < count[(size_t) s]; ++e)
            {
                const auto& ex = examples[(size_t) s][(size_t) e];
                float d = 0.0f;
                for (int k = 0; k < kFeatureDim; ++k)
                {
                    const float diff = ex[(size_t) k] - f[(size_t) k];
                    d += diff * diff;
                }
                if (d < best) { best = d; bestSlot = s; }
            }
        }
        return bestSlot;
    }

    std::unique_ptr<juce::XmlElement> toXml() const
    {
        auto xml = std::make_unique<juce::XmlElement> ("DrumModel");
        for (int s = 0; s < kNumDrumSlots; ++s)
        {
            auto* slotXml = xml->createNewChildElement ("Slot");
            slotXml->setAttribute ("index", s);
            for (int e = 0; e < count[(size_t) s]; ++e)
            {
                juce::StringArray values;
                for (auto v : examples[(size_t) s][(size_t) e])
                    values.add (juce::String (v, 5));
                slotXml->createNewChildElement ("Ex")->setAttribute ("f", values.joinIntoString (" "));
            }
        }
        return xml;
    }

    void fromXml (const juce::XmlElement& xml)
    {
        clearAll();
        for (auto* slotXml : xml.getChildWithTagNameIterator ("Slot"))
        {
            const int s = slotXml->getIntAttribute ("index", -1);
            if (s < 0 || s >= kNumDrumSlots)
                continue;

            for (auto* ex : slotXml->getChildWithTagNameIterator ("Ex"))
            {
                auto tokens = juce::StringArray::fromTokens (ex->getStringAttribute ("f"), " ", "");
                if (tokens.size() != kFeatureDim)
                    continue;
                DrumFeature f {};
                for (int k = 0; k < kFeatureDim; ++k)
                    f[(size_t) k] = tokens[k].getFloatValue();
                add (s, f);
            }
        }
    }
};

// Shared between the audio thread (reads/trains) and the UI (clear/save/load).
struct DrumModel
{
    juce::SpinLock lock;
    DrumModelData data;
};

} // namespace v2m
