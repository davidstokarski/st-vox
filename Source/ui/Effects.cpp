#include "Effects.h"

namespace stvox
{

//==============================================================================
TimeCell::SyncTag::SyncTag (StVoxProcessor& p, const juce::String& id) : ParameterControl (p.param (id), &p.undoManager)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    setTooltip ("Sync: note values that follow the song's tempo, or a free time");
}

void TimeCell::SyncTag::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    g.setFont (st::fonts::make (8.6f, st::fonts::Weight::bold, 0.07f));
    g.setColour (on() ? t.text : isMouseOver() ? t.textDim : t.textFaint.withAlpha (0.7f));
    g.drawText ("SYNC", getLocalBounds(), juce::Justification::centredRight, false);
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
    addAndMakeVisible (power);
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
    picture = r.toFloat();
}

void EffectPanel::tick (double dt)
{
    refresh (dt);
    for (auto* t : timeCells) t->refresh();
    if (const int s = signature(); s != lastSignature) { lastSignature = s; resized(); repaint(); }
    const float want = isOn (proc, onId) && isOn (proc, ids::effectsOn) ? 1.0f : 0.0f;
    if (std::abs (want - on) > 0.001f)
    {
        on += (want - on) * (1.0f - std::exp (-14.0f * (float) dt));
        if (std::abs (want - on) < 0.01f) on = want;
        for (auto& c : owned) c->setAlpha (0.45f + 0.55f * on);
        if (type != nullptr) type->setAlpha (0.5f + 0.5f * on);
        repaint();
    }
    repaint (picture.expanded (2.0f).toNearestInt());
}

void EffectPanel::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto box = getLocalBounds().toFloat().reduced ((float) pad);
    style::paintCard (g, box, 10.0f, colour, 0.0f);
    // "Delay · Analog"
    const auto font = st::fonts::semibold (13.0f);
    auto head = juce::Rectangle<float> (box.getX() + 13.0f, box.getY() + 10.0f, box.getWidth() - 60.0f, 22.0f);
    g.setFont (font);
    g.setColour (t.textFaint.interpolatedWith (t.text, on));
    g.drawText (title, head, juce::Justification::centredLeft, false);
    if (const auto name = typeName(); name.isNotEmpty())
    {
        g.setFont (st::fonts::medium (12.5f));
        g.setColour (t.textFaint.interpolatedWith (t.textDim, 0.75f * on));
        g.drawText (name, head.withTrimmedLeft (st::fonts::stringWidth (font, title) + 8.0f), juce::Justification::centredLeft, false);
    }

    style::paintWell (g, picture, 6.0f);
    g.saveState();
    juce::Path clip;
    clip.addRoundedRectangle (picture, 6.0f);
    g.reduceClipRegion (clip);
    paintPicture (g, picture.reduced (11.0f, 10.0f));
    g.restoreState();

    const auto send = mix.toFloat();
    st::paint::fadedLine (g, { box.getX() + 8.0f, send.getY() - 0.5f }, { box.getRight() - 8.0f, send.getY() - 0.5f }, juce::Colours::white.withAlpha (0.10f), 1.0f, 0.2f);
}

void EffectPanel::paintDuck (juce::Graphics& g, juce::Rectangle<float> r, float gain) const
{
    const auto bar = juce::Rectangle<float> (3.0f, r.getHeight() - 22.0f).withPosition (r.getRight() - 3.0f, r.getY() + 20.0f);
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillRoundedRectangle (bar, 1.5f);
    g.setColour (style::reductionColour().withAlpha (0.9f * on));
    g.fillRoundedRectangle (bar.withHeight (bar.getHeight() * juce::jlimit (0.0f, 1.0f, 1.0f - gain)), 1.5f);
}

