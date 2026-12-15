#include "BeatSequencer.h"
#include "Theme.h"
#include "PluginProcessor.h"

namespace v2m
{

namespace
{
constexpr int kShownSteps = 2 * SeqPattern::kBeatsPerBar * SeqPattern::kStepsPerBeat;   // 2 bars on screen
constexpr double kShownBeats = 2.0 * SeqPattern::kBeatsPerBar;
constexpr int kVisibleLanes = kPadsPerSet;
constexpr float kMaxLaneScroll = (float) (kNumDrumSlots - kVisibleLanes);
}

BeatSequencer::BeatSequencer (Vox2MidiProcessor& p) : proc (p)
{
    bars2.setTooltip ("Loop 2 bars");
    bars4.setTooltip ("Loop 4 bars (two pages of 2 bars)");
    bars2.onClick = [this] { setBars (2); };
    bars4.onClick = [this] { setBars (4); };
    page1.setTooltip ("Show bars 1-2");
    page2.setTooltip ("Show bars 3-4");
    page1.onClick = [this] { page = 0; updateButtons(); repaint(); };
    page2.onClick = [this] { page = 1; updateButtons(); repaint(); };

    overdubButton.setClickingTogglesState (true);
    overdubButton.setTooltip ("Overdub on: what you play is added to the loop (up to 8 notes on a step, then the oldest goes).\n"
                              "Off: what you play on a step replaces what was there.");
    overdubAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::seqOverdub, overdubButton);

    refreshButton.setClickingTogglesState (true);
    refreshButton.setTooltip ("Refresh on: each pass keeps only what you play in it; the rest fades out\n"
                              "once the playhead has passed. Off: the loop keeps everything and keeps playing it.");
    refreshAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::seqRefresh, refreshButton);

    playButton.setClickingTogglesState (true);
    playButton.setTooltip ("Send the loop's notes as MIDI on every pass (the notes you play live always go out)");
    playAtt = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment> (proc.apvts, ParamIDs::seqPlay, playButton);

    eraseButton.setTooltip ("Erase every note in the loop");
    eraseButton.onClick = [this]
    {
        proc.eraseLoop();
        if (onStatus) onStatus ("Loop erased");
    };

    for (auto* b : { &bars2, &bars4, &page1, &page2, &overdubButton, &refreshButton, &playButton, &eraseButton })
        addAndMakeVisible (b);
    updateButtons();
}

BeatSequencer::~BeatSequencer() = default;

void BeatSequencer::setAccent (juce::Colour c)
{
    accent = c;
    repaint();
}

void BeatSequencer::setBars (int bars)
{
    if (auto* prm = proc.apvts.getParameter (ParamIDs::seqBars))
    {
        prm->beginChangeGesture();
        prm->setValueNotifyingHost (prm->convertTo0to1 (bars == 4 ? 1.0f : 0.0f));
        prm->endChangeGesture();
    }
    if (bars == 2) page = 0;
    updateButtons();
    repaint();
}

void BeatSequencer::updateButtons()
{
    const bool four = proc.apvts.getRawParameterValue (ParamIDs::seqBars)->load() > 0.5f;
    bars2.setToggleState (! four, juce::dontSendNotification);
    bars4.setToggleState (four, juce::dontSendNotification);
    page1.setVisible (four);
    page2.setVisible (four);
    if (! four) page = 0;

    // The page the playhead is on gets a dot of colour.
    const double inLoop = clock - std::floor (clock / (four ? 16.0 : 8.0)) * (four ? 16.0 : 8.0);
    const int playing = four && inLoop >= kShownBeats ? 1 : 0;
    page1.setToggleState (page == 0, juce::dontSendNotification);
    page2.setToggleState (page == 1, juce::dontSendNotification);
    page1.setColour (juce::TextButton::textColourOffId, playing == 0 ? accent : theme::dim);
    page2.setColour (juce::TextButton::textColourOffId, playing == 1 ? accent : theme::dim);
}

void BeatSequencer::refresh()
{
    const int set = proc.getPadSet();
    if (set != shownSet)
    {
        shownSet = set;   // a new pad set: show its lanes
        laneScroll = juce::jlimit (0.0f, kMaxLaneScroll, (float) (set * kPadsPerSet));
    }
    proc.copyPattern (pattern);
    clock = proc.getBeatClock();
    running = proc.isRunning();
    updateButtons();
    repaint();
}

