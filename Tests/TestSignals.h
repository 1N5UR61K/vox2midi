#pragma once
// Synthetic test signals: a hum-like voice and beatbox-style drums.
#include <juce_audio_basics/juce_audio_basics.h>
#include <juce_dsp/juce_dsp.h>
#include <vector>

namespace testsig
{
// Hum-like tone: a few harmonics, slight vibrato, soft attack/release.
inline void addVoice (std::vector<float>& out, double sr, double start, double dur, float midi, float gain, juce::Random& rng)
{
    const double f0 = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
    double phase = 0.0;
    const int s0 = (int) (start * sr), n = (int) (dur * sr);
    for (int i = 0; i < n && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const double vib = 1.0 + 0.004 * std::sin (2.0 * juce::MathConstants<double>::pi * 5.5 * t);
        phase += 2.0 * juce::MathConstants<double>::pi * f0 * vib / sr;
        const double env = std::min ({ 1.0, t / 0.02, (dur - t) / 0.03 });
        double v = std::sin (phase) + 0.5 * std::sin (2 * phase) + 0.3 * std::sin (3 * phase) + 0.15 * std::sin (4 * phase);
        v += 0.02 * (rng.nextFloat() * 2 - 1); // breath
        out[(size_t) (s0 + i)] += (float) (gain * env * v * 0.5);
    }
}

inline void addKick (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f)
{
    double phase = 0.0;
    const int s0 = (int) (start * sr);
    for (int i = 0; i < (int) (0.25 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const double f = (55.0 + 10 * var) + (110.0 + 40 * var) * std::exp (-t * 30.0);
        phase += 2.0 * juce::MathConstants<double>::pi * f / sr;
        const double click = (i < (int) (0.002 * sr)) ? 0.25 * (rng.nextFloat() * 2 - 1) : 0.0;
        const double fade = std::min (1.0, (0.25 - t) / 0.02);
        out[(size_t) (s0 + i)] += (float) (gain * (std::sin (phase) * std::exp (-t * 14.0) * fade + click));
    }
}

inline void addSnare (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f)
{
    // Breathy "pf"/"k" style: band-passed noise plus a short body tone.
    juce::dsp::IIR::Filter<float> bp;
    bp.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (sr, 1800.0 + 400 * var, 0.8);
    double phase = 0.0;
    const int s0 = (int) (start * sr);
    for (int i = 0; i < (int) (0.2 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        phase += 2.0 * juce::MathConstants<double>::pi * (190.0 + 20 * var) / sr;
        const float noise = bp.processSample (rng.nextFloat() * 2 - 1) * 2.5f;
        const double v = noise * std::exp (-t * 18.0) + 0.35 * std::sin (phase) * std::exp (-t * 30.0);
        out[(size_t) (s0 + i)] += (float) (gain * v);
    }
}

inline void addHat (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f)
{
    // "ts": high-passed noise, short.
    juce::dsp::IIR::Filter<float> hp;
    hp.coefficients = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, 6000.0 + 1000 * var, 0.7);
    const int s0 = (int) (start * sr);
    for (int i = 0; i < (int) (0.08 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        out[(size_t) (s0 + i)] += (float) (gain * hp.processSample (rng.nextFloat() * 2 - 1) * std::exp (-t * 45.0));
    }
}

inline void addNoiseFloor (std::vector<float>& out, float gain, juce::Random& rng)
{
    for (auto& v : out) v += gain * (rng.nextFloat() * 2 - 1);
}


} // namespace testsig