//==============================================================================
namespace
{
    const juce::PathStrokeType kLine (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

    /** Analog: repeats that fade. Multitap: a pattern. Tape: a loop round two posts. Dual: two rows at their own pace. */
    void drawDelayType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        g.setColour (c);
        auto bar = [&] (float x, float y0, float y1, float alpha) { g.setColour (c.withMultipliedAlpha (alpha)); g.drawLine ({ r.getX() + x, r.getY() + y0, r.getX() + x, r.getY() + y1 }, 2.4f); };
        if (which == 0) for (int i = 0; i < 4; ++i) bar (3.0f + 6.5f * (float) i, 2.0f + 2.6f * (float) i, 18.0f - 2.6f * (float) i, 1.0f - 0.2f * (float) i);
        else if (which == 1)
        {
            static constexpr float h[] = { 15.0f, 7.0f, 11.0f, 5.0f, 9.0f };
            for (int i = 0; i < 5; ++i) { bar (2.5f + 5.2f * (float) i, 18.0f - h[i], 18.0f, 0.55f + 0.09f * (float) (4 - i)); g.fillEllipse (juce::Rectangle<float> (4.6f, 4.6f).withCentre ({ r.getX() + 2.5f + 5.2f * (float) i, r.getY() + 17.0f - h[i] })); }
        }
        else if (which == 2)
        {
            juce::Path loop;
            loop.addRoundedRectangle (r.reduced (0.5f, 4.0f), 6.0f);
            g.strokePath (loop, kLine);
            for (float x : { 7.0f, 19.0f }) g.fillEllipse (juce::Rectangle<float> (4.6f, 4.6f).withCentre ({ r.getX() + x, r.getCentreY() }));
        }
        else
        {
            for (int i = 0; i < 4; ++i) bar (3.0f + 6.6f * (float) i, 1.5f, 8.0f, 1.0f - 0.2f * (float) i);
            for (int i = 0; i < 3; ++i) bar (3.0f + 9.4f * (float) i, 12.0f, 18.5f, 1.0f - 0.26f * (float) i);
        }
    }