juce::Rectangle<float> BeatSequencer::gridArea() const
{
    auto r = getLocalBounds().toFloat().reduced (12.0f, 8.0f);
    r.removeFromTop (30.0f);
    r.removeFromLeft (52.0f);
    r.removeFromRight (8.0f);   // the lane scroll bar
    return r;
}

void BeatSequencer::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    // Up / down through the 8 lanes (about one lane per notch).
    const float d = std::abs (w.deltaY) >= std::abs (w.deltaX) ? w.deltaY : 0.0f;
    laneScroll = juce::jlimit (0.0f, kMaxLaneScroll, laneScroll - d * 6.0f);
    repaint();
}

void BeatSequencer::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat();
    g.setColour (theme::panel);
    g.fillRoundedRectangle (r, 10.0f);

    r = r.reduced (12.0f, 8.0f);
    g.setFont (theme::font (11.0f, true));
    g.setColour (theme::dim);
    g.drawText ("BEAT LOOP", r.removeFromTop (24.0f), juce::Justification::centredLeft);

    const auto grid = gridArea();

    // The lanes: one per pad, four on screen at a time (scrolled with the wheel).
    const float laneH = grid.getHeight() / (float) kVisibleLanes;
    const float stepW = grid.getWidth() / (float) kShownSteps;
    auto laneY = [&] (int lane) { return grid.getY() + ((float) lane - laneScroll) * laneH; };

    const auto laneClip = grid.withLeft (grid.getX() - 52.0f).toNearestInt();

    // Lanes and step cells
    {
    juce::Graphics::ScopedSaveState clipLanes (g);
    g.reduceClipRegion (laneClip);
    for (int lane = 0; lane < kNumDrumSlots; ++lane)
    {
        const float y = laneY (lane);
        if (y + laneH < grid.getY() || y > grid.getBottom()) continue;
        g.setColour (lane / kPadsPerSet == proc.getPadSet() ? theme::dim : theme::dim.withAlpha (0.6f));
        g.setFont (theme::font (std::min (11.0f, laneH * 0.8f), true));
        g.drawText (proc.getPadName (lane).toUpperCase(),
                    juce::Rectangle<float> (grid.getX() - 52.0f, y, 50.0f, laneH), juce::Justification::centredLeft, true);

        for (int s = 0; s < kShownSteps; ++s)
        {
            const bool beatGroup = (s / SeqPattern::kStepsPerBeat) % 2 == 0;
            g.setColour (beatGroup ? theme::panelHi.brighter (0.12f) : theme::panelHi);
            g.fillRoundedRectangle (grid.getX() + (float) s * stepW + 1.0f, y + 1.5f, stepW - 2.0f, laneH - 3.0f, 2.5f);
        }
    }
    }

    // Bar line between the two shown bars, and bar numbers
    g.setColour (theme::line.brighter (0.3f));
    const float mid = grid.getX() + grid.getWidth() * 0.5f;
    g.fillRect (mid - 1.0f, grid.getY(), 2.0f, grid.getHeight());
    g.setColour (theme::dim);
    g.setFont (theme::font (10.0f, true));
    for (int b = 0; b < 2; ++b)
        g.drawText (juce::String (page * 2 + b + 1), juce::Rectangle<float> (grid.getX() + grid.getWidth() * 0.5f * (float) b + 3.0f,
                                                                              grid.getY() - 13.0f, 30.0f, 12.0f),
                    juce::Justification::centredLeft);

    // Notes
    const double loopBeats = pattern.loopBeats();
    juce::ignoreUnused (stepW);
    const int64_t passStart = (int64_t) std::floor (clock / loopBeats) * pattern.loopSteps();
    const bool refreshing = proc.isRefreshActive();
    const auto q = proc.getQuantize();

    {
    juce::Graphics::ScopedSaveState clipNotes (g);
    g.reduceClipRegion (laneClip);
    for (int s = 0; s < pattern.loopSteps(); ++s)
    {
        const auto& step = pattern.steps[(size_t) s];
        for (int i = 0; i < step.count; ++i)
        {
            const auto& n = step.notes[(size_t) i];
            if (n.lane < 0 || n.lane >= kNumDrumSlots) continue;
            double pos = q.snap ((double) n.pos);   // drawn where it plays
            if (pos >= loopBeats) pos -= loopBeats;
            const int notePage = pattern.bars == 4 && pos >= kShownBeats ? 1 : 0;
            const double inPage = pos - notePage * kShownBeats;
            const float x = grid.getX() + (float) (inPage / kShownBeats) * grid.getWidth();
            const float y = laneY (n.lane);
            auto box = juce::Rectangle<float> (x, y + 3.0f, std::max (4.0f, stepW - 3.0f), laneH - 6.0f);
            const float vel = 0.35f + 0.65f * (float) n.velocity / 127.0f;

            if (notePage != page)
            {
                // The other page, as a faint ghost
                g.setColour (accent.withAlpha (0.22f));
                g.drawRoundedRectangle (box.reduced (0.5f), 3.0f, 1.0f);
                continue;
            }
            const bool current = n.absStep >= passStart;
            const float alpha = vel * (current ? 1.0f : refreshing ? 0.22f : 0.5f);
            g.setColour (accent.withAlpha (alpha));
            g.fillRoundedRectangle (box, 3.0f);
        }
    }
    }

    // The lane scroll bar: where the four lanes on screen are among the 8.
    {
        const auto track = juce::Rectangle<float> (grid.getRight() + 3.0f, grid.getY(), 4.0f, grid.getHeight());
        g.setColour (theme::panelHi);
        g.fillRoundedRectangle (track, 2.0f);
        const float frac = (float) kVisibleLanes / (float) kNumDrumSlots;
        g.setColour (theme::line.brighter (0.35f));
        g.fillRoundedRectangle (track.withHeight (track.getHeight() * frac)
                                     .withY (track.getY() + track.getHeight() * laneScroll / (float) kNumDrumSlots), 2.0f);
    }

    // Playhead, on the page it's playing
    const double inLoop = clock - std::floor (clock / loopBeats) * loopBeats;
    const int playingPage = pattern.bars == 4 && inLoop >= kShownBeats ? 1 : 0;
    if (playingPage == page)
    {
        const float px = grid.getX() + (float) ((inLoop - playingPage * kShownBeats) / kShownBeats) * grid.getWidth();
        g.setColour (theme::text.withAlpha (running ? 0.85f : 0.35f));
        g.fillRect (px - 1.0f, grid.getY(), 2.0f, grid.getHeight());
    }

    // Refresh clicked on, waiting for the top of the loop
    if (proc.apvts.getRawParameterValue (ParamIDs::seqRefresh)->load() > 0.5f && ! refreshing)
    {
        g.setColour (accent);
        g.setFont (theme::font (11.0f, true));
        g.drawText ("Refresh starts at the top of the loop", juce::Rectangle<float> (grid.getX(), grid.getY() - 14.0f, grid.getWidth(), 12.0f),
                    juce::Justification::centredRight);
    }
    else if (! running)
    {
        g.setColour (theme::dim);
        g.setFont (theme::font (11.0f, true));
        g.drawText (proc.isHostControlled() ? "STOPPED - starts with the DAW" : "STOPPED - press Play",
                    juce::Rectangle<float> (grid.getX(), grid.getY() - 14.0f, grid.getWidth(), 12.0f), juce::Justification::centredRight);
    }
}

void BeatSequencer::resized()
{
    auto r = getLocalBounds().reduced (12, 8).removeFromTop (24);
    r.removeFromLeft (74);
    auto place = [&r] (juce::Component& c, int w) { c.setBounds (r.removeFromLeft (w)); r.removeFromLeft (4); };

    place (bars2, 48);
    place (bars4, 48);
    r.removeFromLeft (6);
    place (page1, 38);
    place (page2, 38);

    auto right = r;
    eraseButton.setBounds (right.removeFromRight (52));
    right.removeFromRight (6);
    playButton.setBounds (right.removeFromRight (70));
    right.removeFromRight (4);
    refreshButton.setBounds (right.removeFromRight (64));
    right.removeFromRight (4);
    overdubButton.setBounds (right.removeFromRight (66));
}

} // namespace v2m
