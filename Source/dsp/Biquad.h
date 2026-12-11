#pragma once

#include <cmath>

namespace v2m
{

// Minimal RBJ biquad (transposed direct form II).
struct Biquad
{
    void setLowpass (double sampleRate, double cutoff, double q)
    {
        const double w = 2.0 * 3.14159265358979323846 * cutoff / sampleRate;
        const double c = std::cos (w), s = std::sin (w);
        const double alpha = s / (2.0 * q);
        const double a0 = 1.0 + alpha;

        b0 = (float) ((1.0 - c) * 0.5 / a0);
        b1 = (float) ((1.0 - c) / a0);
        b2 = b0;
        a1 = (float) (-2.0 * c / a0);
        a2 = (float) ((1.0 - alpha) / a0);
    }

    void reset() noexcept { z1 = z2 = 0.0f; }

    float process (float x) noexcept
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }

    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    float z1 = 0, z2 = 0;
};

} // namespace v2m
