#pragma once
// The beat loop: a 2- or 4-bar drum pattern on a 16th-note step grid that
// records the hits as they're played and plays them back on every pass.
//
//  - Each step holds up to 8 notes (lane, velocity and where exactly in the
//    loop the hit landed). A hit belongs to the nearest step.
//  - Overdub off: the first hit on a step in a pass replaces what the step
//    had from earlier passes (hits together in the same pass, like kick +
//    hat, all stay). Overdub on: hits are added; past 8 the oldest goes.
//  - Refresh off: steps nobody plays on keep their notes and keep playing.
//    Refresh on: what isn't played again in a pass is erased once the
//    playhead has passed it, and the earlier passes only show as ghosts
//    (they don't play back).
//
// Lives on the audio thread; the UI gets copies (Pattern) to draw.
#include <array>
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace v2m
{

struct SeqNote
{
    float pos = 0.0f;          // beats from the start of the loop
    uint8_t lane = 0, velocity = 100;
    int64_t absStep = 0;       // the step on the clock it was played at (which pass, too)
};

struct SeqStep
{
    static constexpr int kMaxNotes = 8;
    std::array<SeqNote, kMaxNotes> notes {};
    int count = 0;
};

struct SeqPattern
{
    static constexpr int kStepsPerBeat = 4, kBeatsPerBar = 4, kMaxBars = 4;
    static constexpr int kMaxSteps = kMaxBars * kBeatsPerBar * kStepsPerBeat;
    std::array<SeqStep, kMaxSteps> steps {};
    int bars = 2;

    int loopSteps() const    { return bars * kBeatsPerBar * kStepsPerBeat; }
    double loopBeats() const { return (double) (bars * kBeatsPerBar); }
};

class LoopSequencer
{
public:
    static int64_t absStepAt (double beat) { return (int64_t) std::floor (beat * SeqPattern::kStepsPerBeat + 0.5); }

    void clear()
    {
        for (auto& s : p.steps) s.count = 0;
        lastHit.fill (-1);
    }

    void setBars (int bars) { p.bars = bars == 4 ? 4 : 2; }
    const SeqPattern& pattern() const { return p; }

    void record (double beat, int lane, int velocity, bool overdub)
    {
        const int64_t a = absStepAt (beat);
        const int s = (int) (a % p.loopSteps());
        auto& step = p.steps[(size_t) s];

        if (! overdub && lastHit[(size_t) s] != a)
            step.count = 0;                       // first hit here this pass: replace
        lastHit[(size_t) s] = a;

        if (step.count == SeqStep::kMaxNotes)     // full: the oldest makes room
        {
            std::move (step.notes.begin() + 1, step.notes.end(), step.notes.begin());
            --step.count;
        }

        const double loop = p.loopBeats();
        SeqNote n;
        n.pos = (float) (beat - std::floor (beat / loop) * loop);
        n.lane = (uint8_t) std::clamp (lane, 0, 255);
        n.velocity = (uint8_t) std::clamp (velocity, 1, 127);
        n.absStep = a;
        step.notes[(size_t) step.count++] = n;
    }

    // The clock moved from `from` to `to`: with Refresh on, steps whose time
    // is over without a new hit lose their notes.
    void advance (double from, double to, bool refresh)
    {
        if (! refresh || to <= from)
            return;
        // Step a's window is [a - 0.5, a + 0.5) steps: it's over at a + 0.5.
        const int64_t first = (int64_t) std::floor (from * SeqPattern::kStepsPerBeat - 0.5) + 1;
        const int64_t last  = (int64_t) std::floor (to * SeqPattern::kStepsPerBeat - 0.5);
        for (int64_t a = first; a <= last; ++a)
        {
            const int s = (int) (((a % p.loopSteps()) + p.loopSteps()) % p.loopSteps());
            if (lastHit[(size_t) s] != a)
                p.steps[(size_t) s].count = 0;
        }
    }

    // Calls f (time, lane, velocity) for every stored note that falls in
    // [from, to) on the clock, except the ones played live in this very pass
    // (they've just been heard). With Refresh on nothing plays back. Quantize
    // (`grid` > 0, in beats) moves the playback onto the grid.
    template <typename F>
    void forEachPlayback (double from, double to, bool refresh, double grid, F&& f) const
    {
        if (refresh || to <= from)
            return;
        const double loop = p.loopBeats();
        for (int s = 0; s < p.loopSteps(); ++s)
        {
            const auto& step = p.steps[(size_t) s];
            for (int i = 0; i < step.count; ++i)
            {
                const auto& n = step.notes[(size_t) i];
                const double snapped = grid > 0.0 ? std::round (n.pos / grid) * grid : (double) n.pos;
                const double pos = snapped >= loop ? snapped - loop : snapped;
                for (double k = std::floor ((from - pos) / loop); ; k += 1.0)
                {
                    const double t = k * loop + pos;
                    if (t >= to) break;
                    if (t < from) continue;
                    // Where this pass's copy of the note sits unquantized: if
                    // that's the very step it was played on, it was heard live.
                    if (absStepAt (t - (snapped - (double) n.pos)) == n.absStep)
                        continue;
                    f (t, (int) n.lane, (int) n.velocity);
                }
            }
        }
    }

private:
    SeqPattern p;
    std::array<int64_t, SeqPattern::kMaxSteps> lastHit = [] { std::array<int64_t, SeqPattern::kMaxSteps> a {}; a.fill (-1); return a; }();
};

} // namespace v2m
