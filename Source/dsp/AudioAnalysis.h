#pragma once
// What a loaded audio file sounds like: its tempo and its key (root note).
//
// The tempo detector is the one from the Recursive sampler (core/sampler/
// tempo.cpp, detectTempo), ported as it is: onset strength (spectral flux in
// 24 log bands, the top ones counting less) -> autocorrelation -> a comb over
// 1-4 beats with the bar counting most -> a prior on the usual 78-182 BPM
// range -> fixes for half time and for loops cut to a whole number of bars ->
// fine tuning to 0.005 BPM.
//
// The key: a chromagram (how much of each of the 12 pitch classes there is,
// from a long FFT of the tonal part of the sound) compared with the
// Krumhansl-Kessler major and minor key profiles.
//
// Plain C++ apart from juce::dsp::FFT; message / worker thread only (it allocates).
#include <juce_dsp/juce_dsp.h>
#include <vector>
#include <array>
#include <cmath>
#include <algorithm>

namespace v2m::analysis
{

// BPM of the audio, 0 = no clear beat. confidence: about 1 = noise, 4+ = a clear beat.
inline double detectTempo (const float* l, const float* r, int length, double rate, double* confidence = nullptr)
{
    constexpr double kPi = 3.14159265358979323846;
    if (confidence) *confidence = 0.0;
    if (l == nullptr || rate <= 0.0 || length < int (rate * 1.5)) return 0.0;
    const int len = std::min (length, int (rate * 60.0));
    const int hop = std::max (1, int (std::lround (rate / 172.0)));
    const double fr = rate / hop;
    const int frames = len / hop;
    if (frames < 64) return 0.0;

    std::vector<float> nov (size_t (frames), 0.0f);
    {
        constexpr int N = 1024, kBands = 24;
        const int fftN = rate > 60000.0 ? 2 * N : N;
        const int order = fftN == 2048 ? 11 : 10;
        juce::dsp::FFT fft (order);
        std::vector<float> buf (size_t (fftN) * 2, 0.0f), win (size_t (fftN), 0.0f);
        for (int i = 0; i < fftN; ++i) win[size_t (i)] = float (0.5 - 0.5 * std::cos (2.0 * kPi * i / fftN));
        int edge[kBands + 1];
        float bandW[kBands];
        for (int b = 0; b <= kBands; ++b)
        {
            const double hz = 40.0 * std::pow (16000.0 / 40.0, double (b) / kBands);
            edge[b] = std::clamp (int (hz * fftN / rate), 1, fftN / 2);
        }
        for (int b = 0; b < kBands; ++b)
        {
            edge[b + 1] = std::max (edge[b + 1], edge[b] + 1);
            const double hz = 40.0 * std::pow (16000.0 / 40.0, (b + 0.5) / kBands);
            bandW[b] = hz < 4000.0 ? 1.0f : 0.35f;
        }
        std::vector<float> prevB (kBands, 0.0f), curB (kBands, 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            const int c = f * hop + hop / 2 - fftN / 2;
            std::fill (buf.begin(), buf.end(), 0.0f);
            for (int i = 0; i < fftN; ++i)
            {
                const int p = c + i;
                const float x = (p >= 0 && p < len) ? (r ? 0.5f * (l[p] + r[p]) : l[p]) : 0.0f;
                buf[size_t (i)] = x * win[size_t (i)];
            }
            fft.performFrequencyOnlyForwardTransform (buf.data(), true);
            float o = 0.0f;
            for (int b = 0; b < kBands; ++b)
            {
                double e = 0.0;
                for (int k = edge[b]; k < edge[b + 1]; ++k) e += double (buf[size_t (k)]) * buf[size_t (k)];
                curB[size_t (b)] = float (std::log (1.0 + 1000.0 * e / (edge[b + 1] - edge[b])));
                if (f > 0) o += bandW[b] * std::max (0.0f, curB[size_t (b)] - prevB[size_t (b)]);
            }
            prevB.swap (curB);
            nov[size_t (f)] = o;
        }
    }
    {
        std::vector<double> sum (size_t (frames) + 1, 0.0);
        for (int f = 0; f < frames; ++f) sum[size_t (f) + 1] = sum[size_t (f)] + nov[size_t (f)];
        const int half = std::max (2, int (fr * 0.25));
        std::vector<float> out (size_t (frames), 0.0f);
        for (int f = 0; f < frames; ++f)
        {
            const int a = std::max (0, f - half), b = std::min (frames, f + half + 1);
            const float avg = float ((sum[size_t (b)] - sum[size_t (a)]) / (b - a));
            out[size_t (f)] = std::max (0.0f, nov[size_t (f)] - avg);
        }
        nov.swap (out);
    }

    const double minBpm = 60.0, maxBpm = 200.0;
    const int maxLag = std::min (frames - 2, int (16.0 * 60.0 * fr / 110.0) + 4);
    if (maxLag < int (60.0 * fr / maxBpm) * 2) return 0.0;
    std::vector<double> ac (size_t (maxLag) + 2, 0.0);
    for (int lag = 1; lag <= maxLag + 1 && lag < frames; ++lag)
    {
        double s = 0.0;
        const float* a = nov.data();
        const float* b = nov.data() + lag;
        const int cnt = frames - lag;
        for (int t = 0; t < cnt; ++t) s += double (a[t]) * b[t];
        ac[size_t (lag)] = s / cnt;
    }
    auto acAt = [&] (double lag)
    {
        if (lag < 1.0 || lag >= double (maxLag)) return 0.0;
        const int i = int (lag);
        const double f = lag - i;
        return ac[size_t (i)] * (1.0 - f) + ac[size_t (i) + 1] * f;
    };
    auto score = [&] (double bpm)
    {
        const double L = 60.0 * fr / bpm;
        return acAt (L) + acAt (2.0 * L) + 0.5 * acAt (3.0 * L) + 1.5 * acAt (4.0 * L);
    };
    auto fine = [&] (double bpm)
    {
        const double L = 60.0 * fr / bpm;
        double s = 0.0;
        for (int k = 1; k <= 16 && k * L < maxLag; ++k) s += acAt (k * L);
        return s;
    };
    auto prior = [] (double bpm)
    {
        double d = 0.0;
        if (bpm < 78.0) d = std::log2 (78.0 / bpm);
        else if (bpm > 182.0) d = std::log2 (bpm / 182.0);
        return std::exp (-0.5 * (d / 0.2) * (d / 0.2));
    };
    double best = 0.0, bestS = -1.0, total = 0.0;
    int count = 0;
    for (double t = minBpm; t <= maxBpm + 1e-9; t += 0.05)
    {
        const double s = score (t);
        total += s;
        ++count;
        const double sp = s * prior (t);
        if (sp > bestS) { bestS = sp; best = t; }
    }
    if (best <= 0.0 || total <= 0.0) return 0.0;
    const double mean = total / count;
    if (confidence) *confidence = mean > 0.0 ? score (best) / mean : 0.0;
    if (best >= 80.0 && best < 95.0 && score (best * 2.0) >= 0.78 * score (best)) best *= 2.0;
    {
        const double dur = double (length) / rate;
        const auto fit = [dur] (double bpm) { const double b = dur * bpm / 60.0; return std::abs (b - std::round (b)); };
        if (dur >= 1.5 && dur <= 24.0 && fit (best) > 0.08)
        {
            const double s0 = score (best);
            double pick = 0.0, pickS = -1.0;
            for (double f : { 1.5, 2.0 / 3.0, 2.0, 0.5, 4.0 / 3.0, 0.75 })
            {
                const double c = best * f;
                if (c < minBpm || c > maxBpm) continue;
                const double beats = std::round (dur * c / 60.0);
                const int nb = int (beats);
                if (nb < 2 || fit (c) > 0.04) continue;
                const bool bars = nb % 4 == 0 || nb == 2;
                const bool pow2 = (nb & (nb - 1)) == 0;
                if (! bars) continue;
                const double sc = score (c);
                if (sc < 0.4 * s0) continue;
                const double rank = sc * prior (c) * (pow2 ? 1.5 : 1.0);
                if (rank > pickS) { pickS = rank; pick = beats * 60.0 / dur; }
            }
            if (pick > 0.0)
            {
                if (confidence) *confidence = mean > 0.0 ? std::max (*confidence, score (pick) / mean) : 0.0;
                return pick;
            }
        }
    }
    {
        double fb = best, fs = -1.0;
        for (double t = best * 0.995; t <= best * 1.005; t += 0.005)
        {
            const double s = fine (t);
            if (s > fs) { fs = s; fb = t; }
        }
        best = fb;
    }
    if (std::abs (best - std::round (best)) < 0.25) best = std::round (best);
    return best;
}

struct KeyGuess
{
    int root = -1;          // pitch class 0 = C, -1 = no clear key
    bool minor = false;
    float confidence = 0.0f;
};

inline juce::String keyName (const KeyGuess& k)
{
    static const char* names[] { "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B" };
    if (k.root < 0) return {};
    return juce::String (names[k.root % 12]) + (k.minor ? "m" : "");
}

// The key of mono audio.
inline KeyGuess detectKey (const float* x, int length, double rate)
{
    KeyGuess guess;
    if (x == nullptr || length < int (rate * 0.5) || rate <= 0.0) return guess;

    // ~0.37 s windows at about 11 kHz: fine enough to tell semitones apart down to ~65 Hz.
    const int decim = std::max (1, (int) std::lround (rate / 11025.0));
    const double dsr = rate / decim;
    std::vector<float> d;
    d.reserve (size_t (length / decim + 1));
    for (int i = 0; i + decim <= length; i += decim)
    {
        float s = 0.0f;
        for (int k = 0; k < decim; ++k) s += x[i + k];
        d.push_back (s / (float) decim);
    }
    constexpr int order = 12, N = 1 << order;
    if ((int) d.size() < N) d.resize (N, 0.0f);
    juce::dsp::FFT fft (order);
    std::vector<float> buf ((size_t) N * 2, 0.0f), win ((size_t) N, 0.0f);
    for (int i = 0; i < N; ++i) win[size_t (i)] = 0.5f - 0.5f * std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) (N - 1));

    std::array<double, 12> chroma {};
    const int hop = N / 2;
    const int maxFrames = 400;   // a couple of minutes is plenty
    int frames = 0;
    for (int pos = 0; pos + N <= (int) d.size() && frames < maxFrames; pos += hop, ++frames)
    {
        std::fill (buf.begin(), buf.end(), 0.0f);
        for (int i = 0; i < N; ++i) buf[size_t (i)] = d[size_t (pos + i)] * win[size_t (i)];
        fft.performFrequencyOnlyForwardTransform (buf.data(), true);

        // Only clear peaks count (tonal), each by the log of its strength.
        std::array<double, 12> c {};
        float peak = 1.0e-9f;
        for (int b = 1; b < N / 2; ++b) peak = std::max (peak, buf[size_t (b)]);
        for (int b = 2; b + 1 < N / 2; ++b)
        {
            const double hz = b * dsr / N;
            if (hz < 60.0 || hz > 2000.0) continue;
            const float v = buf[size_t (b)];
            if (v < peak * 0.05f || v <= buf[size_t (b - 1)] || v < buf[size_t (b + 1)]) continue;
            const double midi = 69.0 + 12.0 * std::log2 (hz / 440.0);
            const int pc = ((int) std::lround (midi) % 12 + 12) % 12;
            c[size_t (pc)] += std::log1p (20.0 * v / peak);
        }
        for (int k = 0; k < 12; ++k) chroma[size_t (k)] += c[size_t (k)];
    }

    double total = 0.0;
    for (auto v : chroma) total += v;
    if (total <= 1.0e-9) return guess;

    static const double major[] { 6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88 };
    static const double minor[] { 6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17 };
    auto correlate = [&] (const double* profile, int root)
    {
        double mx = 0.0, my = 0.0;
        for (int k = 0; k < 12; ++k) { mx += chroma[size_t ((k + root) % 12)]; my += profile[k]; }
        mx /= 12.0; my /= 12.0;
        double sxy = 0.0, sxx = 0.0, syy = 0.0;
        for (int k = 0; k < 12; ++k)
        {
            const double a = chroma[size_t ((k + root) % 12)] - mx, b = profile[k] - my;
            sxy += a * b; sxx += a * a; syy += b * b;
        }
        return sxx > 0.0 && syy > 0.0 ? sxy / std::sqrt (sxx * syy) : 0.0;
    };
    double best = -2.0, second = -2.0;
    for (int root = 0; root < 12; ++root)
        for (int m = 0; m < 2; ++m)
        {
            const double r = correlate (m == 0 ? major : minor, root);
            if (r > best) { second = best; best = r; guess.root = root; guess.minor = m == 1; }
            else second = std::max (second, r);
        }
    guess.confidence = (float) best;
    if (best < 0.5) guess.root = -1;   // nothing tonal enough (drums, noise)
    return guess;
}

} // namespace v2m::analysis
