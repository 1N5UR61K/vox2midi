#include "AudioClip.h"
#include "Theme.h"
#include "PluginProcessor.h"
#include "OfflineConverter.h"

namespace v2m
{

// ---------------------------------------------------------------------------
// WavePeaks
// ---------------------------------------------------------------------------
void WavePeaks::build (const juce::AudioBuffer<float>& b, juce::int64 from, juce::int64 to, int columns)
{
    columns = std::max (1, columns);
    peak = 0.0f;
    lo.assign ((size_t) columns, 0.0f);
    hi.assign ((size_t) columns, 0.0f);
    const juce::int64 len = std::max<juce::int64> (1, to - from);
    for (int c = 0; c < columns; ++c)
    {
        const auto a = from + len * c / columns, e = std::max (a + 1, from + len * (c + 1) / columns);
        float mn = 0.0f, mx = 0.0f;
        for (int ch = 0; ch < b.getNumChannels(); ++ch)
        {
            const float* p = b.getReadPointer (ch);
            const auto step = std::max<juce::int64> (1, (e - a) / 256);   // long columns: sample them
            for (auto i = a; i < e && i < b.getNumSamples(); i += step)
            {
                mn = std::min (mn, p[i]);
                mx = std::max (mx, p[i]);
            }
        }
        lo[(size_t) c] = mn;
        hi[(size_t) c] = mx;
        peak = std::max ({ peak, mx, -mn });
    }
}

void WavePeaks::draw (juce::Graphics& g, juce::Rectangle<float> r, float gain, juce::Colour c) const
{
    if (hi.empty()) return;
    gain *= 0.95f / std::max (peak, 0.02f);   // drawn to fill the height, whatever the level
    g.setColour (c);
    const float mid = r.getCentreY(), half = r.getHeight() * 0.5f;
    const float w = r.getWidth() / (float) hi.size();
    for (size_t i = 0; i < hi.size(); ++i)
    {
        const float top = mid - juce::jlimit (0.0f, 1.0f, hi[i] * gain) * half;
        const float bottom = mid - juce::jlimit (-1.0f, 0.0f, lo[i] * gain) * half;
        g.fillRect (r.getX() + (float) i * w, top, std::max (1.0f, w), std::max (1.0f, bottom - top));
    }
}

// ---------------------------------------------------------------------------
// AudioClipView
// ---------------------------------------------------------------------------
AudioClipView::AudioClipView (Vox2MidiProcessor& p) : proc (p)
{
    accent = theme::melody;
    menuButton.setTooltip ("Replace or clear the audio");
    menuButton.setWantsKeyboardFocus (false);
    menuButton.onClick = [this]
    {
        juce::PopupMenu m;
        m.addItem (1, "Replace audio...");
        m.addItem (2, "Clear");
        juce::Component::SafePointer<AudioClipView> safe (this);
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&menuButton),
                         [safe] (int r)
                         {
                             if (safe == nullptr) return;
                             if (r == 1 && safe->onReplace) safe->onReplace();
                             if (r == 2 && safe->onClear) safe->onClear();
                         });
    };
    addAndMakeVisible (menuButton);
    setTooltip ("Click to listen (click again to stop). Drag the ends to use only part of it,\n"
                "drag the gain up or down (double-click: 0 dB). Click the tempo to use it.");
}

AudioClipView::~AudioClipView()
{
    if (audio != nullptr) proc.stopPreview();
}

void AudioClipView::setAudio (const juce::File& f, std::shared_ptr<juce::AudioBuffer<float>> buf, double fileRate)
{
    proc.stopPreview();
    file = f;
    audio = std::move (buf);
    rate = fileRate;
    trimFrom = 0;
    trimTo = audio != nullptr ? audio->getNumSamples() : 0;
    gainDb = 0.0f;
    bpm = 0.0;
    keyText.clear();
    resized();
    analyse();
    repaint();
}

void AudioClipView::clear()
{
    proc.stopPreview();
    audio.reset();
    file = juce::File();
    peaks = {};
    pending.reset();
    analysing = false;
    repaint();
}

void AudioClipView::analyse()
{
    if (audio == nullptr) return;
    auto result = std::make_shared<Analysis>();
    pending = result;
    analysing = true;
    juce::Thread::launch ([result, buf = audio, r = rate]
    {
        const float* l = buf->getReadPointer (0);
        const float* rr = buf->getNumChannels() > 1 ? buf->getReadPointer (1) : nullptr;
        result->bpm = analysis::detectTempo (l, rr, buf->getNumSamples(), r, &result->confidence);
        std::vector<float> mono ((size_t) buf->getNumSamples());
        for (int i = 0; i < buf->getNumSamples(); ++i)
            mono[(size_t) i] = rr != nullptr ? 0.5f * (l[i] + rr[i]) : l[i];
        result->key = analysis::detectKey (mono.data(), (int) mono.size(), r);
        result->done = true;
    });
}

