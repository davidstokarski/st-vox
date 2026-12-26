#include "Effects.h"

namespace stvox
{

void paintDisplay (juce::Graphics& g, juce::Rectangle<float> r)
{
    const auto& t = st::Theme::get();
    juce::ColourGradient base (t.bg1.interpolatedWith (t.displayTop, 0.36f), 0.0f, r.getY(), t.silkWell, 0.0f, r.getBottom(), false);
    base.addColour (0.5, t.bg0.interpolatedWith (t.bg1, 0.2f));
    g.setGradientFill (base);
    g.fillRect (r);
}

//==============================================================================
TimeCell::SyncTag::SyncTag (StVoxProcessor& p, const juce::String& id) : ParameterControl (p.param (id), &p.undoManager)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Sync: note values that follow the song's tempo, or a free time");
}

void TimeCell::SyncTag::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    g.setFont (st::fonts::semibold (10.8f));
    g.setColour (on() ? t.text : isMouseOver() ? t.textDim : t.textFaint);
    g.drawText ("Sync", getLocalBounds(), juce::Justification::centredRight, false);
}

void TimeCell::SyncTag::mouseUp (const juce::MouseEvent& e)
{
    if (! getLocalBounds().contains (e.getPosition())) return;
    if (e.mods.isPopupMenu()) { showContextMenu ({}); return; }
    setNormalisedAsGesture (on() ? 0.0f : 1.0f);
}

TimeCell::TimeCell (StVoxProcessor& p, const juce::String& syncId, const juce::String& noteId, const juce::String& freeId, const juce::String& name, const juce::String& tooltip)
    : free (p, freeId, name, tooltip), note (p, noteId, name, tooltip), sync (p, syncId)
{
    addChildComponent (free);
    addChildComponent (note);
    addAndMakeVisible (sync);
    synced = ! sync.on();
    refresh();
}

void TimeCell::refresh()
{
    if (sync.on() == synced) return;
    synced = sync.on();
    note.setVisible (synced);
    free.setVisible (! synced);
}

void TimeCell::resized()
{
    free.setBounds (getLocalBounds());
    note.setBounds (getLocalBounds());
    sync.setBounds (getWidth() - 34, 0, 34, 12);
}

//==============================================================================
EffectPanel::EffectPanel (StVoxProcessor& p, const juce::String& name, const juce::String& switchId, juce::Colour c)
    : proc (p), colour (c), title (name), onId (switchId), power (p, switchId, {}, "Switches the " + name + " on or off")
{
    addAndMakeVisible (picture);
    addAndMakeVisible (power);
    picture.setAlpha (dimmed());
}

void EffectPanel::setTypes (const juce::String& id, juce::StringArray names, IconTabs::Painter painter, const juce::String& tooltip)
{
    type = std::make_unique<IconTabs> (proc, id, std::move (names), colour, std::move (painter), tooltip);
    addAndMakeVisible (*type);
}

juce::Component* EffectPanel::slider (const juce::String& id, const char* label, const char* tip)
{
    owned.push_back (std::make_unique<FillSlider> (proc, id, label, tip));
    addChildComponent (*owned.back());
    return owned.back().get();
}

juce::Component* EffectPanel::value (const juce::String& id, const char* label, const char* tip)
{
    owned.push_back (std::make_unique<InlineValue> (proc, id, label, tip));
    addChildComponent (*owned.back());
    return owned.back().get();
}

juce::Component* EffectPanel::toggle (const juce::String& id, const char* label, const char* tip)
{
    owned.push_back (std::make_unique<TogglePill> (proc, id, label, tip));
    addChildComponent (*owned.back());
    return owned.back().get();
}

TimeCell* EffectPanel::timeCell (const juce::String& s, const juce::String& n, const juce::String& f, const char* label, const char* tip)
{
    auto c = std::make_unique<TimeCell> (proc, s, n, f, label, tip);
    auto* cell = c.get();
    addChildComponent (*c);
    owned.push_back (std::move (c));
    timeCells.push_back (cell);
    return cell;
}

void EffectPanel::resized()
{
    auto r = getLocalBounds().reduced (pad).reduced (12, 10);
    power.setBounds (r.removeFromTop (22).removeFromRight (30));
    r.removeFromTop (8);

    for (auto& c : owned) c->setVisible (false);
    constexpr int between = 12;                       // the two places of a row
    auto lay = [&] (juce::Rectangle<int> area, const Rows& all, int height, int gap)
    {
        for (const auto& items : all)
        {
            auto row = area.removeFromTop (height);
            area.removeFromTop (gap);
            const int w = (row.getWidth() - between) / 2;
            for (auto* c : items)
            {
                const auto cell = row.removeFromLeft (w);
                row.removeFromLeft (between);
                if (c == nullptr) continue;
                c->setVisible (true);
                c->setBounds (dynamic_cast<TogglePill*> (c) != nullptr ? cell.withTrimmedTop (FillSlider::labelHeight) : cell);
            }
        }
    };
    constexpr int slide = FillSlider::height, quiet = InlineValue::height;
    mix = r.removeFromBottom (2 * slide + 10 + 14);
    lay (mix.withTrimmedTop (14), sends(), slide, 10);
    r.removeFromBottom (12);
    lay (r.removeFromBottom (2 * quiet + 4), values(), quiet, 4);
    r.removeFromBottom (12);
    lay (r.removeFromBottom (2 * slide + 10), rows(), slide, 10);
    r.removeFromBottom (12);
    if (type != nullptr) { type->setBounds (r.removeFromTop (28)); r.removeFromTop (9); }
    picture.setBounds (r);
}