    /** Hall: arches behind each other. Plate: a sheet with a wave in it. Ambience: the corner of a room. */
    void drawReverbType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        if (which == 0)
        {
            for (int i = 0; i < 3; ++i)
            {
                const float w = 24.0f - 7.5f * (float) i, h = 17.0f - 4.0f * (float) i;
                juce::Path arch;
                arch.startNewSubPath (r.getCentreX() - w * 0.5f, r.getBottom() - 1.5f);
                arch.lineTo (r.getCentreX() - w * 0.5f, r.getBottom() - 1.5f - h * 0.45f);
                arch.quadraticTo (r.getCentreX() - w * 0.5f, r.getBottom() - 1.5f - h, r.getCentreX(), r.getBottom() - 1.5f - h);
                arch.quadraticTo (r.getCentreX() + w * 0.5f, r.getBottom() - 1.5f - h, r.getCentreX() + w * 0.5f, r.getBottom() - 1.5f - h * 0.45f);
                arch.lineTo (r.getCentreX() + w * 0.5f, r.getBottom() - 1.5f);
                g.setColour (c.withMultipliedAlpha (1.0f - 0.25f * (float) i));
                g.strokePath (arch, kLine);
            }
            return;
        }
        juce::Path p;
        if (which == 1)
        {
            g.setColour (c);
            g.drawRoundedRectangle (r.reduced (1.5f, 2.0f), 2.5f, 1.6f);
            p.startNewSubPath (r.getX() + 5.0f, r.getCentreY());
            for (int i = 1; i <= 16; ++i) p.lineTo (r.getX() + 5.0f + (float) i, r.getCentreY() - 3.6f * std::sin ((float) i * 0.785f));
            g.setColour (c.withMultipliedAlpha (0.7f));
            g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
            return;
        }
        const juce::Point<float> corner (r.getCentreX(), r.getCentreY() + 1.5f);
        p.startNewSubPath (corner); p.lineTo (corner.x, r.getY() + 1.0f);
        p.startNewSubPath (corner); p.lineTo (r.getX() + 2.0f, r.getBottom() - 2.0f);
        p.startNewSubPath (corner); p.lineTo (r.getRight() - 2.0f, r.getBottom() - 2.0f);
        g.setColour (c);
        g.strokePath (p, kLine);
        for (float s : { -1.0f, 1.0f }) g.fillEllipse (juce::Rectangle<float> (3.4f, 3.4f).withCentre ({ corner.x + s * 7.0f, corner.y - 4.0f }));
    }

    /** Chorus: two voices drifting. Flanger: a comb. Phaser: notches in a line. */
    void drawModType (juce::Graphics& g, int which, juce::Rectangle<float> r, juce::Colour c)
    {
        for (int k = which == 0 ? 0 : 1; k < 2; ++k)
        {
            juce::Path p;
            for (int i = 0; i <= 26; ++i)
            {
                const float f = (float) i / 26.0f;
                float y = 0.0f;
                if (which == 0) y = 6.0f * std::sin (f * 9.4f + 1.5f * (float) k);
                else if (which == 1) y = 7.0f - 15.0f * std::pow (std::abs (std::cos (f * 12.6f)), 0.5f);
                else { const float d = std::abs (std::cos (f * 6.3f + 0.6f)); y = 7.0f - 13.0f * std::pow (d, 0.28f); }
                const juce::Point<float> at (r.getX() + r.getWidth() * f, r.getCentreY() + y);
                if (i == 0) p.startNewSubPath (at); else p.lineTo (at);
            }
            g.setColour (c.withMultipliedAlpha (which == 0 && k == 1 ? 0.5f : 1.0f));
            g.strokePath (p, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved));
        }
    }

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
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const auto& t = st::Theme::get();
            const auto d = proc.readSettings().delay;
            const float mid = r.getCentreY(), half = r.getHeight() * 0.5f - 4.0f, life = 0.35f + 0.65f * on, glow = level.norm (-50.0f, -6.0f) * on;
            auto xOf = [&] (float seconds) { return r.getX() + 18.0f + (r.getWidth() - 22.0f) * seconds / juce::jmax (0.1f, window); };
            st::paint::fadedLine (g, { r.getX(), mid }, { r.getRight(), mid }, juce::Colours::white.withAlpha (0.14f), 1.0f, 0.15f);
            g.setFont (st::fonts::semibold (10.0f));
            g.setColour (t.textFaint);
            g.drawText ("L", r.withWidth (10.0f).withHeight (12.0f), juce::Justification::centredLeft, false);
            g.drawText ("R", r.withWidth (10.0f).withTop (r.getBottom() - 12.0f), juce::Justification::centredLeft, false);

            auto echo = [&] (float seconds, float left, float right, juce::Colour c)
            {
                const float x = xOf (seconds);
                if (x > r.getRight() - 2.0f) return;
                const float fade = juce::jlimit (0.0f, 1.0f, (r.getRight() - x) / 40.0f);
                for (int side = 0; side < 2; ++side)
                {
                    const float v = side == 0 ? left : right;
                    const float h = half * std::pow (juce::jlimit (0.0f, 1.0f, v), 0.65f);
                    if (h < 1.5f) continue;
                    const auto bar = juce::Rectangle<float> (6.0f, h).withPosition (x - 3.0f, side == 0 ? mid - h - 1.0f : mid + 1.0f);
                    g.setGradientFill (juce::ColourGradient (c.withAlpha ((0.75f + 0.25f * glow) * life * fade), 0.0f, side == 0 ? bar.getY() : bar.getBottom(),
                                                             c.withAlpha (0.16f * life * fade), 0.0f, mid, false));
                    g.fillRoundedRectangle (bar, 3.0f);
                }
            };
            echo (0.0f, 1.0f, 1.0f, t.text.withMultipliedAlpha (0.5f));                // the voice itself
            const float fb = juce::jlimit (0.0f, 1.0f, d.feedback);
            if (d.type == DelayType::multitap)
            {
                float pass = 1.0f;
                for (int k = 0; k < 8 && pass > 0.02f; ++k, pass *= fb)
                    for (int i = 1; i <= d.taps; ++i)
                    {
                        const float side = (i & 1 ? -1.0f : 1.0f) * (d.taps == 1 ? 0.0f : 0.35f + 0.6f * (float) (i - 1) / (float) (d.taps - 1));
                        const float v = pass * std::exp2 (-0.32f * (float) (i - 1)) * 0.9f, a = 0.25f * juce::MathConstants<float>::pi * (1.0f + side);
                        echo (d.secondsL * ((float) k + (float) i / (float) d.taps), v * std::cos (a), v * std::sin (a), colour);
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
                        if (d.type == DelayType::dual) { echo (seconds * (float) k, side == 0 ? v : 0.0f, side == 1 ? v : 0.0f, colour); continue; }
                        const float other = d.pingPong ? v * (1.0f - d.width) : v;
                        echo (seconds * (float) k, (k & 1) ? v : other, (k & 1) ? other : v, colour);
                    }
                }
            }
            const auto text = juce::String (juce::roundToInt (d.secondsL * 1000.0f)) + (d.type == DelayType::dual ? " / " + juce::String (juce::roundToInt (d.secondsR * 1000.0f)) : juce::String());
            drawValue (g, text, "ms", r.withHeight (14.0f), 11.5f, juce::Justification::right, t.textDim);
            if (raw (proc, ids::delayDuck) > 0.05f) paintDuck (g, r, proc.getEngine().delayDuck.meterGain.load());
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
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const auto& t = st::Theme::get();
            const auto d = proc.readSettings().reverb;
            const float mid = r.getCentreY(), half = r.getHeight() * 0.5f - 2.0f, life = 0.35f + 0.65f * on, glow = level.norm (-50.0f, -8.0f) * on;
            st::paint::fadedLine (g, { r.getX(), mid }, { r.getRight(), mid }, juce::Colours::white.withAlpha (0.10f), 1.0f, 0.2f);
            g.setColour (t.text.withAlpha (0.45f));
            g.fillRoundedRectangle (juce::Rectangle<float> (4.0f, half * 1.8f).withCentre ({ r.getX() + 4.0f, mid }), 2.0f);
            const float start = d.preDelayMs * 0.001f;
            int i = 0;
            for (float x = r.getX() + 12.0f; x < r.getRight() - 1.0f; x += 4.0f, ++i)
            {
                const float s = (x - r.getX() - 8.0f) / (r.getWidth() - 10.0f) * window - start;
                if (s < 0.0f) continue;
                const float build = juce::jmin (1.0f, 0.35f + s / (d.type == ReverbType::plate ? 0.03f : d.type == ReverbType::hall ? 0.16f : 0.01f));
                const float n = grain[(size_t) (i % (int) grain.size())];
                const float shimmer = 1.0f + 0.22f * glow * std::sin (clock * (5.0f + 9.0f * n) + 6.3f * n);
                const float h = half * build * std::exp (-3.4f * s / juce::jmax (0.05f, d.decay)) * (0.45f + 0.55f * n) * shimmer;
                if (h < 0.8f) continue;
                const float fade = juce::jlimit (0.0f, 1.0f, (r.getRight() - x) / 36.0f);
                const auto bar = juce::Rectangle<float> (2.4f, 2.0f * h).withCentre ({ x, mid });
                juce::ColourGradient body (colour.withAlpha (0.10f * life * fade), 0.0f, bar.getY(), colour.withAlpha (0.10f * life * fade), 0.0f, bar.getBottom(), false);
                body.addColour (0.5, colour.brighter (0.25f * glow).withAlpha ((0.62f + 0.38f * glow) * life * fade));
                g.setGradientFill (body);
                g.fillRoundedRectangle (bar, 1.2f);
            }
            drawValue (g, juce::String (d.decay, d.decay < 10.0f ? 2 : 1), "s", r.withHeight (14.0f), 11.5f, juce::Justification::right, t.textDim);
            if (raw (proc, ids::reverbDuck) > 0.05f) paintDuck (g, r, proc.getEngine().reverbDuck.meterGain.load());
        }
        const juce::StringArray names { "Hall", "Plate", "Ambience" };
        juce::Component *pre, *decay, *size, *width, *low, *high, *main, *harm, *duck;
        std::array<float, 97> grain {};
        float window = 0.0f, clock = 0.0f;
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
        void refresh (double dt) override { level.update (juce::Decibels::gainToDecibels (proc.getEngine().modPeak.read(), -100.0f), dt); }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            const auto d = proc.readSettings().mod;
            const float phase = proc.getEngine().modulation.meterPhase.load(), life = 0.35f + 0.65f * on, glow = level.norm (-50.0f, -8.0f) * on;
            const float two = juce::MathConstants<float>::twoPi;
            for (int side = 1; side >= 0; --side)
            {
                juce::Path p;
                bool first = true;
                const float offset = (float) side * 0.25f * d.width;
                const float lfo = 0.5f + 0.5f * std::sin (two * (phase + offset));
                for (float x = r.getX(); x <= r.getRight() + 0.5f; x += 2.0f)
                {
                    const float f = (x - r.getX()) / r.getWidth();
                    float y = 0.0f;
                    if (d.type == ModType::chorus) y = 0.85f * d.depth * std::sin (two * (f * 1.5f + phase + offset));
                    else
                    {
                        // the comb (flanger) or the notches (phaser) as they move
                        const float where = juce::jlimit (0.05f, 1.0f, d.manual + 0.45f * d.depth * (lfo - 0.5f) * 2.0f);
                        const float teeth = d.type == ModType::flanger ? 3.0f + 7.0f * (1.0f - where) : 3.0f;
                        const float shift = d.type == ModType::flanger ? 0.0f : where * 0.9f;
                        const float c = std::abs (std::cos (juce::MathConstants<float>::pi * teeth * (f - shift)));
                        y = 2.0f * std::pow (c, 0.55f) - 1.0f;
                    }
                    const float py = r.getCentreY() - y * r.getHeight() * 0.42f;
                    if (first) p.startNewSubPath (x, py); else p.lineTo (x, py);
                    first = false;
                }
                const auto c = side == 0 ? colour.brighter (0.15f) : colour.darker (0.25f);
                juce::ColourGradient fade (c.withAlpha (0.0f), r.getX(), 0.0f, c.withAlpha (0.0f), r.getRight(), 0.0f, false);
                fade.addColour (0.15, c.withAlpha ((0.55f + 0.45f * glow) * life * (side == 0 ? 1.0f : 0.6f)));
                fade.addColour (0.85, c.withAlpha ((0.55f + 0.45f * glow) * life * (side == 0 ? 1.0f : 0.6f)));
                g.setGradientFill (fade);
                g.strokePath (p, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            }
        }
        const juce::StringArray names { "Chorus", "Flanger", "Phaser" };
        TimeCell* rate;
        juce::Component *depth, *width, *manual, *low, *high, *main, *harm, *room;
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
            clock += (float) dt;
        }
        void paintPicture (juce::Graphics& g, juce::Rectangle<float> r) override
        {
            // the lead in the middle, the takes beside it: as far apart, as late and as restless as they are
            const auto& t = st::Theme::get();
            const float wide = raw (proc, ids::doublerSpread) * 0.01f, gain = proc.param (ids::doublerLevel).getValue(), life = 0.35f + 0.65f * on;
            const float glow = level.norm (-50.0f, -8.0f) * on, wander = raw (proc, ids::doublerDetune) / 50.0f, late = proc.param (ids::doublerTiming).getValue();
            const auto wave = [&] (juce::Point<float> c, float height, juce::Colour col, float phase, float thick)
            {
                juce::Path p;
                constexpr float half = 26.0f;
                for (int i = 0; i <= 26; ++i)
                {
                    const float f = (float) i / 26.0f, x = c.x - half + 2.0f * half * f;
                    const float y = c.y - height * std::sin (juce::MathConstants<float>::pi * f) * std::sin (juce::MathConstants<float>::twoPi * 2.0f * f + phase);
                    if (i == 0) p.startNewSubPath (x, y); else p.lineTo (x, y);
                }
                juce::ColourGradient fade (col.withAlpha (0.0f), c.x - half, 0.0f, col.withAlpha (0.0f), c.x + half, 0.0f, false);
                fade.addColour (0.3, col);
                fade.addColour (0.7, col);
                g.setGradientFill (fade);
                g.strokePath (p, juce::PathStrokeType (thick, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            };
            const auto middle = r.getCentre();
            const float tall = r.getHeight() * 0.28f;
            st::paint::fadedLine (g, { r.getX(), middle.y }, { r.getRight(), middle.y }, juce::Colours::white.withAlpha (0.08f), 1.0f, 0.2f);
            for (int side = -1; side <= 1; side += 2)
            {
                const float s = (float) side;
                const juce::Point<float> c (middle.x + s * wide * (r.getWidth() * 0.5f - 28.0f), middle.y + wander * 15.0f * std::sin (clock * 0.9f + 2.0f * s) * on + s * wander * 5.0f);
                wave (c, tall * (0.35f + 0.65f * gain) * (0.8f + 0.2f * glow), colour.withAlpha ((0.65f + 0.35f * glow) * life), -(1.2f + 3.0f * late) * (side < 0 ? 0.82f : 1.18f), 1.8f);
            }
            wave (middle, tall, t.text.withAlpha (0.30f + 0.55f * on), 0.0f, 1.8f);
        }
        juce::Component *spread, *detune, *timing, *timbre, *low, *high, *amount, *room;
        float clock = 0.0f;
    };
}

//==============================================================================
EffectsView::EffectsView (StVoxProcessor& p)
{
    panels.push_back (std::make_unique<DelayPanel> (p));
    panels.push_back (std::make_unique<ReverbPanel> (p));
    panels.push_back (std::make_unique<ModPanel> (p));
    panels.push_back (std::make_unique<DoublerPanel> (p));
    for (auto& panel : panels) addAndMakeVisible (*panel);
}

void EffectsView::tick (double dt) { for (auto& p : panels) p->tick (dt); }

void EffectsView::resized()
{
    const auto r = getLocalBounds().reduced (14, 8);
    constexpr int gap = 10;
    const int n = (int) panels.size(), w = (r.getWidth() - gap * (n - 1)) / n;
    for (int i = 0; i < n; ++i) panels[(size_t) i]->setBounds (juce::Rectangle<int> (r.getX() + i * (w + gap), r.getY(), w, r.getHeight()).expanded (EffectPanel::pad));
}

} // namespace stvox
