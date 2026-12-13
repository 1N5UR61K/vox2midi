#pragma once

#include <juce_core/juce_core.h>
#include <array>
#include <cmath>
#include <limits>
#include <cstdint>

namespace v2m
{

constexpr int kNumDrumSlots   = 16;  // 4 sets of 4 pads
constexpr int kPadsPerSet     = 4;
constexpr uint32_t kAllPads   = (1u << kNumDrumSlots) - 1;
// 8 band ratios + centroid + flatness + zero-crossing rate
// + low-end share of the attack and of the body + decay
constexpr int kFeatureDim     = 14;
constexpr int kMaxExamples    = 32;  // per slot

using DrumFeature = std::array<float, kFeatureDim>;

inline const char* drumSlotName (int slot)
{
    static const char* names[] { "Kick", "Snare", "Hi-Hat", "Perc",
                                 "Clap", "Snare 2", "Hi-Hat 2", "Perc 2",
                                 "User", "User", "User", "User",
                                 "User", "User", "User", "User" };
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

    // How much each feature varies within a slot, pooled over the slots.
    // Distances are measured in these units, so features that stay steady for
    // each of the user's sounds count most and noisy ones count least.
    DrumFeature featureScale() const
    {
        DrumFeature sumSq {};
        int dof = 0;
        for (int s = 0; s < kNumDrumSlots; ++s)
        {
            const int n = count[(size_t) s];
            if (n < 2)
                continue;
            DrumFeature mean {};
            for (int e = 0; e < n; ++e)
                for (int k = 0; k < kFeatureDim; ++k)
                    mean[(size_t) k] += examples[(size_t) s][(size_t) e][(size_t) k] / (float) n;
            for (int e = 0; e < n; ++e)
                for (int k = 0; k < kFeatureDim; ++k)
                {
                    const float d = examples[(size_t) s][(size_t) e][(size_t) k] - mean[(size_t) k];
                    sumSq[(size_t) k] += d * d;
                }
            dof += n - 1;
        }

        DrumFeature scale {};
        for (int k = 0; k < kFeatureDim; ++k)
        {
            const float var = dof > 0 ? sumSq[(size_t) k] / (float) dof : 0.04f;
            scale[(size_t) k] = std::sqrt (var + 0.05f * 0.05f);
        }

        // Discriminative weighting: a feature whose slot averages lie far
        // apart (compared with how much it wobbles within each slot) tells the
        // user's sounds apart, so it counts more; one that is about the same
        // for every slot (e.g. a breath puff that comes with every sound) is
        // mostly noise and counts less. Shrinking the scale = more weight.
        std::array<DrumFeature, kNumDrumSlots> means {};
        int trained = 0;
        DrumFeature grand {};
        for (int s = 0; s < kNumDrumSlots; ++s)
        {
            const int n = count[(size_t) s];
            if (n == 0) continue;
            ++trained;
            for (int e = 0; e < n; ++e)
                for (int k = 0; k < kFeatureDim; ++k)
                    means[(size_t) s][(size_t) k] += examples[(size_t) s][(size_t) e][(size_t) k] / (float) n;
            for (int k = 0; k < kFeatureDim; ++k)
                grand[(size_t) k] += means[(size_t) s][(size_t) k];
        }
        if (trained >= 2 && dof > 0)
        {
            DrumFeature fisher {};
            float meanFisher = 0.0f;
            for (int k = 0; k < kFeatureDim; ++k)
            {
                const float g = grand[(size_t) k] / (float) trained;
                float between = 0.0f;
                for (int s = 0; s < kNumDrumSlots; ++s)
                    if (count[(size_t) s] > 0)
                        between += juce::square (means[(size_t) s][(size_t) k] - g) / (float) (trained - 1);
                fisher[(size_t) k] = between / juce::square (scale[(size_t) k]);
                meanFisher += fisher[(size_t) k] / (float) kFeatureDim;
            }
            for (int k = 0; k < kFeatureDim; ++k)
            {
                const float w = juce::jlimit (0.25f, 4.0f, std::sqrt (fisher[(size_t) k] / (meanFisher + 1.0e-9f)));
                scale[(size_t) k] /= std::sqrt (w);
            }
        }
        return scale;
    }

    // Compares the hit with each trained slot using the average distance to
    // that slot's 3 closest examples, so a single stray training example
    // (a double trigger, a wrong sound) can't pull hits into its slot.
    // Returns -1 when fewer than two slots are trained (then the built-in
    // heuristic is used instead). Only pads in `enabled` (a bit per pad) can
    // win: a pad whose input is off passes the hit to the next closest one.
    int classify (const DrumFeature& f, uint32_t enabled = kAllPads) const
    {
        if (numTrainedSlots() < 2)
            return -1;

        const auto scale = featureScale();
        int bestSlot = -1;
        float best = std::numeric_limits<float>::max();

        for (int s = 0; s < kNumDrumSlots; ++s)
        {
            const int n = count[(size_t) s];
            if (n == 0 || (enabled & (1u << s)) == 0)
                continue;

            constexpr int kNeighbours = 3;
            std::array<float, kNeighbours> nearest;
            nearest.fill (std::numeric_limits<float>::max());

            for (int e = 0; e < n; ++e)
            {
                const auto& ex = examples[(size_t) s][(size_t) e];
                float d = 0.0f;
                for (int k = 0; k < kFeatureDim; ++k)
                {
                    const float diff = (ex[(size_t) k] - f[(size_t) k]) / scale[(size_t) k];
                    d += diff * diff;
                }
                for (int j = 0; j < kNeighbours; ++j)
                    if (d < nearest[(size_t) j]) std::swap (d, nearest[(size_t) j]);
            }

            const int k = std::min (n, kNeighbours);
            float avg = 0.0f;
            for (int j = 0; j < k; ++j)
                avg += std::sqrt (nearest[(size_t) j]) / (float) k;

            if (avg < best) { best = avg; bestSlot = s; }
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
