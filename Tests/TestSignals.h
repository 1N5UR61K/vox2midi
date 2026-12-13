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

// Beatbox-style kick and snare that share the same plosive mouth click, so the
// first few ms look alike: the kick's low body and the snare's noisy tail
// only show up after the attack. This is what real vocal drums look like.
inline void addPlosive (std::vector<float>& out, int s0, double sr, float gain, juce::Random& rng)
{
    juce::dsp::IIR::Filter<float> bp;
    bp.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (sr, 1500.0, 0.5);
    for (int i = 0; i < (int) (0.006 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        out[(size_t) (s0 + i)] += (float) (gain * 1.6 * bp.processSample (rng.nextFloat() * 2 - 1) * std::exp (-t * 400.0));
    }
}

inline void addVocalKick (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f)
{
    const int s0 = (int) (start * sr);
    addPlosive (out, s0, sr, gain, rng);
    juce::dsp::IIR::Filter<float> lp;
    lp.coefficients = juce::dsp::IIR::Coefficients<float>::makeLowPass (sr, 300.0, 0.7);
    double phase = 0.0;
    for (int i = 0; i < (int) (0.15 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const double rise = std::min ({ 1.0, t / 0.008, (0.15 - t) / 0.01 });   // fades out: no cut-off click
        phase += 2.0 * juce::MathConstants<double>::pi * (85.0 + 15 * var) / sr;
        const double body = std::sin (phase) + 0.6 * lp.processSample (rng.nextFloat() * 2 - 1);
        out[(size_t) (s0 + i)] += (float) (gain * 0.9 * rise * body * std::exp (-t * 22.0));
    }
}

inline void addVocalSnare (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f)
{
    const int s0 = (int) (start * sr);
    addPlosive (out, s0, sr, gain, rng);
    juce::dsp::IIR::Filter<float> bp;
    bp.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (sr, 2600.0 + 500 * var, 0.7);
    double phase = 0.0;
    for (int i = 0; i < (int) (0.18 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const double rise = std::min ({ 1.0, t / 0.006, (0.18 - t) / 0.01 });
        phase += 2.0 * juce::MathConstants<double>::pi * (160.0 + 20 * var) / sr;
        const double v = 1.6 * bp.processSample (rng.nextFloat() * 2 - 1) + 0.3 * std::sin (phase) * std::exp (-t * 40.0);
        out[(size_t) (s0 + i)] += (float) (gain * 0.7 * rise * v * std::exp (-t * 14.0));
    }
}

// Beatbox hi-hat "ts" into a close mic: a short "t" click, a breath puff that
// hits the mic as a low thump (wind), then the "s" hiss. The puff makes the
// first milliseconds look like a kick; `puff` sets how strong it is.
inline void addVocalHat (std::vector<float>& out, double sr, double start, float gain, juce::Random& rng, float var = 0.0f, float puff = 1.0f)
{
    const int s0 = (int) (start * sr);
    juce::dsp::IIR::Filter<float> click, wind, hiss;
    click.coefficients = juce::dsp::IIR::Coefficients<float>::makeBandPass (sr, 3500.0, 0.8);
    wind.coefficients  = juce::dsp::IIR::Coefficients<float>::makeLowPass (sr, 110.0 + 30 * var, 0.9);
    hiss.coefficients  = juce::dsp::IIR::Coefficients<float>::makeHighPass (sr, 4500.0 + 1200 * var, 0.7);
    for (int i = 0; i < (int) (0.12 * sr) && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const float n = rng.nextFloat() * 2 - 1;
        const double c = 1.4 * click.processSample (n) * std::exp (-t * 500.0);
        const double w = puff * 6.0 * wind.processSample (rng.nextFloat() * 2 - 1) * std::exp (-t * 120.0);
        const double rise = std::min (1.0, t / 0.004);
        const double s = 1.2 * hiss.processSample (rng.nextFloat() * 2 - 1) * rise * std::exp (-t * (28.0 + 10 * var));
        out[(size_t) (s0 + i)] += (float) (gain * (c + w + s));
    }
}

// A plucked / struck string-like tone: 12 overtones with random phases, a
// slightly stretched overtone series, brighter at the start and decaying.
inline void addTone (std::vector<float>& out, double sr, double start, double dur, int midi, float gain, juce::Random& rng)
{
    const double f0 = 440.0 * std::pow (2.0, (midi - 69.0) / 12.0);
    std::array<double, 12> phase {};
    for (auto& p : phase) p = rng.nextDouble() * juce::MathConstants<double>::twoPi;
    const int s0 = (int) (start * sr), n = (int) (dur * sr);
    for (int i = 0; i < n && s0 + i < (int) out.size(); ++i)
    {
        const double t = i / sr;
        const double env = std::min ({ 1.0, t / 0.004, (dur - t) / 0.05 }) * std::exp (-t * 1.2);
        double v = 0.0;
        for (int h = 1; h <= 12; ++h)
        {
            const double fh = f0 * h * (1.0 + 0.0004 * h * h);
            if (fh > sr * 0.45) break;
            v += std::sin (phase[(size_t) h - 1] + juce::MathConstants<double>::twoPi * fh * t)
                 * std::pow ((double) h, -1.1) * std::exp (-t * 1.5 * h);
        }
        out[(size_t) (s0 + i)] += (float) (gain * env * v);
    }
}

inline void addNoiseFloor (std::vector<float>& out, float gain, juce::Random& rng)
{
    for (auto& v : out) v += gain * (rng.nextFloat() * 2 - 1);
}


} // namespace testsig
