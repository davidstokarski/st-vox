#include "Strip.h"

namespace stvox
{

namespace
{
    constexpr int noteWidth = 104;
    const char* const kLetters[] = { "C", "H", "FX" };
    juce::String sectionId (int i) { return i == 0 ? ids::correctionOn : i == 1 ? ids::harmoniesOn : ids::effectsOn; }
}

StripView::StripView (StVoxProcessor& p) : proc (p), reader (p.getEngine().comp.history, 1024, 200.0f)
{
    auto make = [&] (const juce::String& id, const char* label)
    {
        auto k = std::make_unique<st::Knob> (proc.param (id), &proc.undoManager, label);
        k->setSize (st::Knob::Size::small);
        k->setColour (style::controlColour());
        const auto range = proc.param (id).getNormalisableRange();
        k->setBipolar (std::abs (range.start + range.end) < 0.01f);
        addAndMakeVisible (*k);
        knobs.push_back (std::move (k));
    };
    make (ids::tuneSpeed, "Tune");
    make (ids::essAmount, "De-Ess");
    make (ids::satMix, "Satur.");
    make (ids::harmLevel, "Harm");
    make (ids::reverbMain, "Reverb");
    make (ids::outputGain, "Out");
    for (auto& id : { ids::optoAmount, ids::fetAmount, ids::multiAmount }) make (id, "Comp");
    startTimerHz (30);
}

StripView::~StripView() { stopTimer(); }

int StripView::knobWidth (int h) { return juce::jlimit (52, 64, juce::roundToInt ((float) h * 0.38f)); }
int StripView::historyWidth (int h) { return juce::jlimit (90, 200, h); }
int StripView::widthFor (int h) { return noteWidth + historyWidth (h) + 12 + shownKnobs * knobWidth (h) + 14; }

juce::Rectangle<int> StripView::sectionDot (int i) const
{
    return juce::Rectangle<int> (28, 18).withPosition (noteArea.getX() + 8 + i * 30, noteArea.getBottom() - 26);
}

void StripView::resized()
{
    auto r = getLocalBounds();
    noteArea = r.removeFromLeft (noteWidth);
    powerArea = juce::Rectangle<int> (noteArea.getX() + 4, noteArea.getY() + 4, 20, 20);
    historyArea = r.removeFromLeft (historyWidth (getHeight())).reduced (0, 6);
    r.removeFromLeft (12);
    const int kw = knobWidth (getHeight()), kh = juce::jmin (r.getHeight() - 8, kw + 18);
    auto row = r.withSizeKeepingCentre (kw * shownKnobs, kh).withX (r.getX());
    auto place = [&] (size_t i) { knobs[i]->setBounds (row.removeFromLeft (kw)); };
    place (0);
    place (1);
    const auto comp = row.removeFromLeft (kw);
    for (size_t i = 6; i < 9; ++i) knobs[i]->setBounds (comp);
    for (size_t i = 2; i < 6; ++i) place (i);
    const int type = choice (proc, ids::compType);
    for (int i = 0; i < 3; ++i) knobs[(size_t) (6 + i)]->setVisible (i == type);
}

void StripView::timerCallback()
{
    const auto peak = reader.peakOfNewest (reader.update());
    scroll.update (1.0 / 30.0, reader.end(), reader.getFrameRate());
    reduction = peak.grDb < reduction ? peak.grDb : reduction + 0.25f * (peak.grDb - reduction);
    auto& tune = proc.getEngine().tune;
    const bool singing = tune.meterOut.load() > 1.0f;
    if (singing) { note = noteName (juce::jmax (0, tune.meterTarget.load())); cents += 0.4f * (tune.meterCents.load() - cents); }
    presence += ((singing ? 1.0f : 0.0f) - presence) * (singing ? 0.7f : 0.12f);
    const int type = choice (proc, ids::compType);
    for (int i = 0; i < 3; ++i) knobs[(size_t) (6 + i)]->setVisible (i == type);
    repaint (historyArea.expanded (2));
    repaint (noteArea);
}

void StripView::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const bool bypassed = isOn (proc, ids::bypass);
    g.setColour (t.bg1);
    g.fillRect (getLocalBounds());
    const auto na = noteArea.toFloat();
    g.setGradientFill (juce::ColourGradient (t.displayGlow.withAlpha (0.4f), na.getCentreX(), na.getY() + na.getHeight() * 0.3f, t.displayGlow.withAlpha (0.0f), na.getRight() + 10.0f, na.getBottom(), true));
    g.fillRect (na);
    st::paint::fadedLine (g, { na.getRight() - 0.5f, 6.0f }, { na.getRight() - 0.5f, (float) getHeight() - 6.0f }, juce::Colours::white.withAlpha (0.1f), 0.8f, 0.3f);
    // lit while it works, like every power symbol
    st::icons::draw (g, st::icons::Icon::power, powerArea.toFloat().reduced (3.0f), bypassed ? t.textFaint.withAlpha (0.6f) : style::controlColour(), 1.4f);