void AudioClipView::tick()
{
    if (analysing && pending != nullptr && pending->done)
    {
        analysing = false;
        bpm = pending->confidence >= 3.0 ? pending->bpm : 0.0;
        keyText = analysis::keyName (pending->key);
        repaint();
    }
    if (proc.isPreviewing() || drag != Drag::None)
        repaint();
}

juce::Rectangle<float> AudioClipView::waveArea() const
{
    return getLocalBounds().toFloat().reduced (6.0f, 4.0f).withTrimmedTop (12.0f).withTrimmedBottom (12.0f);
}

juce::Rectangle<float> AudioClipView::tempoArea() const
{
    auto r = getLocalBounds().toFloat().reduced (6.0f, 2.0f);
    return r.removeFromBottom (12.0f).withWidth (std::min (r.getWidth() * 0.6f, 180.0f));
}

juce::Rectangle<float> AudioClipView::gainArea() const
{
    auto r = getLocalBounds().toFloat().reduced (6.0f, 2.0f);
    return r.removeFromBottom (12.0f).removeFromRight (90.0f);
}

float AudioClipView::sampleToX (juce::int64 s) const
{
    const auto w = waveArea();
    const auto len = audio != nullptr ? std::max (1, audio->getNumSamples()) : 1;
    return w.getX() + (float) ((double) s / len) * w.getWidth();
}

juce::int64 AudioClipView::xToSample (float x) const
{
    const auto w = waveArea();
    const auto len = audio != nullptr ? audio->getNumSamples() : 0;
    return juce::jlimit<juce::int64> (0, len, (juce::int64) ((x - w.getX()) / std::max (1.0f, w.getWidth()) * (float) len));
}

void AudioClipView::play (juce::int64 from)
{
    if (audio == nullptr) return;
    proc.startPreview (audio, rate, juce::jlimit (trimFrom, trimTo, from), trimTo, getGain());
}

void AudioClipView::resized()
{
    menuButton.setBounds (getWidth() - 30, 2, 26, 14);
    if (audio != nullptr)
        peaks.build (*audio, 0, audio->getNumSamples(), (int) waveArea().getWidth());
}

void AudioClipView::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (0.5f);
    g.setColour (theme::panelHi);
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (theme::line);
    g.drawRoundedRectangle (r, 6.0f, 1.0f);
    if (audio == nullptr) return;

    const auto w = waveArea();
    const float gain = getGain();
    peaks.draw (g, w, gain, accent.withAlpha (0.85f));

    // The parts left out by the trim
    const float x1 = sampleToX (trimFrom), x2 = sampleToX (trimTo);
    g.setColour (theme::panel.withAlpha (0.75f));
    g.fillRect (juce::Rectangle<float> (w.getX(), w.getY(), x1 - w.getX(), w.getHeight()));
    g.fillRect (juce::Rectangle<float> (x2, w.getY(), w.getRight() - x2, w.getHeight()));
    g.setColour (theme::text);
    g.fillRect (x1 - 1.0f, w.getY() - 2.0f, 2.0f, w.getHeight() + 4.0f);
    g.fillRect (x2 - 1.0f, w.getY() - 2.0f, 2.0f, w.getHeight() + 4.0f);

    // Playhead
    if (proc.isPreviewing())
    {
        const float px = sampleToX ((juce::int64) proc.getPreviewPosition());
        g.setColour (theme::text.withAlpha (0.8f));
        g.fillRect (px - 0.5f, w.getY(), 1.5f, w.getHeight());
    }

    // File name (top left), tempo + key (bottom left), gain (bottom right)
    g.setFont (theme::font (10.5f, true));
    g.setColour (theme::dim);
    const double used = (double) (trimTo - trimFrom) / rate;
    g.drawText (file.getFileName() + "  (" + juce::String (used, 1) + " s)",
                getLocalBounds().toFloat().reduced (6.0f, 1.0f).removeFromTop (12.0f).withTrimmedRight (32.0f),
                juce::Justification::centredLeft, true);

    juce::String info = analysing ? juce::String ("listening for tempo and key...")
                                  : (bpm > 0.0 ? juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.01 ? 0 : 2) + " BPM" : juce::String ("no clear beat"))
                                    + "  " + (keyText.isNotEmpty() ? keyText : juce::String ("no clear key"));
    g.setColour (bpm > 0.0 ? accent : theme::dim);
    g.drawText (info, tempoArea(), juce::Justification::centredLeft, true);

    g.setColour (drag == Drag::Gain ? theme::text : theme::dim);
    g.drawText ("gain " + juce::String (gainDb >= 0 ? "+" : "") + juce::String (gainDb, 1) + " dB", gainArea(), juce::Justification::centredRight);
}

void AudioClipView::mouseMove (const juce::MouseEvent& e)
{
    if (audio == nullptr) return;
    const float x1 = sampleToX (trimFrom), x2 = sampleToX (trimTo);
    if (std::abs (e.position.x - x1) < 5.0f || std::abs (e.position.x - x2) < 5.0f)
        setMouseCursor (juce::MouseCursor::LeftRightResizeCursor);
    else if (gainArea().contains (e.position))
        setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    else if (tempoArea().contains (e.position) && bpm > 0.0)
        setMouseCursor (juce::MouseCursor::PointingHandCursor);
    else
        setMouseCursor (juce::MouseCursor::NormalCursor);
}

