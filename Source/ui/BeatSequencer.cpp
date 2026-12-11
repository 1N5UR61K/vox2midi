#include "BeatSequencer.h"
#include "Theme.h"
#include "PluginProcessor.h"

namespace v2m
{

void BeatSequencer::addHit (int slot, float velocity01, double beat)
{
    if (slot < 0 || slot >= kNumDrumSlots)
        return;
    hits.push_back ({ slot, juce::jlimit (0.0f, 1.0f, velocity01), beat });
    if (hits.size() > 1024)
        hits.pop_front();
}

void BeatSequencer::setClock (double beatPosition, double bpm)
{
    // A jump backwards (DAW loop or relocate) starts a fresh pass.
    if (beatPosition < clock - 0.5)
        hits.clear();

    clock = beatPosition;
    tempo = bpm;

    // Keep the current pass and one ghost pass.
    while (! hits.empty() && clock - hits.front().beat > kLoopBeats * 2.0)
        hits.pop_front();

    repaint();
}

void BeatSequencer::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (r, 10.0f);

    r = r.reduced (12.0f, 8.0f);
    auto header = r.removeFromTop (18.0f);
    g.setFont (theme::font (11.0f, true));
    g.setColour (theme::dim);
    g.drawText ("BEAT SEQUENCER", header, juce::Justification::centredLeft);
    g.drawText (juce::String (kBars) + " BARS  |  " + juce::String (tempo, 1) + " BPM", header, juce::Justification::centredRight);
    r.removeFromTop (4.0f);

    auto labels = r.removeFromLeft (52.0f);
    auto grid = r;
    const int lanes = kNumDrumSlots;
    const float laneH = grid.getHeight() / (float) lanes;
    const int steps = kBars * kBeatsPerBar * kStepsPerBeat;
    const float stepW = grid.getWidth() / (float) steps;

    // Lanes and step cells
    for (int lane = 0; lane < lanes; ++lane)
    {
        const float y = grid.getY() + (float) lane * laneH;
        g.setColour (theme::dim);
        g.setFont (theme::font (11.0f, true));
        g.drawText (juce::String (drumSlotName (lane)).toUpperCase(), labels.withY (y).withHeight (laneH),
                    juce::Justification::centredLeft);

        for (int s = 0; s < steps; ++s)
        {
            const bool beatGroup = (s / kStepsPerBeat) % 2 == 0;
            g.setColour (beatGroup ? theme::panelHi.brighter (0.12f) : theme::panelHi);
            g.fillRoundedRectangle (grid.getX() + (float) s * stepW + 1.0f, y + 1.5f, stepW - 2.0f, laneH - 3.0f, 2.5f);
        }
    }

    // Bar lines
    g.setColour (theme::line.brighter (0.3f));
    for (int bar = 1; bar < kBars; ++bar)
    {
        const float x = grid.getX() + (float) (bar * kBeatsPerBar * kStepsPerBeat) * stepW;
        g.fillRect (x - 1.0f, grid.getY(), 2.0f, grid.getHeight());
    }

    // Hits: current pass bright, previous pass as a ghost.
    const double loopStart = std::floor (clock / kLoopBeats) * kLoopBeats;
    for (const auto& h : hits)
    {
        const bool current = h.beat >= loopStart;
        const double inLoop = h.beat - std::floor (h.beat / kLoopBeats) * kLoopBeats;
        const float x = grid.getX() + (float) (inLoop / kLoopBeats) * grid.getWidth();
        const float y = grid.getY() + (float) h.slot * laneH;
        const float alpha = (0.35f + 0.65f * h.velocity) * (current ? 1.0f : 0.22f);
        g.setColour (accent.withAlpha (alpha));
        g.fillRoundedRectangle (x, y + 3.0f, std::max (4.0f, stepW - 3.0f), laneH - 6.0f, 3.0f);
    }

    // Playhead
    const float px = grid.getX() + (float) ((clock - loopStart) / kLoopBeats) * grid.getWidth();
    g.setColour (theme::text.withAlpha (0.85f));
    g.fillRect (px - 1.0f, grid.getY(), 2.0f, grid.getHeight());
}

} // namespace v2m