    // the note being sung (Tune), or the name
    const float there = bypassed ? 0.5f : 1.0f;
    auto top = na.withTrimmedBottom (28.0f).withTrimmedTop (6.0f);
    const bool tuned = isOn (proc, ids::tuneOn);
    g.setFont (st::fonts::semibold (tuned ? 22.0f : 14.0f));
    g.setColour ((tuned ? t.text.withAlpha (0.3f + 0.7f * presence) : t.text).withMultipliedAlpha (there));
    if (! tuned || top.getHeight() < 46.0f) g.drawText (tuned ? note : juce::String ("Vox"), top, juce::Justification::centred, false);
    else
    {
        g.drawText (note, top.withTrimmedBottom (14.0f), juce::Justification::centred, false);
        // how far Tune pulls it: the number in purple, its unit in grey
        const int c = juce::roundToInt (cents);
        const auto number = (c > 0 ? "+" : "") + juce::String (c);
        const auto strong = st::fonts::semibold (11.5f), plain = st::fonts::medium (11.5f);
        const float w = st::fonts::stringWidth (strong, number), u = st::fonts::stringWidth (plain, "ct"), x = top.getCentreX() - 0.5f * (w + 3.0f + u), y = top.getCentreY() + 8.0f;
        const float a = (0.3f + 0.7f * presence) * there;
        g.setFont (strong);
        g.setColour (style::liveColour().interpolatedWith (juce::Colours::white, 0.2f).withAlpha (a));
        g.drawText (number, juce::Rectangle<float> (x, y, w + 3.0f, 14.0f), juce::Justification::centredLeft, false);
        g.setFont (plain);
        g.setColour (t.textFaint.withAlpha (a));
        g.drawText ("ct", juce::Rectangle<float> (x + w + 3.0f, y, u + 3.0f, 14.0f), juce::Justification::centredLeft, false);
    }
    for (int i = 0; i < 3; ++i)
    {
        const auto r = sectionDot (i).toFloat();
        const bool on = isOn (proc, sectionId (i));
        const auto c = style::controlColour();
        g.setColour (on ? c.interpolatedWith (t.bg1, 0.7f) : juce::Colour (0xff0a090c).withAlpha (0.55f));
        g.fillRoundedRectangle (r, r.getHeight() * 0.5f);
        g.setColour (on ? c.withAlpha (0.6f) : juce::Colours::white.withAlpha (0.1f));
        g.drawRoundedRectangle (r.reduced (0.4f), r.getHeight() * 0.5f - 0.4f, 0.8f);
        g.setColour (on ? t.text : t.textFaint);
        g.setFont (st::fonts::semibold (11.0f));
        g.drawText (kLetters[i], r, juce::Justification::centred, false);
    }

    // three seconds of level with threads below it, and what is taken away in purple from above
    const auto h = historyArea.toFloat();
    style::paintWell (g, h, 7.6f);
    constexpr float range = 48.0f;
    auto yOf = [&] (float db) { return juce::jmap (juce::jlimit (-range, 0.0f, db), -range, 0.0f, h.getBottom() - 3.0f, h.getY() + 3.0f); };
    const double fpp = 3.0 * reader.getFrameRate() / (double) juce::jmax (1.0f, h.getWidth());
    st::HistoryPaths paths;
    paths.build (reader, scroll.getPosition(), h.getX() - 2.0f, h.getRight(), fpp, yOf,
                 [&] (float gr) { return juce::jmap (juce::jlimit (0.0f, 24.0f, std::abs (gr)), 0.0f, 24.0f, h.getY() + 3.0f, h.getCentreY() + 8.0f); }, h.getBottom(), h.getY());
    const juce::Graphics::ScopedSaveState state (g);
    juce::Path shape;
    shape.addRoundedRectangle (h, 7.6f);
    g.reduceClipRegion (shape);
    const auto level = t.spectrum.withMultipliedAlpha (there), live = style::reductionColour().withMultipliedAlpha (there);
    auto faded = [&] (juce::Colour c, float alpha)
    {
        juce::ColourGradient f (c.withMultipliedAlpha (0.0f), h.getX(), 0.0f, c.withMultipliedAlpha (alpha), h.getRight(), 0.0f, false);
        f.addColour (0.14, c.withMultipliedAlpha (alpha));
        return f;
    };
    g.setGradientFill (faded (level, 0.12f));
    g.fillPath (paths.outFill);
    for (int i = 1; i <= 3; ++i)
    {
        const float k = 1.0f - 0.25f * (float) i;
        g.setGradientFill (faded (level, 0.34f - 0.08f * (float) i));
        g.strokePath (paths.outLine, juce::PathStrokeType (0.7f), juce::AffineTransform::scale (1.0f, k).translated (0.0f, h.getBottom() * (1.0f - k)));
    }
    g.setGradientFill (faded (level, 0.8f));
    g.strokePath (paths.outLine, juce::PathStrokeType (1.1f, juce::PathStrokeType::curved));
    g.setGradientFill (faded (live, 0.22f));
    g.fillPath (paths.grFill);
    g.setGradientFill (faded (live, 1.0f));
    g.strokePath (paths.grLine, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void StripView::mouseMove (const juce::MouseEvent& e)
{
    bool hand = powerArea.expanded (2).contains (e.getPosition());
    for (int i = 0; i < 3; ++i) hand = hand || sectionDot (i).contains (e.getPosition());
    setMouseCursor (hand ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
}

void StripView::mouseDown (const juce::MouseEvent& e)
{
    juce::String id;
    if (powerArea.expanded (2).contains (e.getPosition())) id = ids::bypass;
    for (int i = 0; i < 3; ++i) if (sectionDot (i).contains (e.getPosition())) id = sectionId (i);
    if (id.isEmpty()) return;
    setParams (proc, proc.param (id).getName (48), { { id, isOn (proc, id) ? 0.0f : 1.0f } });
    repaint();
}

} // namespace stvox