void AudioClipView::mouseDown (const juce::MouseEvent& e)
{
    if (audio == nullptr) return;
    drag = Drag::None;
    const float x1 = sampleToX (trimFrom), x2 = sampleToX (trimTo);
    if (std::abs (e.position.x - x1) < 5.0f) { drag = Drag::TrimStart; return; }
    if (std::abs (e.position.x - x2) < 5.0f) { drag = Drag::TrimEnd; return; }
    if (gainArea().contains (e.position)) { drag = Drag::Gain; dragGainStart = gainDb; return; }
    if (tempoArea().contains (e.position) && bpm > 0.0)
    {
        if (proc.isSyncedToHost())
        {
            if (onStatus) onStatus ("The tempo follows the DAW. Turn Sync off to use " + juce::String (bpm, 2) + " BPM.");
        }
        else
        {
            proc.setBpm (bpm);
            if (onStatus) onStatus ("Tempo set to " + juce::String (bpm, 2) + " BPM, as heard in the file");
        }
        return;
    }
    if (proc.isPreviewing()) proc.stopPreview();
    else play (std::abs (e.position.x - x1) < 1.0f ? trimFrom : xToSample (e.position.x));
}

void AudioClipView::mouseDrag (const juce::MouseEvent& e)
{
    const auto len = audio != nullptr ? (juce::int64) audio->getNumSamples() : 0;
    const auto minLen = (juce::int64) (rate * 0.1);
    if (drag == Drag::TrimStart) trimFrom = juce::jlimit<juce::int64> (0, std::max<juce::int64> (0, trimTo - minLen), xToSample (e.position.x));
    else if (drag == Drag::TrimEnd) trimTo = juce::jlimit<juce::int64> (std::min (len, trimFrom + minLen), len, xToSample (e.position.x));
    else if (drag == Drag::Gain) gainDb = juce::jlimit (-24.0f, 24.0f, std::round ((dragGainStart - (float) e.getDistanceFromDragStartY() * 0.2f) * 2.0f) / 2.0f);
    repaint();
}

void AudioClipView::mouseUp (const juce::MouseEvent&)
{
    if (drag == Drag::Gain && proc.isPreviewing())
        play ((juce::int64) proc.getPreviewPosition());   // hear the new gain
    drag = Drag::None;
    repaint();
}

void AudioClipView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (gainArea().contains (e.position)) { gainDb = 0.0f; repaint(); }
}

// ---------------------------------------------------------------------------
// AudioFilePreview
// ---------------------------------------------------------------------------
AudioFilePreview::AudioFilePreview (Vox2MidiProcessor& p) : proc (p)
{
    setSize (260, 120);
}

AudioFilePreview::~AudioFilePreview()
{
    proc.stopPreview();
}

void AudioFilePreview::selectedFileChanged (const juce::File& f)
{
    if (f == file) return;
    file = f;
    audio.reset();
    peaks = {};
    seconds = 0.0;
    if (f.existsAsFile())
    {
        audio = readAudioFile (f, rate, 30.0);   // the first 30 s are plenty to hear it
        if (audio != nullptr)
        {
            juce::AudioFormatManager fm;
            fm.registerBasicFormats();
            if (std::unique_ptr<juce::AudioFormatReader> r (fm.createReaderFor (f)); r != nullptr)
                seconds = (double) r->lengthInSamples / r->sampleRate;
            peaks.build (*audio, 0, audio->getNumSamples(), getWidth() - 16);
            proc.startPreview (audio, rate, 0, audio->getNumSamples(), 1.0f);
        }
    }
    if (audio == nullptr) proc.stopPreview();
    repaint();
}

void AudioFilePreview::paint (juce::Graphics& g)
{
    auto r = getLocalBounds().toFloat().reduced (4.0f);
    g.setColour (theme::panelHi);
    g.fillRoundedRectangle (r, 6.0f);
    r = r.reduced (4.0f);
    g.setFont (theme::font (11.0f, true));
    g.setColour (theme::dim);
    if (audio == nullptr)
    {
        g.drawText ("Pick an audio file to hear it", r, juce::Justification::centred);
        return;
    }
    g.drawText (file.getFileName(), r.removeFromTop (14.0f), juce::Justification::centredLeft, true);
    g.drawText (juce::String (seconds, 1) + " s   (click: play / stop)", r.removeFromBottom (14.0f), juce::Justification::centredLeft, true);
    peaks.draw (g, r, 1.0f, theme::melody.withAlpha (0.85f));
}

void AudioFilePreview::mouseDown (const juce::MouseEvent&)
{
    if (proc.isPreviewing()) proc.stopPreview();
    else if (audio != nullptr) proc.startPreview (audio, rate, 0, audio->getNumSamples(), 1.0f);
}

} // namespace v2m
