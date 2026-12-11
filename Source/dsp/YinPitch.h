#pragma once

#include <vector>
#include <algorithm>
#include <cmath>

namespace v2m
{

// YIN monophonic pitch detector (de Cheveigné & Kawahara, 2002).
//
// The integration window sits at the *newest* end of the frame and is compared
// against older samples (lagged backwards). A short note only has to fill
// `window + period` samples to be detected, not the whole frame, which keeps
// latency low for mid and high voices.
class YinPitchDetector
{
public:
    void prepare (int integrationWindow, int maxLagSamples)
    {
        window = integrationWindow;
        maxLag = maxLagSamples;
        diff.assign ((size_t) maxLag + 2, 0.0f);
        cmnd.assign ((size_t) maxLag + 2, 1.0f);
    }

    int frameLength() const noexcept { return window + maxLag + 1; }

    // `frame` must hold frameLength() samples, oldest first. Returns frequency
    // in Hz (0 if none) and writes a confidence in [0, 1].
    float detect (const float* frame, double sampleRate, float& confidence,
                  float minHz = 55.0f, float maxHz = 1600.0f, float threshold = 0.2f)
    {
        confidence = 0.0f;
        const int tauMin = std::max (2, (int) std::floor (sampleRate / maxHz));
        const int tauMax = std::min (maxLag, (int) std::ceil (sampleRate / minHz));

        if (tauMax <= tauMin + 2)
            return 0.0f;

        const float* y = frame + maxLag + 1; // start of integration window

        diff[0] = 0.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            float sum = 0.0f;
            for (int j = 0; j < window; ++j)
            {
                const float d = y[j] - y[j - tau];
                sum += d * d;
            }
            diff[(size_t) tau] = sum;
        }

        cmnd[0] = 1.0f;
        float running = 0.0f;
        for (int tau = 1; tau <= tauMax; ++tau)
        {
            running += diff[(size_t) tau];
            cmnd[(size_t) tau] = running > 1.0e-12f ? diff[(size_t) tau] * (float) tau / running : 1.0f;
        }

        int best = -1;
        for (int tau = tauMin; tau <= tauMax; ++tau)
        {
            if (cmnd[(size_t) tau] < threshold)
            {
                while (tau + 1 <= tauMax && cmnd[(size_t) tau + 1] < cmnd[(size_t) tau])
                    ++tau;
                best = tau;
                break;
            }
        }

        if (best < 0)
        {
            best = tauMin;
            for (int tau = tauMin + 1; tau <= tauMax; ++tau)
                if (cmnd[(size_t) tau] < cmnd[(size_t) best])
                    best = tau;
        }

        confidence = std::clamp (1.0f - cmnd[(size_t) best], 0.0f, 1.0f);

        float refined = (float) best;
        if (best > tauMin && best < tauMax)
        {
            const float a = cmnd[(size_t) best - 1], b = cmnd[(size_t) best], c = cmnd[(size_t) best + 1];
            const float denom = a - 2.0f * b + c;
            if (std::abs (denom) > 1.0e-9f)
                refined += 0.5f * (a - c) / denom;
        }

        return refined > 0.0f ? (float) (sampleRate / refined) : 0.0f;
    }

private:
    int window = 0, maxLag = 0;
    std::vector<float> diff, cmnd;
};

} // namespace v2m
