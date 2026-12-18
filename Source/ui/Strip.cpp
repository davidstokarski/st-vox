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
    auto make = [&] (const juce::String& id, const char* label, juce::Colour c)
    {
        auto k = std::make_unique<st::Knob> (proc.param (id), &proc.undoManager, label);
        k->setSize (st::Knob::Size::small);
        k->setLook (st::Knob::Look::arc);
        k->setColour (c);
        addAndMakeVisible (*k);
        knobs.push_back (std::move (k));
    };
    using style::Module;
    make (ids::tuneSpeed, "Tune", style::moduleColour (Module::tune));
    make (ids::essAmount, "De-Ess", style::moduleColour (Module::deEsser));
    make (ids::satMix, "Satur.", style::moduleColour (Module::saturation));
    make (ids::harmLevel, "Harm", st::Theme::get().accent);
    make (ids::reverbMain, "Reverb", style::reverbColour());
    make (ids::outputGain, "Out", st::Theme::get().accent);
    for (auto& id : { ids::optoAmount, ids::fetAmount, ids::multiAmount }) make (id, "Comp", style::moduleColour (Module::compressor));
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
    g.setColour (t.bg1);
    g.fillRect (getLocalBounds());
    const auto na = noteArea.toFloat();
    g.setGradientFill (juce::ColourGradient (t.displayGlow.withAlpha (0.45f), na.getCentreX(), na.getY() + na.getHeight() * 0.3f, t.displayGlow.withAlpha (0.0f), na.getRight() + 10.0f, na.getBottom(), true));
    g.fillRect (na);
    st::paint::fadedLine (g, { na.getRight() - 0.5f, 6.0f }, { na.getRight() - 0.5f, (float) getHeight() - 6.0f }, juce::Colours::white.withAlpha (0.08f), 1.0f, 0.3f);
    st::icons::draw (g, st::icons::Icon::power, powerArea.toFloat().reduced (3.0f), isOn (proc, ids::bypass) ? t.warning : t.textDim.withAlpha (0.7f), 1.4f);

    // the note being sung (Tune), or the name
    auto top = na.withTrimmedBottom (28.0f).withTrimmedTop (6.0f);
    const bool tuned = isOn (proc, ids::tuneOn);
    g.setFont (st::fonts::semibold (tuned ? 22.0f : 14.0f));
    g.setColour (tuned ? t.text.withAlpha (0.3f + 0.7f * presence) : t.accent2);
    if (! tuned || top.getHeight() < 46.0f) g.drawText (tuned ? note : juce::String ("Vox"), top, juce::Justification::centred, false);
    else
    {
        g.drawText (note, top.withTrimmedBottom (14.0f), juce::Justification::centred, false);
        g.setFont (st::fonts::medium (10.5f));
        g.setColour (t.textDim.withAlpha (0.3f + 0.7f * presence));
        const int c = juce::roundToInt (cents);
        g.drawText ((c > 0 ? "+" : "") + juce::String (c) + " ct", top.withTop (top.getCentreY() + 8.0f).withHeight (14.0f), juce::Justification::centred, false);
    }
    for (int i = 0; i < 3; ++i)
    {
        const auto r = sectionDot (i).toFloat();
        const bool on = isOn (proc, sectionId (i));
        g.setColour (on ? t.accent.withAlpha (0.28f) : juce::Colours::black.withAlpha (0.28f));
        g.fillRoundedRectangle (r, 5.0f);
        g.setColour (on ? t.text : t.textFaint);
        g.setFont (st::fonts::semibold (10.5f));
        g.drawText (kLetters[i], r, juce::Justification::centred, false);
    }

    const auto h = historyArea.toFloat();
    g.setColour (juce::Colours::black.withAlpha (0.3f));
    g.fillRoundedRectangle (h, 5.0f);
    constexpr float range = 48.0f;
    auto yOf = [&] (float db) { return juce::jmap (juce::jlimit (-range, 0.0f, db), -range, 0.0f, h.getBottom() - 3.0f, h.getY() + 3.0f); };
    const double fpp = 3.0 * reader.getFrameRate() / (double) juce::jmax (1.0f, h.getWidth());
    st::HistoryPaths paths;
    paths.build (reader, scroll.getPosition(), h.getX() - 2.0f, h.getRight(), fpp, yOf,
                 [&] (float gr) { return juce::jmap (juce::jlimit (0.0f, 24.0f, std::abs (gr)), 0.0f, 24.0f, h.getY() + 3.0f, h.getCentreY() + 8.0f); }, h.getBottom(), h.getY());
    g.saveState();
    g.reduceClipRegion (historyArea);
    const auto c = style::moduleColour (style::Module::compressor);
    g.setColour (t.textFaint.withAlpha (0.3f));
    g.fillPath (paths.inFill);
    g.setGradientFill (juce::ColourGradient (c.withAlpha (0.55f), 0.0f, h.getY(), c.withAlpha (0.12f), 0.0f, h.getBottom(), false));
    g.fillPath (paths.outFill);
    g.setColour (style::reductionColour());
    g.strokePath (paths.grLine, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.restoreState();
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