void EffectPanel::changed (std::initializer_list<float> numbers)
{
    if (std::equal (numbers.begin(), numbers.end(), drawn.begin(), drawn.end(), [] (float a, float b) { return std::abs (a - b) < 1.0e-4f; })) return;
    drawn.assign (numbers);
    picture.repaint();
}

void EffectPanel::tick (double dt)
{
    const float want = isOn (proc, onId) && isOn (proc, ids::effectsOn) ? 1.0f : 0.0f;
    const bool easing = placed && ! juce::exactlyEqual (want, on), fresh = ! placed;
    if (fresh) { on = want; placed = true; }
    if (easing)
    {
        on += (want - on) * (1.0f - std::exp (-14.0f * (float) dt));
        if (std::abs (want - on) < 0.01f) on = want;
    }
    refresh (dt);
    for (auto* t : timeCells) t->refresh();
    if (const int s = signature(); s != lastSignature) { lastSignature = s; resized(); frameChanged(); picture.repaint(); }
    if (! easing && ! fresh) return;
    for (auto& c : owned) c->setAlpha (dimmed());
    if (type != nullptr) type->setAlpha (dimmed());
    picture.setAlpha (dimmed());
    frameChanged();
}

void EffectPanel::paintFrame (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto box = getLocalBounds().toFloat().reduced ((float) pad);
    style::paintCard (g, box, 13.75f, colour, 0.0f);
    // "Delay  Analog"
    const auto font = st::fonts::semibold (13.7f);
    const auto head = juce::Rectangle<float> (box.getX() + 12.5f, box.getY() + 9.7f, box.getWidth() - 60.0f, 22.0f);
    g.setFont (font);
    g.setColour (t.text.withAlpha (dimmed()));
    g.drawText (title, head, juce::Justification::centredLeft, false);
    if (const auto name = typeName(); name.isNotEmpty())
    {
        g.setFont (st::fonts::medium (13.7f));
        g.setColour (t.textDim.withAlpha (dimmed()));
        g.drawText (name, head.withTrimmedLeft (st::fonts::stringWidth (font, title) + 7.4f), juce::Justification::centredLeft, false);
    }
    const float y = (float) mix.getY() - 0.5f;
    st::paint::fadedLine (g, { box.getX() + 12.0f, y }, { box.getRight() - 12.0f, y }, juce::Colours::white.withAlpha (0.08f * dimmed()), 0.8f, 0.06f);
    const bool layer = dimmed() < 1.0f;
    if (layer) g.beginTransparencyLayer (dimmed());
    style::paintWell (g, picture.getBounds().toFloat(), 11.0f);
    if (layer) g.endTransparencyLayer();
}

void EffectPanel::Picture::paint (juce::Graphics& g) { panel.paintPicture (g, getLocalBounds().toFloat()); }

void EffectPanel::paintLength (juce::Graphics& g, juce::Rectangle<float> r, const juce::String& value, const juce::String& unit)
{
    const auto& t = st::Theme::get();
    const auto number = st::fonts::semibold (12.1f), small = st::fonts::medium (12.1f);
    auto line = r.withTrimmedRight (11.0f).withTrimmedTop (9.8f).withHeight (16.0f);
    g.setFont (small);
    g.setColour (t.textFaint);
    g.drawText (unit, line, juce::Justification::centredRight, false);
    g.setFont (number);
    g.setColour (t.text);
    g.drawText (value, line.withTrimmedRight (st::fonts::stringWidth (small, unit) + 2.8f), juce::Justification::centredRight, false);
}

void EffectPanel::refreshDuck (const juce::String& id, float gain, double dt)
{
    duckShown.setTarget (raw (proc, id) > 0.05f ? 1.0f : 0.0f);
    duckShown.tick (dt, 14.0f);
    ducked = juce::jlimit (0.0f, 1.0f, 1.0f - gain);
}

void EffectPanel::paintDuck (juce::Graphics& g, juce::Rectangle<float> r) const
{
    if (duckShown.current <= 0.004f) return;
    const auto slot = juce::Rectangle<float>::leftTopRightBottom (r.getRight() - 14.1f, r.getY() + 30.0f, r.getRight() - 10.7f, r.getBottom() - 10.7f);
    g.setColour (st::Theme::get().silkWell.withMultipliedBrightness (0.3f).withAlpha (0.7f * duckShown.current));
    g.fillRoundedRectangle (slot, 1.7f);
    const auto bar = slot.reduced (0.35f, 0.3f);
    if (ducked < 0.004f) return;
    g.setColour (style::controlColour().withAlpha (0.85f * duckShown.current));
    g.fillRoundedRectangle (bar.withTop (bar.getBottom() - juce::jmax (2.7f, bar.getHeight() * ducked)), 1.35f);
}

