#pragma once
// The metronome's click, the same one as Sourceweaver: a warm woodblock, not
// a sharp digital tick. Two wooden "modes" (a low body tone and a softer
// overtone that dies faster), a gentle 1.5 ms attack, a slight pitch drop at
// the strike (the "tok"), and a soft saturation. Beat 1 of a bar is a little
// higher and louder. Real-time safe: no allocation, no locks.
#include <cmath>

namespace v2m
{

class WoodClick
{
public:
    void prepare (double sampleRate) noexcept { sr = sampleRate > 0.0 ? sampleRate : 48000.0; active = false; }

    void trigger (bool accent) noexcept
    {
        active = true;
        t = 0;
        f1 = accent ? 880.0 : 660.0;   // body tone (accent: a fourth-ish higher)
        f2 = f1 * 2.32;                // wooden overtone (inharmonic, like a real block)
        gain = accent ? 0.42f : 0.30f;
        p1 = p2 = 0.0;
    }

    // Adds the click into L (and R, if not null) from sample `from` to `n`.
    void render (float* L, float* R, int from, int n) noexcept
    {
        if (! active) return;
        constexpr double twoPi = 6.283185307179586;
        const double attack = 0.0015 * sr, decay1 = 0.045 * sr, decay2 = 0.012 * sr, drop = 0.004 * sr;
        for (int i = from; i < n; ++i, ++t)
        {
            const double tt = (double) t;
            const double bend = 1.0 + 0.07 * std::exp (-tt / drop);   // starts a little sharp, settles
            p1 += twoPi * f1 * bend / sr;
            p2 += twoPi * f2 * bend / sr;
            const double a = tt < attack ? tt / attack : 1.0;
            const double s = std::sin (p1) * std::exp (-tt / decay1) + 0.35 * std::sin (p2) * std::exp (-tt / decay2);
            const float v = gain * (float) std::tanh (1.4 * a * s);
            L[i] += v;
            if (R != nullptr) R[i] += v;
            if (tt > 0.4 * sr) { active = false; break; }   // long since silent
        }
    }

    void stop() noexcept { active = false; }

private:
    double sr = 48000.0, f1 = 660.0, f2 = 1531.0, p1 = 0.0, p2 = 0.0;
    long long t = 0;
    float gain = 0.3f;
    bool active = false;
};

} // namespace v2m
