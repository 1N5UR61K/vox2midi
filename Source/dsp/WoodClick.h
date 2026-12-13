#pragma once
// The metronome's click: a short, dry, wooden tick, like a rimshot on the
// rim or a small woodblock struck lightly. Two quick wooden modes (a body
// tone and an inharmonic overtone that dies even faster) plus a 1 ms "tk" of
// noise for the strike, all gone in ~30 ms so it never rings over the beat.
// Kept quiet: it's there to keep time, not to be heard over everything.
// Beat 1 of a bar is a little higher and a touch louder.
// Real-time safe: no allocation, no locks.
#include <cmath>
#include <cstdint>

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
        f1 = accent ? 2050.0 : 1650.0;   // body
        f2 = f1 * 1.83;                  // wooden overtone
        gain = accent ? 0.16f : 0.11f;
        p1 = p2 = 0.0;
        lastNoise = 0.0f;
    }

    // Adds the click into L (and R, if not null) from sample `from` to `n`.
    void render (float* L, float* R, int from, int n) noexcept
    {
        if (! active) return;
        constexpr double twoPi = 6.283185307179586;
        const double attack = 0.0002 * sr, decay1 = 0.007 * sr, decay2 = 0.0028 * sr, strike = 0.0007 * sr;
        for (int i = from; i < n; ++i, ++t)
        {
            const double tt = (double) t;
            p1 += twoPi * f1 / sr;
            p2 += twoPi * f2 / sr;

            // White noise, then a first difference: a bright, dry "tk".
            seed = seed * 1664525u + 1013904223u;
            const float white = (float) ((seed >> 9) & 0x7fff) / 16384.0f - 1.0f;
            const float hiss = white - lastNoise;
            lastNoise = white;

            const double a = tt < attack ? tt / attack : 1.0;
            const double s = 0.75 * std::sin (p1) * std::exp (-tt / decay1)
                           + 0.35 * std::sin (p2) * std::exp (-tt / decay2)
                           + 0.30 * hiss * std::exp (-tt / strike);
            const float v = gain * (float) (a * s);
            L[i] += v;
            if (R != nullptr) R[i] += v;
            if (tt > 0.04 * sr) { active = false; break; }
        }
    }

    void stop() noexcept { active = false; }

private:
    double sr = 48000.0, f1 = 1650.0, f2 = 3020.0, p1 = 0.0, p2 = 0.0;
    long long t = 0;
    float gain = 0.11f, lastNoise = 0.0f;
    uint32_t seed = 0x1234567u;
    bool active = false;
};

} // namespace v2m