//==============================================================================
namespace
{
    /** The icons are drawn on a grid 1.4545 times as fine as the design size, around the middle of their cell. */
    struct Pen
    {
        Pen (juce::Graphics& gr, juce::Rectangle<float> cell, juce::Colour c)
            : g (gr), to (juce::AffineTransform::scale (unit).translated (cell.getCentre())) { g.setColour (c); }
        void line (const juce::Path& p, float width = 2.0f) { g.strokePath (p, juce::PathStrokeType (width * unit, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), to); }
        void line (float x0, float y0, float x1, float y1, float width) { juce::Path p; p.startNewSubPath (x0, y0); p.lineTo (x1, y1); line (p, width); }
        void box (float x, float y, float w, float h, float round) { juce::Path p; p.addRoundedRectangle (x, y, w, h, round); line (p); }
        void dot (float x, float y, float radius) { g.fillEllipse (juce::Rectangle<float> (2.0f * radius * unit, 2.0f * radius * unit).withCentre (juce::Point<float> (x, y).transformedBy (to))); }
        static constexpr float unit = 0.6875f;
        juce::Graphics& g;
        juce::AffineTransform to;
    };

    /** Analog: repeats that fade. Multitap: a pattern. Tape: a loop round two posts. Dual: two rows at their own pace. */
    void drawDelayType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        Pen pen (g, r, c);
        if (which == 0)
        {
            static constexpr float x[] = { -14.0f, -6.0f, 3.0f, 11.0f }, h[] = { 11.0f, 11.0f, 6.0f, 3.0f };
            for (int i = 0; i < 4; ++i) pen.line (x[i], -h[i], x[i], h[i], 3.0f);
        }
        else if (which == 1)
        {
            static constexpr float top[] = { -9.0f, 2.0f, -5.0f, 0.0f, -7.0f };
            for (int i = 0; i < 5; ++i) { const float x = -15.0f + 7.0f * (float) i; pen.line (x, 12.0f, x, top[i], 1.8f); pen.dot (x, top[i], 2.6f); }
        }
        else if (which == 2) { pen.box (-18.0f, -10.0f, 36.0f, 20.0f, 10.0f); pen.dot (-8.0f, 0.0f, 3.0f); pen.dot (8.0f, 0.0f, 3.0f); }
        else for (int i = 0; i < 4; ++i) { const float x = -14.0f + 9.0f * (float) i; pen.line (x, -11.0f, x, -6.0f, 3.0f); pen.line (x, 1.0f, x, (i & 1) != 0 ? 10.0f : 6.0f, 3.0f); }
    }

    /** Hall: arches behind each other. Plate: a sheet with a wave in it. Ambience: the corner of a room. */
    void drawReverbType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        Pen pen (g, r, c);
        juce::Path p;
        if (which == 0)
            for (float w : { 17.0f, 11.0f, 5.0f })
            {
                p.startNewSubPath (-w, 12.0f);
                p.lineTo (-w, 4.0f);
                p.addCentredArc (0.0f, 4.0f, w, w, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi);
                p.lineTo (w, 12.0f);
            }
        else if (which == 1)
        {
            pen.box (-17.0f, -12.0f, 34.0f, 24.0f, 6.0f);
            p.startNewSubPath (-10.0f, 2.0f);
            p.cubicTo (-7.0f, -9.0f, -4.0f, -9.0f, -1.0f, 2.0f);
            p.cubicTo (2.0f, 10.5f, 5.5f, 10.0f, 9.0f, -1.0f);
        }
        else
        {
            for (auto end : { juce::Point<float> (0.0f, -12.0f), { -14.0f, 10.0f }, { 14.0f, 10.0f } }) { p.startNewSubPath (0.0f, 0.0f); p.lineTo (end); }
            pen.dot (-9.0f, -5.0f, 2.0f);
            pen.dot (9.0f, -5.0f, 2.0f);
        }
        pen.line (p);
    }

    /** Chorus: two voices drifting. Flanger: a comb. Phaser: notches in a line. */
    void drawModType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        Pen pen (g, r, c);
        juce::Path p;
        if (which == 0)
        {
            p.startNewSubPath (-18.0f, 9.0f);
            p.cubicTo (-8.0f, 9.0f, -8.0f, -10.0f, 1.0f, -10.0f);
            p.cubicTo (10.0f, -10.0f, 9.0f, 9.0f, 18.0f, 9.0f);
            p.startNewSubPath (-18.0f, -2.0f);
            p.cubicTo (-12.0f, -12.0f, -6.0f, -10.0f, 0.0f, 0.0f);
            p.cubicTo (6.0f, 10.0f, 12.0f, 12.0f, 18.0f, 0.0f);
        }
        else if (which == 1)
        {
            p.startNewSubPath (-18.0f, -8.0f);
            for (int i = 0; i < 4; ++i) { const float x = -18.0f + 9.0f * (float) i; p.quadraticTo (x + 4.5f, 16.0f, x + 9.0f, -8.0f); }
        }
        else
        {
            p.startNewSubPath (-18.0f, 9.0f);
            p.quadraticTo (-16.0f, -9.0f, -8.0f, -9.0f);
            p.quadraticTo (-1.0f, -9.0f, 0.0f, 9.0f);
            p.quadraticTo (1.0f, -9.0f, 8.0f, -9.0f);
            p.quadraticTo (16.0f, -9.0f, 18.0f, 9.0f);
        }
        pen.line (p);
    }

    juce::Colour lit (juce::Colour c, float k) { return c.interpolatedWith (juce::Colours::white, k); }
    /** The dry voice in a picture. */
    juce::Colour voiceColour() { return st::Theme::get().text.interpolatedWith (st::Theme::get().textDim, 0.55f); }

    //==============================================================================
    struct DelayPanel : EffectPanel
    {
        explicit DelayPanel (StVoxProcessor& p) : EffectPanel (p, "Delay", ids::delayOn, style::delayColour())
        {
            setTypes (ids::delayType, names, drawDelayType, "Analog: dark, driven repeats. Multitap: a pattern around you. Tape: worn and wobbly. Dual: left and right on their own time.");
            time = timeCell (ids::delaySync, ids::delayNote, ids::delayTime, "Time", "Time between repeats (Multitap: of the whole pattern, Dual: the left side)");
            timeR = timeCell (ids::delaySyncR, ids::delayNoteR, ids::delayTimeR, "Right", "Time between repeats on the right side");
            feedback = slider (ids::delayFeedback, "Feedback", "Feedback: how many repeats follow");
            width = slider (ids::delayWidth, "Width", "Width of the repeats");
            taps = slider (ids::delayTaps, "Taps", "Taps: how many echoes one pass of the pattern has");
            diffusion = slider (ids::delayDiffusion, "Diffusion", "Diffusion: smears the echoes into a soft cloud");
            pingPong = toggle (ids::delayPingPong, "Ping-Pong", "Ping-Pong: the repeats bounce from side to side");
            mod = value (ids::delayMod, "Mod", "Mod: slow pitch movement in the repeats (Tape: wow and flutter)");
            drive = value (ids::delayDrive, "Drive", "Drive: warms the repeats up, more with every pass");
            low = value (ids::delayLowCut, "Low Cut", "Low Cut in the repeats");
            high = value (ids::delayHighCut, "High Cut", "High Cut in the repeats: darker echoes stay behind the voice");
            main = slider (ids::delayMain, "Lead", "How much of the lead goes into the delay");
            harm = slider (ids::delayHarm, "Harmonies", "How much of the harmonies goes into the delay");
            duck = slider (ids::delayDuck, "Duck", "Duck: how far the delay steps back while the lead sings. It comes up in the gaps.");
            room = slider (ids::delayToReverb, "To Reverb", "To Reverb: sends the echoes on into the reverb, so they sit in the same room (the reverb has to be on)");
        }
        juce::String typeName() const override { return names[choice (proc, ids::delayType)]; }
        int signature() const override { return choice (proc, ids::delayType); }
        Rows rows() override
        {
            switch ((DelayType) choice (proc, ids::delayType))
            {
                case DelayType::multitap: return { { time, feedback }, { taps, diffusion } };
                case DelayType::dual:     return { { time, timeR }, { feedback, diffusion } };
                case DelayType::analog:
                case DelayType::tape:
                default:                  return { { time, feedback }, { width, pingPong } };
            }
        }
        Rows values() override { return { { low, high }, { mod, drive } }; }
        Rows sends() override { return { { main, harm }, { room, duck } }; }
        void refresh (double dt) override
        {
            level.update (juce::Decibels::gainToDecibels (proc.getEngine().delayPeak.read(), -100.0f), dt);
            const auto d = proc.readSettings().delay;
            const float longest = d.type == DelayType::dual ? juce::jmax (d.secondsL, d.secondsR) : d.secondsL;
            const float want = juce::jlimit (0.8f, 9.0f, longest * (d.type == DelayType::multitap ? 2.6f : 5.6f));
            window = window <= 0.0f ? want : window + (want - window) * (1.0f - std::exp (-9.0f * (float) dt));
            if (std::abs (window - want) < 0.001f) window = want;
            refreshDuck (ids::delayDuck, proc.getEngine().delayDuck.meterGain.load(), dt);
            changed ({ (float) (int) d.type, d.secondsL, d.secondsR, d.feedback, d.width, d.pingPong ? 1.0f : 0.0f, (float) d.taps, window, glowing (-6.0f), duckShown.current, duckShown.current > 0.0f ? ducked : 0.0f });
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> well) override
        {
            const auto& t = st::Theme::get();
            const auto d = proc.readSettings().delay;
            const auto r = well.reduced (11.0f, 10.0f);
            const float mid = r.getCentreY(), half = well.getHeight() * 0.5f - 12.5f, live = glowing (-6.0f), perSecond = (r.getWidth() - 22.0f) / juce::jmax (0.1f, window);
            st::paint::fadedLine (g, { r.getX() + 5.0f, mid }, { r.getRight() - 16.0f, mid }, juce::Colours::white.withAlpha (0.08f), 0.8f, 0.06f);
            g.setFont (st::fonts::medium (11.2f));
            g.setColour (t.textFaint);
            g.drawText ("L", juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ well.getX() + 13.8f, well.getY() + 17.6f }), juce::Justification::centred, false);
            g.drawText ("R", juce::Rectangle<float> (14.0f, 14.0f).withCentre ({ well.getX() + 13.8f, well.getBottom() - 15.8f }), juce::Justification::centred, false);

            // an echo: a bar up for the left side and down for the right one, with two threads trailing off behind it
            const float apart = perSecond * (d.type == DelayType::multitap ? d.secondsL / (float) juce::jmax (1, d.taps) : d.type == DelayType::dual ? juce::jmin (d.secondsL, d.secondsR) : d.secondsL);
            const float wide = juce::jlimit (1.6f, 5.5f, apart * 0.5f);
            auto echo = [&] (float seconds, float left, float right, bool dry = false)
            {
                const float x = r.getX() + 18.0f + perSecond * seconds;
                const float fade = juce::jlimit (0.0f, 1.0f, (r.getRight() - 9.0f - x) / 30.0f);
                if (fade <= 0.0f) return;
                for (int side = 0; side < 2; ++side)
                {
                    const float v = juce::jlimit (0.0f, 1.0f, side == 0 ? left : right);
                    if (v < 0.012f) continue;
                    const float h = half * std::pow (v, 0.65f), up = side == 0 ? -1.0f : 1.0f;
                    auto bar = [&] (float dx, float w, float from, float to) { g.fillRoundedRectangle (juce::Rectangle<float> ({ x + dx - w * 0.5f, mid + up * from }, { x + dx + w * 0.5f, mid + up * to }), w * 0.5f); };
                    if (dry) { g.setColour (voiceColour().withAlpha (0.85f)); bar (0.0f, 5.5f, 1.4f, h + 2.75f); continue; }
                    // fainter with every repeat
                    g.setColour (lit (colour, 0.08f).withAlpha (juce::jlimit (0.28f, 0.83f, 0.83f + 0.119f * std::log (v / 0.9f)) * live * fade));
                    bar (0.0f, wide, 1.4f, h + 2.75f);
                    for (int i = 0; i < 2 && wide > 2.2f; ++i)
                    {
                        const float end = h * (0.9f - 0.2f * (float) i);
                        if (end < 5.5f) continue;
                        g.setColour (colour.withAlpha ((0.4f - 0.15f * (float) i) * live * fade));
                        bar ((4.8f + 2.8f * (float) i) * wide / 5.5f, 0.83f, 4.1f, end);
                    }
                }
            };
            echo (0.0f, 1.0f, 1.0f, true);                // the voice itself
            const float fb = juce::jlimit (0.0f, 1.0f, d.feedback);
            if (d.type == DelayType::multitap)
            {
                float pass = 1.0f;
                for (int k = 0; k < 8 && pass > 0.02f; ++k, pass *= fb)
                    for (int i = 1; i <= d.taps; ++i)
                    {
                        const float side = (i & 1 ? -1.0f : 1.0f) * (d.taps == 1 ? 0.0f : 0.35f + 0.6f * (float) (i - 1) / (float) (d.taps - 1));
                        const float v = pass * std::exp2 (-0.32f * (float) (i - 1)) * 0.9f, a = 0.25f * juce::MathConstants<float>::pi * (1.0f + side);
                        echo (d.secondsL * ((float) k + (float) i / (float) d.taps), v * std::cos (a), v * std::sin (a));
                    }
            }
            else
            {
                for (int side = 0; side < 2; ++side)
                {
                    const float seconds = d.type == DelayType::dual && side == 1 ? d.secondsR : d.secondsL;
                    if (d.type != DelayType::dual && side == 1) break;
                    float v = 0.9f;
                    for (int k = 1; k < 64 && v > 0.02f; ++k, v *= fb)
                    {
                        if (d.type == DelayType::dual) { echo (seconds * (float) k, side == 0 ? v : 0.0f, side == 1 ? v : 0.0f); continue; }
                        const float other = d.pingPong ? v * (1.0f - d.width) : v;
                        echo (seconds * (float) k, (k & 1) ? v : other, (k & 1) ? other : v);
                    }
                }
            }
            const auto text = juce::String (juce::roundToInt (d.secondsL * 1000.0f)) + (d.type == DelayType::dual ? " / " + juce::String (juce::roundToInt (d.secondsR * 1000.0f)) : juce::String());
            paintLength (g, well, text, "ms");
            paintDuck (g, well);
        }
        const juce::StringArray names { "Analog", "Multitap", "Tape", "Dual" };
        TimeCell *time, *timeR;
        juce::Component *feedback, *mod, *drive, *width, *taps, *diffusion, *low, *high, *main, *harm, *duck, *room, *pingPong;
        float window = 0.0f;
    };

    //==============================================================================
    struct ReverbPanel : EffectPanel
    {
        explicit ReverbPanel (StVoxProcessor& p) : EffectPanel (p, "Reverb", ids::reverbOn, style::reverbColour())
        {
            setTypes (ids::reverbType, names, drawReverbType, "Hall: wide and slow. Plate: bright and dense, the classic for voices. Ambience: a small room around the singer.");
            decay = slider (ids::reverbDecay, "Decay", "Decay: how long the room rings");
            pre = slider (ids::reverbPreDelay, "Pre-Delay", "Pre-Delay: a gap before the reverb, so the words stay clear");
            size = slider (ids::reverbSize, "Size", "Size of the room");
            width = slider (ids::reverbWidth, "Width", "Width of the reverb, down to mono");
            low = value (ids::reverbLowCut, "Low Cut", "Low Cut: keeps the reverb out of the low end");
            high = value (ids::reverbHighCut, "High Cut", "High Cut: softens the reverb's treble");
            main = slider (ids::reverbMain, "Lead", "How much of the lead goes into the reverb");
            harm = slider (ids::reverbHarm, "Harmonies", "How much of the harmonies goes into the reverb");
            duck = slider (ids::reverbDuck, "Duck", "Duck: how far the reverb steps back while the lead sings. It blooms in the gaps.");
            juce::Random rng (11);
            for (auto& n : grain) n = rng.nextFloat();
        }
        juce::String typeName() const override { return names[choice (proc, ids::reverbType)]; }
        int signature() const override { return choice (proc, ids::reverbType); }
        Rows rows() override { return { { decay, pre }, { size, width } }; }
        Rows values() override { return { { low, high } }; }
        Rows sends() override { return { { main, harm }, { duck } }; }
        void refresh (double dt) override
        {
            level.update (juce::Decibels::gainToDecibels (proc.getEngine().reverbPeak.read(), -100.0f), dt);
            clock += (float) dt;
            const auto r = proc.readSettings().reverb;
            const float want = juce::jlimit (0.6f, 12.0f, r.preDelayMs * 0.001f + 0.75f * r.decay);
            window = window <= 0.0f ? want : window + (want - window) * (1.0f - std::exp (-9.0f * (float) dt));
            if (std::abs (window - want) < 0.001f) window = want;
            refreshDuck (ids::reverbDuck, proc.getEngine().reverbDuck.meterGain.load(), dt);
            glow = level.norm (-50.0f, -8.0f) * on;
            changed ({ (float) (int) r.type, r.preDelayMs, r.decay, window, glowing (-8.0f), duckShown.current, duckShown.current > 0.0f ? ducked : 0.0f, glow > 0.0f ? clock : 0.0f });
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const auto d = proc.readSettings().reverb;
            const float mid = r.getCentreY(), live = glowing (-8.0f);
            g.setColour (voiceColour().withAlpha (0.8f));
            g.fillRoundedRectangle (juce::Rectangle<float> (4.12f, r.getHeight() * 0.76f + 4.12f).withCentre ({ r.getX() + 14.4f, mid }), 2.06f);
            constexpr int bars = 48;
            const float start = d.preDelayMs * 0.001f, pitch = (r.getWidth() - 45.0f) / (float) (bars - 1), tall = r.getHeight() * 0.25f;
            for (int i = 0; i < bars; ++i)
            {
                const float x = r.getX() + 27.5f + pitch * (float) i, f = ((float) i + 1.0f) / (float) bars, s = f * window - start;
                if (s < 0.0f) continue;
                const float build = d.type == ReverbType::plate ? 1.0f + 0.3f * std::exp (-s / 0.02f) : juce::jmin (1.0f, 0.35f + s / (d.type == ReverbType::hall ? 0.16f : 0.01f));
                const float n = grain[(size_t) i % grain.size()];
                const float shimmer = 1.0f + 0.22f * glow * std::sin (clock * (5.0f + 9.0f * n) + 6.3f * n);
                const float h = tall * build * std::exp (-3.4f * s / juce::jmax (0.05f, d.decay)) * (0.75f + 0.5f * n) * shimmer;
                const float seen = juce::jmin (1.0f, h / 0.8f);
                if (seen < 0.05f) continue;
                g.setColour (lit (colour, 0.1f).withAlpha ((1.0f - 0.77f * f) * juce::jmin (1.0f, 1.06f * live) * seen));
                g.fillRoundedRectangle (juce::Rectangle<float> (2.06f, 2.0f * h + 2.06f).withCentre ({ x, mid }), 1.03f);
            }
            paintLength (g, r, juce::String (d.decay, d.decay < 10.0f ? 2 : 1), "s");
            paintDuck (g, r);
        }
        const juce::StringArray names { "Hall", "Plate", "Ambience" };
        juce::Component *pre, *decay, *size, *width, *low, *high, *main, *harm, *duck;
        std::array<float, 97> grain {};
        float window = 0.0f, clock = 0.0f, glow = 0.0f;
    };

    //==============================================================================
    struct ModPanel : EffectPanel
    {
        explicit ModPanel (StVoxProcessor& p) : EffectPanel (p, "Modulation", ids::modOn, style::modColour())
        {
            setTypes (ids::modType, names, drawModType, "Chorus: soft and wide. Flanger: a moving comb. Phaser: a slow sweep.");
            rate = timeCell (ids::modSync, ids::modNote, ids::modRate, "Rate", "Rate: how fast it moves");
            depth = slider (ids::modDepth, "Depth", "Depth of the movement");
            width = slider (ids::modWidth, "Width", "Width: how differently the two sides move");
            manual = slider (ids::modManual, "Center", "Center: where the sweep sits (Chorus: from tight to loose)");
            main = slider (ids::modMain, "Lead", "How much of the lead goes into the modulation");
            harm = slider (ids::modHarm, "Harmonies", "How much of the harmonies goes into the modulation");
            low = value (ids::modLowCut, "Low Cut", "Low Cut: keeps the body of the voice out of the movement");
            high = value (ids::modHighCut, "High Cut", "High Cut: softens the modulated voice");
            room = slider (ids::modToReverb, "To Reverb", "To Reverb: sends the modulated voice on into the reverb (the reverb has to be on)");
        }
        juce::String typeName() const override { return names[choice (proc, ids::modType)]; }
        int signature() const override { return choice (proc, ids::modType); }
        Rows rows() override { return { { rate, depth }, { width, manual } }; }
        Rows values() override { return { { low, high } }; }
        Rows sends() override { return { { main, harm }, { room } }; }
        void refresh (double dt) override
        {
            level.update (juce::Decibels::gainToDecibels (proc.getEngine().modPeak.read(), -100.0f), dt);
            const auto d = proc.readSettings().mod;
            // the movement rests with the sound; when it comes back the picture catches up with the effect
            auto shortest = [] (float turn) { return turn - std::round (turn); };
            const float now = proc.getEngine().modulation.meterPhase.load();
            if (! sounds (dt)) behind = shortest (phase - now);
            else
            {
                behind *= std::exp (-6.0f * (float) dt);
                if (std::abs (behind) < 0.001f) behind = 0.0f;
                phase = now + behind;
            }
            changed ({ (float) (int) d.type, d.depth, d.width, d.manual, phase, glowing (-8.0f) });
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const auto d = proc.readSettings().mod;
            const float live = glowing (-8.0f), two = juce::MathConstants<float>::twoPi;
            const float left = r.getX() + 13.8f, span = r.getWidth() - 27.5f, tall = (r.getHeight() - 20.0f) * 0.42f;
            constexpr int points = 100;
            std::array<float, points + 1> y {};
            // the two sides: each a line with two threads nested inside it
            for (int side = 1; side >= 0; --side)
            {
                const float offset = (float) side * 0.25f * d.width, lfo = 0.5f + 0.5f * std::sin (two * (phase + offset));
                for (int i = 0; i <= points; ++i)
                {
                    const float f = (float) i / (float) points;
                    if (d.type == ModType::chorus) { y[(size_t) i] = 0.85f * d.depth * std::sin (two * (f * 1.5f + phase + offset)); continue; }
                    // the comb (flanger) or the notches (phaser) as they move
                    const float where = juce::jlimit (0.05f, 1.0f, d.manual + 0.45f * d.depth * (lfo - 0.5f) * 2.0f);
                    const float teeth = d.type == ModType::flanger ? 3.0f + 7.0f * (1.0f - where) : 3.0f;
                    const float shift = d.type == ModType::flanger ? 0.0f : where * 0.9f;
                    y[(size_t) i] = 2.0f * std::pow (std::abs (std::cos (juce::MathConstants<float>::pi * teeth * (f - shift))), 0.55f) - 1.0f;
                }
                const auto c = side == 0 ? colour : style::controlColour();
                for (int k = 2; k >= 0; --k)
                {
                    juce::Path p;
                    for (int i = 0; i <= points; ++i)
                    {
                        const juce::Point<float> at (left + span * (float) i / (float) points, r.getCentreY() - y[(size_t) i] * tall * (1.0f - 0.137f * (float) k));
                        if (i == 0) p.startNewSubPath (at); else p.lineTo (at);
                    }
                    const float alpha = (k == 0 ? 0.9f : 0.3f / (float) k) * live;
                    juce::ColourGradient fade (c.withAlpha (0.0f), left, 0.0f, c.withAlpha (0.0f), left + span, 0.0f, false);
                    fade.addColour (0.05, c.withAlpha (alpha));
                    fade.addColour (0.95, c.withAlpha (alpha));
                    g.setGradientFill (fade);
                    g.strokePath (p, juce::PathStrokeType (k == 0 ? 1.4f : 0.7f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
                }
            }
        }
        const juce::StringArray names { "Chorus", "Flanger", "Phaser" };
        TimeCell* rate;
        juce::Component *depth, *width, *manual, *low, *high, *main, *harm, *room;
        float phase = 0.0f, behind = 0.0f;                         // as shown, and how far that is from the effect's own
    };

    //==============================================================================
    struct DoublerPanel : EffectPanel
    {
        explicit DoublerPanel (StVoxProcessor& p) : EffectPanel (p, "Doubler", ids::doublerOn, style::doublerColour())
        {
            spread = slider (ids::doublerSpread, "Spread", "Spread: how far apart the two extra takes stand");
            detune = slider (ids::doublerDetune, "Detune", "Detune: how far the takes wander from the pitch of the lead");
            timing = slider (ids::doublerTiming, "Timing", "Timing: how late the takes come in. Each wanders around it on its own.");
            timbre = slider (ids::doublerTimbre, "Timbre", "Timbre: one take sounds a little smaller, the other a little bigger than the lead");
            low = value (ids::doublerLowCut, "Low Cut", "Low Cut: leaves the body to the lead");
            high = value (ids::doublerHighCut, "High Cut", "High Cut: darker takes stay behind the lead");
            amount = slider (ids::doublerLevel, "Level", "Level of the two takes. They follow the lead's level in the harmonies section.");
            room = slider (ids::doublerToReverb, "To Reverb", "To Reverb: sends the takes into the reverb (it has to be on)");
        }
        Rows rows() override { return { { spread, timbre }, { detune, timing } }; }
        Rows values() override { return { { low, high } }; }
        Rows sends() override { return { { amount }, { room } }; }
        void refresh (double dt) override
        {
            level.update (juce::Decibels::gainToDecibels (proc.getEngine().doublerPeak.read(), -100.0f), dt);
            if (sounds (dt)) clock += (float) dt;                  // the takes rest with the voice
            const float wander = raw (proc, ids::doublerDetune);
            changed ({ raw (proc, ids::doublerSpread), proc.param (ids::doublerLevel).getValue(), wander, proc.param (ids::doublerTiming).getValue(), on, glowing (-8.0f), on > 0.0f && wander > 0.0f ? clock : 0.0f });
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            // the lead in the middle, the takes beside it: as far apart, as late and as restless as they are
            const float wide = raw (proc, ids::doublerSpread) * 0.01f, gain = proc.param (ids::doublerLevel).getValue(), live = glowing (-8.0f);
            const float wander = raw (proc, ids::doublerDetune) / 50.0f, late = proc.param (ids::doublerTiming).getValue();
            const auto wave = [&] (juce::Point<float> c, float height, juce::Colour col, float phase, float thick)
            {
                juce::Path p;
                constexpr float half = 41.0f;
                constexpr int points = 60;
                for (int i = 0; i <= points; ++i)
                {
                    const float u = (float) i / (float) points - 0.5f, bell = u / 0.26f;
                    const juce::Point<float> at (c.x + 2.0f * half * u, c.y - height * std::cos (18.0f * u + phase) * std::exp (-bell * bell));
                    if (i == 0) p.startNewSubPath (at); else p.lineTo (at);
                }
                juce::ColourGradient fade (col.withAlpha (0.0f), c.x - half, 0.0f, col.withAlpha (0.0f), c.x + half, 0.0f, false);
                fade.addColour (0.1, col);
                fade.addColour (0.9, col);
                g.setGradientFill (fade);
                g.strokePath (p, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
            };
            const auto middle = r.getCentre();
            const float tall = r.getHeight() * 0.3f;
            st::paint::fadedLine (g, { r.getX() + 27.5f, middle.y }, { r.getRight() - 27.5f, middle.y }, juce::Colours::white.withAlpha (0.1f), 0.8f, 0.12f);
            for (float s : { -1.0f, 1.0f })
            {
                const juce::Point<float> c (middle.x + s * wide * (r.getWidth() * 0.5f - 39.0f), middle.y + wander * 15.0f * std::sin (clock * 0.9f + 2.0f * s) * on + s * wander * 5.0f * on);
                const float height = tall * (0.35f + 0.65f * gain) * (0.4f + 0.4f * live), phase = -1.8f * late * (s < 0.0f ? 0.82f : 1.18f) * on;
                wave (c, height * 0.65f, colour.withAlpha (0.4f * live), phase, 0.7f);
                wave (c, height, colour.withAlpha (0.9f * live), phase, 1.35f);
            }
            wave (middle, tall, lit (style::controlColour(), 0.2f), 0.0f, 1.5f);
        }
        juce::Component *spread, *detune, *timing, *timbre, *low, *high, *amount, *room;
        float clock = 0.0f;
    };
}

//==============================================================================
EffectsView::EffectsView (StVoxProcessor& p)
{
    addAndMakeVisible (ground);
    panels.push_back (std::make_unique<DelayPanel> (p));
    panels.push_back (std::make_unique<ReverbPanel> (p));
    panels.push_back (std::make_unique<ModPanel> (p));
    panels.push_back (std::make_unique<DoublerPanel> (p));
    for (auto& panel : panels)
    {
        addAndMakeVisible (*panel);
        panel->onFrameChange = [this, e = panel.get()] { ground.repaint (e->getBounds()); };
    }
}

void EffectsView::paintGround (juce::Graphics& g, juce::Rectangle<float> r) const
{
    paintDisplay (g, r);
    for (const auto& panel : panels)
    {
        juce::Graphics::ScopedSaveState state (g);
        g.setOrigin (panel->getPosition());
        panel->paintFrame (g);
    }
}

void EffectsView::tick (double dt) { for (auto& p : panels) p->tick (dt); }

void EffectsView::resized()
{
    ground.setBounds (getLocalBounds());
    const auto r = getLocalBounds().reduced (14, 8);
    constexpr int gap = 10;
    const int n = (int) panels.size(), w = (r.getWidth() - gap * (n - 1)) / n;
    for (int i = 0; i < n; ++i) panels[(size_t) i]->setBounds (juce::Rectangle<int> (r.getX() + i * (w + gap), r.getY(), w, r.getHeight()).expanded (EffectPanel::pad));
}

} // namespace stvox
