#include "Strip.h"

namespace stvox
{

StripView::StripView (StVoxProcessor& p) : CardView (p), proc (p)
{
    seen = proc.getEngine().tune.history.getWritten();
    head = seen;
}

juce::String StripView::keyText() const
{
    const auto scale = proc.getScale();
    const auto name = getScaleNames()[(int) scale];
    return scale == Scale::custom || scale == Scale::chromatic ? name : getRootNames()[choice (proc, ids::root)] + " " + name;
}

bool StripView::advance (double dt)
{
    proc.getEngine().watchPitchForCard();       // the notes show with Tune off too
    auto& tune = proc.getEngine().tune;
    const auto& history = tune.history;
    const auto written = history.getWritten();
    const double rate = juce::jmax (1.0, history.getFrameRate()), before = head;
    const float oldCents = cents, oldPresence = presence, oldMiddle = middle;

    // follows the newest frame at an even pace
    if (written < seen || std::abs ((double) written - head) > 0.5 * rate) head = written;
    else head = juce::jmin ((double) written, head + dt * rate + 0.15 * ((double) written - 2.0 - head - dt * rate));
    seen = written;

    const bool singing = tune.meterOut.load() > 1.0f;
    if (singing)
    {
        note = noteName (juce::jmax (0, tune.meterTarget.load()));
        cents += (1.0f - (float) std::exp (-dt / 0.06)) * (tune.meterCents.load() - cents);
        // the view follows the voice slowly, and only when it leaves the middle rows
        if (const float away = tune.meterOut.load() - middle; std::abs (away) > 2.5f) middle += away * (float) (1.0 - std::exp (-dt / (std::abs (away) > 6.0f ? 0.15 : 0.6)));
    }
    presence += ((singing ? 1.0f : 0.0f) - presence) * (1.0f - (float) std::exp (-dt / (singing ? 0.03 : 0.25)));
    if (presence < 0.002f) presence = 0.0f;
    return std::abs (head - before) > 0.01 || std::abs (cents - oldCents) > 0.05f || std::abs (presence - oldPresence) > 0.001f || std::abs (middle - oldMiddle) > 0.001f;
}

void StripView::paintNotes (juce::Graphics& g, juce::Rectangle<float> r) const
{
    const auto& t = st::Theme::get();
    const auto& history = proc.getEngine().tune.history;
    const float row = r.getHeight() / (float) rows;
    auto yOf = [&] (float n) { return r.getCentreY() - (n - middle) * row; };

    // every other row a little lighter, like the keys behind a piano roll
    for (int n = (int) middle - rows; n <= (int) middle + rows; ++n)
        if (const auto y = yOf ((float) n); (n & 1) != 0 && y > r.getY() - row && y < r.getBottom() + row)
        {
            g.setColour (juce::Colours::white.withAlpha (0.022f));
            g.fillRect (juce::Rectangle<float> (r.getX(), y - 0.5f * row, r.getWidth(), row));
        }

    const double perPixel = seconds * juce::jmax (1.0, history.getFrameRate()) / (double) juce::jmax (1.0f, r.getWidth());
    const double end = head, right = r.getRight() - 12.0f;
    const auto written = (double) history.getWritten(), oldest = juce::jmax (0.0, written - (double) st::LevelHistory::kSize + 64.0);
    const float thick = juce::jmin (12.0f, row * 0.85f);
    juce::Path sung, heard, bars;
    bool open = false;
    constexpr float leap = 4.0f;           // semitones: further apart is a new note (or a slip of the detector), not a slide
    st::LevelHistory::Frame before { 0.0f, 0.0f, 0.0f, 0.0f };
    float barStart = 0.0f, barNote = 0.0f;
    auto closeBar = [&] (float x)
    {
        if (barNote > 0.0f && x - barStart > 2.0f) bars.addRoundedRectangle (barStart, yOf (barNote) - 0.5f * thick, x - barStart, thick, juce::jmin (4.0f, 0.5f * (x - barStart)));
        barNote = 0.0f;
    };
    // whole steps of frames, so that the lines glide instead of changing shape
    const double step = juce::jmax (1.0, std::floor (2.0 * perPixel));
    for (double f = std::ceil ((end - (right - r.getX()) * perPixel) / step) * step; f < juce::jmin (end, written); f += step)
    {
        const float x = (float) (right - (end - f) / perPixel);
        const auto frame = f >= oldest ? history.read ((uint32_t) f) : st::LevelHistory::Frame { 0.0f, 0.0f, 0.0f, 0.0f };
        const bool sounds = frame.inDb > 1.0f && frame.outDb > 1.0f;
        if (! sounds) { closeBar (x); open = false; continue; }
        if (! juce::exactlyEqual (barNote, frame.detDb)) { closeBar (x); barNote = frame.detDb; barStart = x; }
        const juce::Point<float> a (x, yOf (frame.inDb)), b (x, yOf (frame.outDb));
        if (open && std::abs (frame.inDb - before.inDb) < leap && std::abs (frame.outDb - before.outDb) < leap) { sung.lineTo (a); heard.lineTo (b); }
        else { sung.startNewSubPath (a); heard.startNewSubPath (b); }
        open = true;
        before = frame;
    }
    closeBar ((float) right);

    g.setColour (t.spectrum.withAlpha (0.24f));
    g.fillPath (bars);
    const juce::PathStrokeType stroke (1.9f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);
    g.setColour (style::liveColour());
    g.strokePath (sung, stroke);
    g.setColour (t.curve);
    g.strokePath (heard, stroke);
}

void StripView::paintPicture (juce::Graphics& g, juce::Rectangle<float> r, Mode mode)
{
    const auto& t = st::Theme::get();
    const int c = juce::roundToInt (cents);
    if (mode == Mode::small)
    {
        const bool tall = r.getHeight() > 80.0f;
        const float x = r.getCentreX(), y = r.getBottom() - (tall ? 20.0f : 8.0f), half = 0.5f * r.getWidth() - 12.0f;
        const auto word = note.isEmpty() ? juce::String ("Vox") : note;
        if (note.isNotEmpty() || tall)
            st::card::text (g, note.isEmpty() ? juce::String::charToString (0x2013) : word, x, tall ? r.getY() + r.getHeight() * 0.64f : r.getBottom() - 16.0f, tall ? 26.0f : 15.0f,
                            t.text.withAlpha (0.35f + 0.65f * presence), juce::Justification::horizontallyCentred);
        for (int i = 0; i <= 16; ++i)
        {
            const float at = x + half * (float) (i - 8) / 8.0f, length = i % 8 == 0 ? 8.0f : 4.0f;
            g.setColour (juce::Colours::white.withAlpha (0.35f));
            g.fillRect (juce::Rectangle<float> (at - 0.5f, y + 4.0f - length, 1.0f, length));
        }
        const float pull = juce::jlimit (-1.0f, 1.0f, cents / 50.0f) * half;
        if (std::abs (pull) > 1.0f)
        {
            g.setColour (style::liveColour().withMultipliedAlpha (0.25f + 0.6f * presence));
            g.fillRoundedRectangle (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (x, x + pull), y - 6.0f, juce::jmax (x, x + pull), y + 5.0f), 2.0f);
        }
        return;
    }
    paintNotes (g, r);
    // the name stands on its own ground
    g.setGradientFill (juce::ColourGradient (t.bg1.withAlpha (0.55f), 0.0f, r.getY(), t.bg1.withAlpha (0.0f), 0.0f, r.getY() + 30.0f, false));
    g.fillRect (r.withHeight (30.0f));
    if (note.isNotEmpty())
    {
        const float edge = r.getRight() - (mode == Mode::open ? 30.0f : 12.0f);
        g.setColour (t.bg1.withAlpha (0.78f));
        g.fillRoundedRectangle (juce::Rectangle<float> (edge - 66.0f, r.getBottom() - 23.0f, 72.0f, 19.0f), 7.0f);
        st::card::text (g, note + "  " + st::card::signedText ((float) c, 0) + " ct", edge, r.getBottom() - 9.0f, 12.0f,
                        t.text.withAlpha (0.4f + 0.6f * presence), juce::Justification::right);
    }
}

st::CardView::Heading StripView::getHeading() const
{
    return { keyText(), {}, style::controlColour(), [self = const_cast<StripView*> (this)] { self->showKeyMenu(); } };
}

std::vector<st::CardView::KnobSpec> StripView::getKnobs() const
{
    const int type = choice (proc, ids::compType);
    auto& comp = type == 1 ? ids::fetAmount : type == 2 ? ids::multiAmount : ids::optoAmount;
    return { { &proc.param (ids::tuneSpeed), "Tune" }, { &proc.param (ids::essAmount), "De-Ess" }, { &proc.param (comp), "Comp" }, { &proc.param (ids::reverbMain), "Reverb" },
             { &proc.param (ids::harmLevel), "Harmony" }, { &proc.param (ids::outputGain), "Output", {}, true, [] (float v) { return st::card::signedText (v); } } };
}

void StripView::showKeyMenu()
{
    juce::PopupMenu m;
    const auto roots = getRootNames(), scales = getScaleNames();
    auto item = [this] (const juce::String& text, const juce::String& id, int value)
    {
        return juce::PopupMenu::Item (text).setTicked (choice (proc, id) == value).setAction ([safe = juce::Component::SafePointer<StripView> (this), id, value]
        {
            if (safe == nullptr) return;
            setParams (safe->proc, "Key", { { id, (float) value } });
            safe->tick (0.0);
        });
    };
    juce::PopupMenu key;
    for (int i = 0; i < roots.size(); ++i) key.addItem (item (roots[i], ids::root, i));
    m.addSubMenu ("Key", key);
    m.addSeparator();
    for (int i = 0; i < scales.size(); ++i) m.addItem (item (scales[i], ids::scale, i));
    st::showMenu (m, this, {}, true);
}

} // namespace stvox
