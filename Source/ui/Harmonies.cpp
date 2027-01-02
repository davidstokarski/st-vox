#include "Harmonies.h"

namespace stvox
{

namespace
{
    juce::String voiceName (int v) { return juce::String (v / 2 + 1) + ((v & 1) != 0 ? "R" : "L"); }

    /** "3rd up" plus an octave shift: "3rd up +8va". */
    juce::String partText (StVoxProcessor& p, int v)
    {
        const int interval = choice (p, ids::voice (v, "interval")), octave = choice (p, ids::voice (v, "octave"));
        auto text = intervalText (interval, p.getScale(), p.getScaleMask());
        if (octave != 0)
        {
            if (interval == 0) return octave > 0 ? "Octave up" : "Octave down";
            text << (octave > 0 ? " +8va" : " -8va");
        }
        return text;
    }

    /** The same in two or three characters: semitones, or the interval's number in a seven note scale ("+3" = third up). */
    juce::String headText (StVoxProcessor& p, int v)
    {
        const int interval = choice (p, ids::voice (v, "interval")), octave = choice (p, ids::voice (v, "octave"));
        const int notes = countNotes (p.getScaleMask()), total = interval + notes * octave;
        if (total == 0) return notes == 7 ? "1" : "0";
        const bool numbered = notes == 7 && p.getScale() != Scale::custom;
        return (total > 0 ? "+" : "-") + juce::String (std::abs (total) + (numbered ? 1 : 0));
    }

    constexpr float headRadius = 15.8f, leadRadius = 27.5f;
    constexpr float glowTop = 260.0f, glowReach = 18.0f;      // a string's light: above and below the floor
    constexpr float arcFrom = -140.0f, arcSweep = 280.0f;
    juce::Colour lit (juce::Colour c, float k) { return c.interpolatedWith (juce::Colours::white, k); }

    /** The light of a line `width` wide that ends on the floor, blurred by `sigma`: twice the design size. */
    juce::Image makeGlow (juce::Colour colour, float width, float sigma, bool roundEnd)
    {
        constexpr float scale = 2.0f;
        const float w = width * 0.5f, half = w + 3.0f * sigma, soft = 1.0f / (sigma * juce::MathConstants<float>::sqrt2);
        juce::Image img (juce::Image::ARGB, juce::roundToInt (2.0f * half * scale), juce::roundToInt ((glowTop + glowReach) * scale), true);
        juce::Image::BitmapData data (img, juce::Image::BitmapData::writeOnly);
        auto across = [&] (float d) { return 0.5f * (std::erf ((d + w) * soft) - std::erf ((d - w) * soft)); };
        for (int y = 0; y < img.getHeight(); ++y)
        {
            const float below = ((float) y + 0.5f) / scale - glowTop;
            const float out = smoothstep ((glowReach - below) / 7.0f);       // gone before the stage ends
            for (int x = 0; x < img.getWidth(); ++x)
            {
                const float side = ((float) x + 0.5f) / scale - half;
                const float v = roundEnd ? across (std::hypot (side, juce::jmax (0.0f, below))) : across (side) * 0.5f * std::erfc (below * soft);
                data.setPixelColour (x, y, colour.withAlpha (v * out));
            }
        }
        return img;
    }

    /** A dark round head with a thin outline and an arc that goes as far as `value`. */
    void paintHead (juce::Graphics& g, juce::Point<float> c, float radius, float value, juce::Colour colour, float arcWidth, float alpha, float over)
    {
        const auto& t = st::Theme::get();
        const auto disc = juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c);
        juce::Path face;
        face.addEllipse (disc);
        style::fillFace (g, face, disc, 0.06f * over);
        g.setColour (t.silkOutline.interpolatedWith (t.text, 0.45f * over).withAlpha (0.8f * alpha));
        g.drawEllipse (disc, 0.85f);
        if (value < 0.004f) return;
        juce::Path arc;
        arc.addCentredArc (c.x, c.y, radius, radius, 0.0f, juce::degreesToRadians (arcFrom), juce::degreesToRadians (arcFrom + arcSweep * value), true);
        g.setColour (colour.withAlpha (alpha));
        g.strokePath (arc, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    /** Nested threads from the floor to the head. `swing` gives the middle one's way sideways at 0..1 along the string, for a
        thread that follows so many seconds later; `spread` is how far the others stand from it. */
    template <typename Swing>
    void paintString (juce::Graphics& g, juce::Point<float> foot, float length, int pairs, float spread, juce::Colour colour, float width, float alpha, Swing&& swing)
    {
        constexpr int steps = 24;
        auto trace = [&] (juce::Path& p, float k)
        {
            p.startNewSubPath (foot);
            for (int i = 1; i <= steps; ++i)
            {
                const float f = (float) i / (float) steps;
                p.lineTo (foot.x + swing (f, std::abs (k) * 0.011f) + k * spread * std::cos (2.2f * f) * std::sin (juce::MathConstants<float>::pi * f), foot.y - length * f);
            }
        };
        for (int k = pairs; k >= 0; --k)
        {
            juce::Path p;
            trace (p, (float) k);
            if (k > 0) trace (p, (float) -k);
            g.setColour (k > 0 ? colour.withAlpha ((0.42f - 0.07f * (float) k) * alpha) : lit (colour, 0.15f).withAlpha (0.95f * alpha));
            g.strokePath (p, juce::PathStrokeType (k > 0 ? 0.76f : width, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
    }
}

//==============================================================================
void HarmonyStage::paintFloor (juce::Graphics& g, juce::Rectangle<float> all)
{
    const auto r = fieldOf (all);
    const juce::Point<float> foot (all.getCentreX(), groundOf (all));
    paintDisplay (g, all);
    // rings around the lead: 25 % and 50 % of pan, two more further out
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    for (float ring : { 0.125f, 0.25f, 0.4385f, 0.6225f })
    {
        const float radius = ring * r.getWidth();
        juce::Path p;
        p.addCentredArc (foot.x, foot.y, radius, radius, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi, true);
        g.strokePath (p, juce::PathStrokeType (0.75f));
    }
    st::paint::fadedLine (g, { 22.0f, foot.y }, { all.getRight() - 22.0f, foot.y }, juce::Colours::white.withAlpha (0.2f), 0.85f, 0.08f);
    g.setFont (st::fonts::medium (11.6f));
    g.setColour (st::Theme::get().textFaint);
    g.drawText ("L", juce::Rectangle<float> (20.0f, 14.0f).withCentre ({ r.getX() - 34.5f, foot.y - 10.8f }), juce::Justification::centred, false);
    g.drawText ("R", juce::Rectangle<float> (20.0f, 14.0f).withCentre ({ r.getRight() + 34.0f, foot.y - 10.8f }), juce::Justification::centred, false);
}

//==============================================================================
HarmonyStage::HarmonyStage (StVoxProcessor& p) : proc (p)
{
    for (int i = 0; i < limits::numPairs; ++i) glows[(size_t) i] = makeGlow (style::pairColour (i), 6.2f, 4.1f, false);
    glows.back() = makeGlow (style::leadColour(), 31.6f, 4.1f, true);
}

juce::Point<float> HarmonyStage::positionOf (int v) const
{
    const auto r = field();
    auto& level = proc.param (ids::voice (v, "level"));
    return { r.getCentreX() + raw (proc, ids::voice (v, "pan")) * 0.01f * r.getWidth() * 0.5f, r.getBottom() - level.getValue() * r.getHeight() };
}

juce::Point<float> HarmonyStage::leadPosition() const
{
    const auto r = field();
    return { r.getCentreX(), r.getBottom() - proc.param (ids::mainLevel).getValue() * r.getHeight() };
}

juce::Rectangle<float> HarmonyStage::tagBeside (juce::Point<float> c, bool isLead, float w) const
{
    // above the head, or below it where the voicings and the controls beside them stand
    const float by = isLead ? 41.0f : 33.0f;
    return juce::Rectangle<float> (w, 21.0f).withCentre ({ juce::jlimit (w * 0.5f + 8.0f, (float) getWidth() - w * 0.5f - 8.0f, c.x), c.y < by + 52.0f ? c.y + by : c.y - by });
}

int HarmonyStage::itemAt (juce::Point<float> p) const
{
    int best = -1;
    float nearest = 24.0f;
    if (const float d = main.look.at.getDistanceFrom (p); d < 30.0f) { best = lead; nearest = d; }
    for (int v = 0; v < limits::numVoices; ++v)
    {
        const float d = voices[(size_t) v].look.at.getDistanceFrom (p) + (isOn (proc, ids::voice (v, "on")) ? 0.0f : 6.0f);
        if (d < nearest) { nearest = d; best = v; }
    }
    return best;
}

bool HarmonyStage::Item::update (double dt, bool jump, juce::Point<float> at, float arc, const juce::String& text)
{
    const auto before = look;
    auto ease = [&] (st::Animated& a, float speed) { if (jump) a.snap (a.target); else a.tick (dt, speed); return a.current; };
    look.at = at;
    look.arc = arc;
    look.text = text;
    look.level = ease (level, 30.0f);
    look.on = ease (on, 14.0f);
    look.chosen = ease (chosen, 16.0f);
    look.over = ease (over, 20.0f);
    look.alpha = ease (alpha, 14.0f);
    if (look.level < 0.002f) look.level = 0.0f;
    return look.level > 0.0f || ! (look == before);          // a string that sounds swings
}

juce::Rectangle<int> HarmonyStage::strip (const Look& l, bool isLead) const
{
    const float r = isLead ? leadRadius + 4.0f : headRadius + 8.0f;
    return juce::Rectangle<float>::leftTopRightBottom (l.at.x - r, l.at.y - r, l.at.x + r, (float) getHeight()).getSmallestIntegerContainer();
}

void HarmonyStage::show (Tag& tag, const juce::String& text, juce::Rectangle<float> box, double dt)
{
    const auto old = tag.box;
    const float alpha = tag.alpha.current;
    const bool other = text.isNotEmpty() && (text != tag.text || box != tag.box);
    if (other) { tag.text = text; tag.box = box; }
    tag.alpha.setTarget (text.isEmpty() ? 0.0f : 1.0f);
    tag.alpha.tick (dt, 22.0f);
    if (! other && juce::exactlyEqual (alpha, tag.alpha.current)) return;
    repaint (old.expanded (2.0f).getSmallestIntegerContainer());
    repaint (tag.box.expanded (2.0f).getSmallestIntegerContainer());
}

void HarmonyStage::tick (double dt)
{
    auto& engine = proc.getEngine();
    time += dt;
    const bool jump = ! placed, midi = isOn (proc, ids::midiOn);
    const float k = placed ? 1.0f - std::exp (-24.0f * (float) dt) : 1.0f, life = isOn (proc, ids::harmoniesOn) ? 1.0f : 0.35f;
    const int solo = engine.soloVoices.load();
    auto glide = [k] (juce::Point<float> from, juce::Point<float> to) { const auto d = to - from; return std::abs (d.x) + std::abs (d.y) < 0.05f ? to : from + d * k; };
    auto draw = [&] (Item& x, bool isLead, juce::Point<float> to, float arc, const juce::String& text)
    {
        const auto before = strip (x.look, isLead);
        if (! x.update (dt, jump, glide (x.look.at, to), arc, text)) return;
        repaint (before);
        repaint (strip (x.look, isLead));
    };

    for (int v = 0; v < limits::numVoices; ++v)
    {
        auto& x = voices[(size_t) v];
        const bool on = isOn (proc, ids::voice (v, "on")), silenced = solo != 0 && (solo & (1 << v)) == 0;
        x.meter.update (juce::Decibels::gainToDecibels (engine.harmonizer.meterLevel[(size_t) v].load(), -100.0f), dt);
        if (const float n = engine.harmonizer.meterNote[(size_t) v].load(); n > 1.0f) x.note = n;
        x.level.setTarget (on ? x.meter.norm (-50.0f, -4.0f) * life : 0.0f);
        x.on.setTarget (on ? 1.0f : 0.0f);
        x.chosen.setTarget (v == selected || (linked (v) && (v ^ 1) == selected) ? 1.0f : 0.0f);
        x.over.setTarget (hover == v || dragged == v || (hover >= 0 && hover < lead && (hover ^ 1) == v && linked (v)) ? 1.0f : 0.0f);
        x.alpha.setTarget (life * (silenced ? 0.35f : 1.0f));
        draw (x, false, positionOf (v), proc.param (ids::voice (v, "level")).getValue(),
              ! midi ? headText (proc, v) : x.meter.db > -60.0f ? noteName (juce::roundToInt (x.note)) : juce::String());
    }
    const bool muted = isOn (proc, ids::mainMute);
    main.meter.update (juce::Decibels::gainToDecibels (engine.leadPeak.read(), -100.0f), dt);
    main.level.setTarget (muted ? 0.0f : main.meter.norm (-50.0f, -4.0f));
    main.on.setTarget (muted ? 0.0f : 1.0f);
    main.over.setTarget (hover == lead || dragged == lead ? 1.0f : 0.0f);
    main.alpha.setTarget (1.0f);
    draw (main, true, leadPosition(), proc.param (ids::mainLevel).getValue(), muted ? "Mute" : "Lead");
    placed = true;

    // what a voice is, while the pointer is on it
    const int item = dragged >= 0 ? dragged : hover;
    if (item >= 0 && ! entry.isOpen())
    {
        const auto text = hintText (item);
        const auto c = item == lead ? main.look.at : voices[(size_t) item].look.at;
        show (hint, text, tagBeside (c, item == lead, hint.widthOf (text, st::fonts::semibold (12.0f)) + 22.0f), dt);
    }
    else show (hint, {}, {}, dt);
    const auto note = messageText();
    show (message, note, juce::Rectangle<float> (message.widthOf (note, st::fonts::medium (12.9f)) + 28.0f, 24.0f).withCentre ({ (float) getWidth() * 0.5f, 60.0f }), dt);
}

juce::String HarmonyStage::hintText (int item) const
{
    if (item == lead) return "Lead   " + proc.param (ids::mainLevel).getCurrentValueAsText();
    if (! isOn (proc, ids::voice (item, "on"))) return "Click to add voice " + voiceName (item);
    return (isOn (proc, ids::midiOn) ? juce::String() : partText (proc, item) + "   ")
         + proc.param (ids::voice (item, "level")).getCurrentValueAsText() + "   " + proc.param (ids::voice (item, "pan")).getCurrentValueAsText();
}

juce::String HarmonyStage::messageText() const
{
    if (! isOn (proc, ids::harmoniesOn)) return "Harmonies are off";
    bool any = false;
    for (int v = 0; v < limits::numVoices; ++v) any = any || isOn (proc, ids::voice (v, "on"));
    if (! any) return "Pick a voicing, or click a voice to add it";
    const bool midi = isOn (proc, ids::midiOn);
    const auto& held = proc.getEngine().harmonizer.midiNote;
    if (midi && std::all_of (held.begin(), held.end(), [] (auto& n) { return n.load() < 0; })) return "Hold notes on a keyboard and the voices sing them";
    if (! midi && proc.getScale() == Scale::chromatic)
        for (int v = 0; v < limits::numVoices; ++v)
            if (isOn (proc, ids::voice (v, "on")) && choice (proc, ids::voice (v, "interval")) % 12 != 0)
                return "Choose the song's key above and the voices follow its scale";
    return {};
}

void HarmonyStage::paintGlow (juce::Graphics& g, int which, juce::Point<float> head, float alpha) const
{
    const auto& img = glows[(size_t) which];
    const float w = (float) img.getWidth() * 0.5f, h = (float) img.getHeight() * 0.5f;
    g.saveState();
    g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (head.x - w, head.y, head.x + w, (float) getHeight()).getSmallestIntegerContainer());      // its top is behind the head
    g.setOpacity (juce::jlimit (0.0f, 1.0f, alpha));
    g.drawImage (img, { head.x - w * 0.5f, ground() - glowTop, w, h });
    g.restoreState();
}

void HarmonyStage::paintVoice (juce::Graphics& g, int v) const
{
    const auto& t = st::Theme::get();
    const auto& l = voices[(size_t) v].look;
    const auto colour = style::pairColour (v / 2);
    const auto c = l.at;
    const float bottom = ground(), off = 1.0f - l.on, alpha = l.alpha * l.on;

    if (l.chosen > 0.0f)
    {
        juce::Path mark;
        mark.addTriangle (c.x - 4.1f, bottom + 11.7f, c.x + 4.1f, bottom + 11.7f, c.x, bottom + 5.5f);
        g.setColour (colour.withAlpha (l.chosen * (0.55f + 0.45f * l.on)));
        g.fillPath (mark);
    }
    if (off > 0.0f)
    {
        // a place for a voice: a small ring on a faint line, a plus under the pointer
        st::paint::fadedLine (g, { c.x, bottom }, { c.x, c.y + 8.0f }, colour.withAlpha ((0.16f + 0.24f * l.over) * l.alpha * off), 0.85f, 0.2f);
        const auto dot = juce::Rectangle<float> (16.0f, 16.0f).withCentre (c);
        g.setColour (t.silkFace.withAlpha (off));
        g.fillEllipse (dot);
        g.setColour (colour.withAlpha ((0.42f + 0.48f * l.over) * l.alpha * off));
        g.drawEllipse (dot.reduced (0.8f), 1.2f);
        if (l.over > 0.0f)
        {
            g.setColour (colour.withAlpha (0.9f * l.over * l.alpha * off));
            g.drawLine ({ c.x - 3.5f, c.y, c.x + 3.5f, c.y }, 1.4f);
            g.drawLine ({ c.x, c.y - 3.5f, c.x, c.y + 3.5f }, 1.4f);
        }
    }
    if (l.on <= 0.0f) return;

    // the string swings as loud as the voice sounds; its threads open with it and follow a little later
    const float length = bottom - c.y - headRadius + 0.5f, loud = l.level * juce::jmin (1.0f, length / 74.0f), swing = 5.5f * loud;
    paintGlow (g, v / 2, c, (0.10f + 0.10f * l.level) * alpha);
    paintString (g, { c.x, bottom }, length, 2, 2.9f * (0.55f + 0.75f * loud), colour, 1.65f + 0.35f * l.over, alpha, [&] (float f, float late)
    {
        const double now = time - late;
        return swing * std::sin (juce::MathConstants<float>::pi * f) * (float) std::sin (now * juce::MathConstants<double>::twoPi * (3.1 + 0.37 * v))
             + 0.45f * swing * std::sin (3.0f * juce::MathConstants<float>::pi * f) * (float) std::sin (now * 31.0 + v);
    });

    if (l.chosen > 0.0f)
    {
        constexpr float halo = 21.6f;
        juce::ColourGradient light (colour.withAlpha (0.14f * l.chosen * alpha), c.x, c.y, colour.withAlpha (0.0f), c.x + halo, c.y, true);
        light.addColour (0.91, colour.withAlpha (0.14f * l.chosen * alpha));
        g.setGradientFill (light);
        g.fillEllipse (juce::Rectangle<float> (halo * 2.0f, halo * 2.0f).withCentre (c));
    }
    paintHead (g, c, headRadius * (0.5f + 0.5f * l.on), l.arc, colour, 1.95f, alpha, l.over);            // grows out of the small ring
    g.setColour (t.text.withAlpha (alpha));
    g.setFont (st::fonts::semibold (12.5f));
    if (st::fonts::stringWidth (g.getCurrentFont(), l.text) > 26.0f) g.setFont (st::fonts::semibold (10.6f));
    g.drawText (l.text, juce::Rectangle<float> (40.0f, 20.0f).withCentre (c), juce::Justification::centred, false);
}

void HarmonyStage::paintLead (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto& l = main.look;
    const auto colour = t.textFaint.interpolatedWith (style::leadColour(), l.on);
    const auto c = l.at;
    const float bottom = ground(), length = bottom - c.y - leadRadius + 0.5f;

    paintGlow (g, limits::numPairs, c, (0.10f + 0.04f * l.level) * (0.4f + 0.6f * l.on));
    const float swing = 2.4f * l.level;
    paintString (g, { c.x, bottom }, length, 5, 3.6f * (0.55f + 0.7f * l.level), colour, 1.65f, 0.6f + 0.4f * l.on, [&] (float f, float late)
    {
        const double now = time - late;
        return swing * std::sin (juce::MathConstants<float>::pi * f) * ((float) std::sin (now * juce::MathConstants<double>::twoPi * 2.7) + 0.5f * std::sin (6.0f * f + (float) std::sin (now * 5.3)));
    });
    // lit as high as the voice is loud
    if (l.level > 0.0f)
    {
        const float h = length * l.level;
        g.setColour (lit (colour, 0.1f).withAlpha (juce::jmin (1.0f, h / 4.0f)));
        g.fillRoundedRectangle (c.x - 2.06f, bottom - h, 4.12f, h, 2.06f);
    }

    paintHead (g, c, leadRadius, l.arc, colour, 2.35f, 1.0f, l.over);
    g.setColour (t.textFaint.interpolatedWith (t.text, l.on));
    g.setFont (st::fonts::semibold (12.9f));
    g.drawText (l.text, juce::Rectangle<float> (50.0f, 18.0f).withCentre ({ c.x, c.y - 4.5f }), juce::Justification::centred, false);
    // breath under the name
    g.setColour (lit (colour, 0.1f).withAlpha (0.55f + 0.45f * l.level));
    for (int i = -2; i <= 2; ++i)
    {
        const float h = 2.4f + 11.0f * l.level * (1.0f - 0.22f * (float) std::abs (i)) * (0.6f + 0.4f * (float) std::sin (time * 9.0 + i * 1.7));
        g.fillRoundedRectangle (juce::Rectangle<float> (1.95f, h).withCentre ({ c.x + 4.8f * (float) i, c.y + 9.0f }), 0.97f);
    }
}

void HarmonyStage::paintTag (juce::Graphics& g, const Tag& tag, const juce::Font& font, juce::Colour colour) const
{
    if (tag.alpha.current <= 0.004f || tag.text.isEmpty()) return;
    const float round = tag.box.getHeight() * 0.5f;
    g.setColour (st::Theme::get().bg3.withAlpha (0.95f * tag.alpha.current));
    g.fillRoundedRectangle (tag.box, round);
    g.setColour (juce::Colours::white.withAlpha (0.1f * tag.alpha.current));
    g.drawRoundedRectangle (tag.box.reduced (0.4f), round - 0.4f, 0.8f);
    g.setColour (colour.withAlpha (tag.alpha.current));
    g.setFont (font);
    g.drawText (tag.text, tag.box, juce::Justification::centred, false);
}

void HarmonyStage::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    for (int pass = 0; pass < 2; ++pass)
        for (int v = limits::numVoices; --v >= 0;)
        {
            const auto& l = voices[(size_t) v].look;
            if ((l.on > 0.5f) == (pass == 1) && g.clipRegionIntersects (strip (l, false))) paintVoice (g, v);
        }
    if (g.clipRegionIntersects (strip (main.look, true))) paintLead (g);
    paintTag (g, hint, st::fonts::semibold (12.0f), t.text);
    paintTag (g, message, st::fonts::medium (12.9f), t.textDim.brighter (0.2f));
}

void HarmonyStage::mouseMove (const juce::MouseEvent& e)
{
    if (! wheelTurn.isResting (e)) setHover (itemAt (e.position));
}

void HarmonyStage::setHover (int now)
{
    if (now == hover) return;
    hover = now;
    setMouseCursor (now < 0 ? juce::MouseCursor::NormalCursor : now < lead && ! isOn (proc, ids::voice (now, "on")) ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::DraggingHandCursor);
    setTooltip (now < 0 ? juce::String() : now == lead ? juce::String ("The lead vocal: drag up or down or use the wheel for its level (Shift = fine), double-click types it, ") + st::platform::kCmdKey + "-click resets it, right-click to mute"
                : "Voice " + voiceName (now) + ": drag for pan and level, wheel for the level (Shift = fine), double-click to reset, right-click to switch it off and for more");
}

void HarmonyStage::switchVoice (int v, bool on)
{
    const float value = on ? 1.0f : 0.0f;
    if (linked (v)) setParams (proc, "Harmony " + juce::String (v / 2 + 1) + (on ? "  on" : "  off"), { { ids::voice (v, "on"), value }, { ids::voice (v ^ 1, "on"), value } });
    else setParams (proc, "Harmony " + voiceName (v) + (on ? "  on" : "  off"), { { ids::voice (v, "on"), value } });
}

void HarmonyStage::showMenu (int item)
{
    if (item == lead)
    {
        st::showParameterMenu (*this, proc.param (ids::mainLevel), [this] { resetItem (lead); }, [this] (juce::PopupMenu& menu)
        {
            const bool muted = isOn (proc, ids::mainMute);
            menu.addItem ("Mute", true, muted, [this, muted] { setValue (proc, proc.param (ids::mainMute), muted ? 0.0f : 1.0f); });
        });
        return;
    }
    juce::PopupMenu m;
    const bool on = isOn (proc, ids::voice (item, "on"));
    auto& soloed = proc.getEngine().soloVoices;
    const int bits = linked (item) ? 3 << (item & ~1) : 1 << item;
    m.addSectionHeader ("Voice " + voiceName (item));
    m.addItem (1, "On", true, on);
    m.addItem (2, "Solo", on, (soloed.load() & bits) == bits);
    m.addItem (3, "Linked with " + voiceName (item ^ 1), true, linked (item));
    m.addSeparator();
    m.addItem (4, "Reset pan and level");
    st::showMenu (m, this, [safe = juce::Component::SafePointer<HarmonyStage> (this), item, on, bits] (int id)
    {
        if (safe == nullptr) return;
        auto& p = safe->proc;
        if (id == 1) safe->switchVoice (item, ! on);
        if (id == 2) { auto& s = p.getEngine().soloVoices; s.store ((s.load() & bits) == bits ? s.load() & ~bits : s.load() | bits); }
        if (id == 3) setParams (p, "Harmony Link", { { ids::pairLink (item / 2), isOn (p, ids::pairLink (item / 2)) ? 0.0f : 1.0f } });
        if (id == 4) safe->resetItem (item);
    }, true);
}

void HarmonyStage::mouseDown (const juce::MouseEvent& e)
{
    st::WheelTurn::endAny();
    if (e.getNumberOfClicks() < 3) st::ValueEntry::closeAny();       // what was typed comes before this gesture
    const int item = itemAt (e.position);
    if (item < 0) return;
    if (item != lead && onSelect) onSelect (item);
    if (e.mods.isPopupMenu()) { showMenu (item); return; }
    if (item != lead && ! isOn (proc, ids::voice (item, "on"))) { switchVoice (item, true); return; }
    if (e.mods.isCommandDown() || e.mods.isAltDown()) { resetItem (item); return; }
    dragged = item;
    moved = false;
    from = item == lead ? leadPosition() : positionOf (item);
    trail.begin (e);
}

void HarmonyStage::mouseDrag (const juce::MouseEvent& e)
{
    if (dragged < 0) return;
    const auto p = from + trail.move (e);
    auto attach = [this] (const juce::String& id)
    {
        auto a = std::make_unique<juce::ParameterAttachment> (proc.param (id), [] (float) {}, &proc.undoManager);
        a->beginGesture();
        return a;
    };
    if (! moved)
    {
        if (e.getDistanceFromDragStart() < 2) return;
        moved = true;
        entry = {};                                              // left open by the third press of a triple click: the drag counts
        if (dragged == lead) edits[0].level = attach (ids::mainLevel);
        else
            for (int i = 0; i < (linked (dragged) ? 2 : 1); ++i)
            {
                edits[(size_t) i].pan = attach (ids::voice (dragged ^ i, "pan"));
                edits[(size_t) i].level = attach (ids::voice (dragged ^ i, "level"));
            }
    }
    const auto r = field();
    const float level = juce::jlimit (0.0f, 1.0f, (r.getBottom() - p.y) / r.getHeight());
    if (dragged == lead) { edits[0].level->setValueAsPartOfGesture (proc.param (ids::mainLevel).convertFrom0to1 (level)); return; }
    float pan = juce::jlimit (-100.0f, 100.0f, (p.x - r.getCentreX()) / (r.getWidth() * 0.5f) * 100.0f);
    if (std::abs (pan) < 2.5f && ! e.mods.isShiftDown()) pan = 0.0f;
    for (int i = 0; i < 2; ++i)
    {
        auto& ed = edits[(size_t) i];
        if (ed.pan != nullptr) ed.pan->setValueAsPartOfGesture (i == 0 ? pan : -pan);
        if (ed.level != nullptr) ed.level->setValueAsPartOfGesture (proc.param (ids::voice (dragged, "level")).convertFrom0to1 (level));
    }
}

void HarmonyStage::letGo()
{
    for (auto& ed : edits)
    {
        if (ed.pan != nullptr) ed.pan->endGesture();
        if (ed.level != nullptr) ed.level->endGesture();
        ed = {};
    }
}

void HarmonyStage::mouseUp (const juce::MouseEvent& e)
{
    letGo();
    if (dragged >= 0 && moved) proc.undoManager.setCurrentTransactionName (dragged == lead ? juce::String ("Main Vocal Level") : "Harmony " + voiceName (dragged) + "  moved");
    dragged = -1;
    mouseMove (e);
}

void HarmonyStage::mouseDoubleClick (const juce::MouseEvent& e)
{
    const int item = itemAt (e.position);
    if (item < 0 || e.mods.isAnyModifierKeyDown() || e.mods.isPopupMenu()) return;
    if (item != lead) { resetItem (item); return; }              // it moves in two directions: nothing to type
    auto& p = proc.param (ids::mainLevel);
    typeValue (entry, *this, tagBeside (leadPosition(), true, 76.0f).toNearestInt(), p, [this, &p] (float v) { setValue (proc, p, v); });
}

void HarmonyStage::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (! wheelTurn.goesOn (e) || wheelItem < 0) wheelItem = itemAt (e.position);
    const int item = wheelItem;
    if (item < 0 || dragged >= 0 || (item != lead && ! isOn (proc, ids::voice (item, "on")))) { juce::Component::mouseWheelMove (e, w); return; }
    auto& p = proc.param (item == lead ? ids::mainLevel : ids::voice (item, "level"));
    if (! wheelTurn.turn (p, &proc.undoManager, e, w) || item == lead || ! linked (item)) return;
    auto& other = proc.param (ids::voice (item ^ 1, "level"));
    other.beginChangeGesture();
    other.setValueNotifyingHost (p.getValue());
    other.endChangeGesture();
    st::gesture::nameStep (p, &proc.undoManager);                // the same step
}

void HarmonyStage::resetItem (int item)
{
    if (item == lead) { auto& p = proc.param (ids::mainLevel); setValue (proc, p, p.getDefaultValue()); return; }
    auto def = [this] (int v, const char* s) { auto& p = proc.param (ids::voice (v, s)); return p.convertFrom0to1 (p.getDefaultValue()); };
    const int other = item ^ 1;
    if (linked (item)) setParams (proc, "Harmony " + juce::String (item / 2 + 1) + "  reset", { { ids::voice (item, "pan"), def (item, "pan") }, { ids::voice (item, "level"), def (item, "level") },
                                                                                               { ids::voice (other, "pan"), def (other, "pan") }, { ids::voice (other, "level"), def (other, "level") } });
    else setParams (proc, "Harmony " + voiceName (item) + "  reset", { { ids::voice (item, "pan"), def (item, "pan") }, { ids::voice (item, "level"), def (item, "level") } });
}

//==============================================================================
VoicingBox::VoicingBox (StVoxProcessor& p) : proc (p)
{
    setTooltip ("Chord voicings: set the intervals of all four pairs. They need a scale.");
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    for (auto* b : { &previous, &next }) { b->setMinimal (true); addAndMakeVisible (b); }
    previous.onClick = [this] { step (-1); };
    next.onClick = [this] { step (1); };
    refresh();
}

int VoicingBox::find() const
{
    const auto& all = getVoicings();
    for (int i = 0; i < (int) all.size(); ++i)
    {
        bool same = true;
        for (int v = 0; v < limits::numVoices && same; ++v)
        {
            const auto& want = all[(size_t) i].pairs[(size_t) (v / 2)];
            same = isOn (proc, ids::voice (v, "on")) == want.on
                && (! want.on || (choice (proc, ids::voice (v, "interval")) == want.steps && choice (proc, ids::voice (v, "octave")) == want.octave));
        }
        if (same) return i;
    }
    return -1;
}

void VoicingBox::refresh()
{
    const auto scale = proc.getScale();
    usable = scale != Scale::chromatic && scale != Scale::custom;
    const bool midi = isOn (proc, ids::midiOn);
    current = find();
    bool any = false;
    for (int v = 0; v < limits::numVoices; ++v) any = any || isOn (proc, ids::voice (v, "on"));
    const auto now = midi ? juce::String ("Played by MIDI") : ! usable ? juce::String ("Voicings need a scale") : current >= 0 ? juce::String (getVoicings()[(size_t) current].name) : any ? juce::String ("Own voicing") : juce::String ("Select voicing");
    const bool active = usable && ! midi;
    if (now == text && previous.isEnabled() == active) return;
    text = now;
    for (auto* b : { &previous, &next }) { b->setEnabled (active); b->setAlpha (active ? 1.0f : 0.3f); }
    repaint();
}

void VoicingBox::step (int delta)
{
    const int n = (int) getVoicings().size();
    proc.applyVoicing (current < 0 ? (delta > 0 ? 0 : n - 1) : (current + delta + n) % n);
    refresh();
}

void VoicingBox::resized()
{
    previous.setBounds (getLocalBounds().removeFromLeft (28).reduced (3, 3));
    next.setBounds (getLocalBounds().removeFromRight (28).reduced (3, 3));
}

void VoicingBox::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const bool over = isMouseOver (true);
    const float round = r.getHeight() * 0.5f;
    g.setColour (t.silkFace.interpolatedWith (juce::Colours::white, over ? 0.05f : 0.0f).withAlpha (0.8f));
    g.fillRoundedRectangle (r, round);
    g.setColour (juce::Colours::white.withAlpha (over ? 0.22f : 0.14f));
    g.drawRoundedRectangle (r, round, 0.75f);
    g.setFont (st::fonts::semibold (12.9f));
    g.setColour (usable && current >= 0 ? t.text : t.textDim);
    g.drawText (text, r.reduced (28.0f, 0.0f), juce::Justification::centred, true);
}

void VoicingBox::showMenu()
{
    juce::PopupMenu m;
    if (! usable)
    {
        m.addItem (-1, "Voicings need a scale: choose one under Key", false);
        m.addSeparator();
    }
    const auto& all = getVoicings();
    juce::StringArray groups;
    for (auto& v : all) groups.addIfNotAlreadyThere (v.group);
    for (auto& group : groups)
    {
        juce::PopupMenu sub;
        for (int i = 0; i < (int) all.size(); ++i)
            if (group == all[(size_t) i].group) sub.addItem (i + 1, all[(size_t) i].name, usable, i == current);
        m.addSubMenu (group, sub, usable);
    }
    m.addSeparator();
    m.addItem (1000, "All voices off");
    st::showMenu (m, this, [safe = juce::Component::SafePointer<VoicingBox> (this)] (int id)
    {
        if (safe == nullptr || id <= 0) return;
        if (id == 1000)
        {
            safe->proc.undoManager.beginNewTransaction ("All voices off");
            for (int v = 0; v < limits::numVoices; ++v)
            {
                auto& p = safe->proc.param (ids::voice (v, "on"));
                p.beginChangeGesture();
                p.setValueNotifyingHost (0.0f);
                p.endChangeGesture();
            }
        }
        else safe->proc.applyVoicing (id - 1);
        safe->refresh();
    });
}

//==============================================================================
PairLine::PairLine (StVoxProcessor& p, int index)
    : proc (p), pair (index), colour (style::pairColour (index)),
      solo ("Solo: hear only this pair (and other soloed ones)", colour)
{
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    addAndMakeVisible (solo);
    solo.onClick = [this]
    {
        auto& s = proc.getEngine().soloVoices;
        const int bits = 3 << (pair * 2);
        s.store ((s.load() & bits) != 0 ? s.load() & ~bits : s.load() | bits);
    };
}

void PairLine::SoloButton::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto& t = st::Theme::get();
    const auto c = getLocalBounds().toFloat().getCentre().translated (-0.2f, -0.7f);
    juce::Path band;
    band.startNewSubPath (c.x - 4.1f, c.y + 2.1f);
    band.lineTo (c.x - 4.1f, c.y);
    band.addCentredArc (c.x, c.y, 4.1f, 4.1f, 0.0f, -juce::MathConstants<float>::halfPi, juce::MathConstants<float>::halfPi);
    band.lineTo (c.x + 4.1f, c.y + 2.1f);
    g.setColour (getToggleState() ? lit : over ? t.text : t.textDim);
    g.strokePath (band, juce::PathStrokeType (1.1f));
    for (float x : { -5.15f, 2.4f }) g.fillRoundedRectangle (c.x + x, c.y + 0.7f, 2.75f, 4.1f, 1.0f);
}

void PairLine::update (bool isSelected)
{
    const int l = pair * 2, r = l + 1;
    const bool soloed = (proc.getEngine().soloVoices.load() & (3 << l)) != 0;
    const bool nowOn = isOn (proc, ids::voice (l, "on")) || isOn (proc, ids::voice (r, "on"));
    if (soloed != solo.getToggleState()) solo.setToggleState (soloed, juce::dontSendNotification);
    auto now = isOn (proc, ids::midiOn) ? juce::String ("MIDI") : partText (proc, l);
    if (! isOn (proc, ids::pairLink (pair)) && ! isOn (proc, ids::midiOn) && partText (proc, r) != now) now << " / " << partText (proc, r);
    if (nowOn == on && isSelected == selected && now == text) return;
    on = nowOn; selected = isSelected; text = now;
    repaint();
}

void PairLine::resized() { solo.setBounds (getLocalBounds().withTrimmedRight (4).removeFromRight (24).withSizeKeepingCentre (22, 22)); }

void PairLine::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const auto r = getLocalBounds().toFloat().reduced (0.4f, 1.4f);
    constexpr float round = 9.6f;
    if (selected || isMouseOver (true))
    {
        g.setColour (juce::Colours::white.withAlpha (selected ? 0.06f : 0.03f));
        g.fillRoundedRectangle (r, round);
    }
    if (selected)
    {
        g.setColour (colour.withAlpha (on ? 0.4f : 0.25f));
        g.drawRoundedRectangle (r, round, 0.75f);
    }
    TogglePill::paintPill (g, pill(), on, pill().expanded (6.0f, 5.0f).contains (getMouseXYRelative().toFloat()), colour);
    const float middle = (float) getHeight() * 0.5f;
    for (int i = -1; i <= 1; ++i)
    {
        const float h = i == 0 ? 1.5f : 0.85f;
        g.setColour (colour.withAlpha ((i == 0 ? 1.0f : 0.45f) * (on ? 1.0f : 0.4f)));
        g.fillRoundedRectangle (juce::Rectangle<float> (9.0f, h).withCentre ({ 48.8f, middle + 2.1f * (float) i }), h * 0.5f);
    }
    g.setFont (st::fonts::semibold (12.9f));
    g.setColour (on ? t.text : t.textFaint);
    g.drawFittedText (text, getLocalBounds().withTrimmedLeft (61).withTrimmedRight (32), juce::Justification::centredLeft, 1, 0.8f);
}

void PairLine::mouseDown (const juce::MouseEvent& e)
{
    if (onSelect) onSelect();
    if (! pill().expanded (6.0f, 5.0f).contains (e.position)) return;
    const float v = on ? 0.0f : 1.0f;
    setParams (proc, "Harmony " + juce::String (pair + 1) + (on ? "  off" : "  on"), { { ids::voice (pair * 2, "on"), v }, { ids::voice (pair * 2 + 1, "on"), v } });
}

//==============================================================================
juce::Rectangle<int> GridCard::cell (int col, int row) const
{
    const auto r = getLocalBounds().reduced (pad).reduced (inset, 0);
    const int w = (r.getWidth() - 2 * gap) / 3;
    return { r.getX() + col * (w + gap), r.getY() + (row == 0 ? ModuleDetail::rowA : ModuleDetail::rowB), w, FillSlider::height };
}

void GridCard::paintFrame (juce::Graphics& g, const juce::String& title, float alpha, int indent) const
{
    const auto box = getLocalBounds().toFloat().reduced ((float) pad);
    style::paintCard (g, box, radius, style::controlColour(), 0.0f);
    g.setFont (st::fonts::semibold (13.7f));
    g.setColour (st::Theme::get().text.withAlpha (alpha));
    g.drawText (title, juce::Rectangle<float> (box.getX() + (float) (inset + 1 + indent), box.getY() + 7.4f, 160.0f, 20.0f), juce::Justification::centredLeft, false);
}

//==============================================================================
juce::Rectangle<float> PairCard::SideRow::cell (int i) const
{
    const auto r = getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight);
    return { r.getX() + r.getWidth() / 3.0f * (float) i, r.getY(), r.getWidth() / 3.0f, r.getHeight() };
}

void PairCard::SideRow::paint (juce::Graphics& g)
{
    static const juce::StringArray names { "Both", "Left", "Right" };
    style::paintLabel (g, "Edit", getLocalBounds().toFloat().withHeight ((float) FillSlider::labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, hover >= 0);
    ChoiceRow::paintBar (g, getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight), names, chosen, hover, colour);
}

void PairCard::SideRow::mouseMove (const juce::MouseEvent& e)
{
    int now = -1;
    for (int i = 0; i < 3; ++i) if (cell (i).contains (e.position)) now = i;
    if (now != hover) { hover = now; repaint(); }
}

void PairCard::SideRow::mouseDown (const juce::MouseEvent& e)
{
    for (int i = 0; i < 3; ++i) if (cell (i).contains (e.position) && onClick) { onClick (i); return; }
}

PairCard::PairCard (StVoxProcessor& p) : GridCard (p)
{
    sides.setMouseCursor (juce::MouseCursor::PointingHandCursor);
    sides.setTooltip ("Both: the two voices share their settings and mirror their pan. Left or Right: each side has its own.");
    sides.onClick = [this] (int i) { choose (i); };
    addAndMakeVisible (sides);
    build();
}

void PairCard::choose (int side)
{
    const int pair = voice / 2, l = pair * 2, r = l + 1;
    const bool isLinked = isOn (proc, ids::pairLink (pair));
    if (side == 0 && ! isLinked)
        // together again: the right voice takes over the left one's settings
        setParams (proc, "Harmony " + juce::String (pair + 1) + " linked",
                   { { ids::pairLink (pair), 1.0f }, { ids::voice (r, "on"), raw (proc, ids::voice (l, "on")) }, { ids::voice (r, "interval"), raw (proc, ids::voice (l, "interval")) },
                     { ids::voice (r, "octave"), raw (proc, ids::voice (l, "octave")) }, { ids::voice (r, "level"), raw (proc, ids::voice (l, "level")) },
                     { ids::voice (r, "pan"), -raw (proc, ids::voice (l, "pan")) }, { ids::voice (r, "formant"), raw (proc, ids::voice (l, "formant")) } });
    if (side > 0 && isLinked) setParams (proc, "Harmony " + juce::String (pair + 1) + " unlinked", { { ids::pairLink (pair), 0.0f } });
    if (onSide) onSide (l + (side == 2 ? 1 : 0));
    update (true);
}

void PairCard::show (int v)
{
    if (v == voice) return;
    voice = v;
    build();
}

void PairCard::build()
{
    static const char* const id[] = { "interval", "octave", "level", "pan", "formant" };
    static const char* const name[] = { "Interval", "Octave", "Level", "Pan", "Formant" };
    static const char* const tip[] = { "Interval above or below the lead, in steps of the scale (semitones in Chromatic)", "Moves the voice a whole octave",
                                       "Level of the voice", "Pan. Linked voices mirror each other.", "Formant: makes the voice smaller or bigger (Mixing only)" };
    for (int i = 0; i < count; ++i)
    {
        auto& s = sliders[(size_t) i];
        s = std::make_unique<FillSlider> (proc, ids::voice (voice, id[i]), name[i], tip[i], style::pairColour (voice / 2));
        if (i == 0) s->text = [this] (float v) { return intervalText (juce::roundToInt (v), proc.getScale(), proc.getScaleMask()); };
        addAndMakeVisible (*s);
    }
    update (true);
}

void PairCard::update (bool force)
{
    const bool l = isOn (proc, ids::pairLink (voice / 2)), o = isOn (proc, ids::voice (voice, "on")), mix = proc.isMixing(), mid = isOn (proc, ids::midiOn);
    if (! force && l == linked && o == on && mix == mixing && mid == midi) return;
    linked = l; on = o; mixing = mix; midi = mid;
    sides.chosen = linked ? 0 : 1 + (voice & 1);
    sides.colour = style::pairColour (voice / 2);
    sides.repaint();
    static const char* const id[] = { "interval", "octave", "level", "pan", "formant" };
    for (int i = 0; i < count; ++i)
    {
        auto& s = *sliders[(size_t) i];
        s.setPartner (linked ? &proc.param (ids::voice (voice ^ 1, id[i])) : nullptr, i == 3);
        const bool usable = ! (i == 4 && ! mixing) && ! (i < 2 && midi);       // MIDI decides the notes
        s.setEnabled (usable);
        s.setAlpha (! usable ? 0.35f : on ? 1.0f : 0.55f);
    }
    resized();
    back.repaint();
}

void PairCard::tick()
{
    update (false);
    // the interval's text follows the key
    if (const int key = (int) proc.getScale() * 4096 + proc.getScaleMask(); key != lastKey) { lastKey = key; sliders[0]->repaint(); }
}

void PairCard::resized()
{
    GridCard::resized();
    for (int i = 0; i < count; ++i) sliders[(size_t) i]->setBounds (cell (i / 2, i % 2));
    sides.setBounds (cell (2, 1));
}

void PairCard::paintBack (juce::Graphics& g) const
{
    paintFrame (g, "Pair " + juce::String (voice / 2 + 1), on ? 1.0f : 0.5f, 14);
    g.setColour (style::pairColour (voice / 2).withAlpha (on ? 1.0f : 0.4f));
    g.fillRoundedRectangle (juce::Rectangle<float> (10.0f, 1.8f).withCentre ({ (float) (pad + inset) + 4.8f, (float) pad + 17.5f }), 0.9f);
}

//==============================================================================
SettingsCard::SettingsCard (StVoxProcessor& p)
    : GridCard (p), lock (p, Lock::harmonies),
      pitch (p, ids::harmRndPitch, "Vary Pitch", "Vary Pitch: small, slow drifts that make the voices sound like different takes"),
      time (p, ids::harmRndTime, "Vary Time", "Vary Time: the voices come in slightly early or late"),
      lowCut (p, ids::harmLowCut, "Low Cut", "Low Cut for the harmonies: keeps them out of the lead's body"),
      highCut (p, ids::harmHighCut, "High Cut", "High Cut for the harmonies: darker voices sit behind the lead"),
      voices (p, ids::harmLevel, "Level", "Level of all harmony voices together"),
      width (p, ids::harmWidth, "Width", "Width: pulls the voices toward the middle"),
      snap (p, ids::harmSnap, "Snap to scale", "Snap to scale: the voices always land on scale notes, also when the lead sings between them"),
      mute (p, ids::mainMute, "Mute lead", "Mutes the lead: only the harmonies and the effects on them play")
{
    for (juce::Component* c : { (juce::Component*) &pitch, (juce::Component*) &time, (juce::Component*) &voices, (juce::Component*) &width,
                                (juce::Component*) &lowCut, (juce::Component*) &highCut, (juce::Component*) &snap, (juce::Component*) &mute }) addAndMakeVisible (c);
    addChildComponent (lock);
}

void SettingsCard::tick (double dt)
{
    lock.refresh();
    shown.setTarget (isMouseOver (true) ? 1.0f : 0.0f);
    if (juce::exactlyEqual (shown.current, shown.target)) return;
    shown.tick (dt, 14.0f);
    lock.setVisible (shown.current > 0.01f);
    lock.setAlpha (shown.current);
}

void SettingsCard::resized()
{
    GridCard::resized();
    FillSlider* const all[] = { &pitch, &time, &lowCut, &highCut, &voices, &width };
    for (int i = 0; i < 6; ++i) all[i]->setBounds (cell (i / 2, i % 2));
    auto top = getLocalBounds().reduced (pad).reduced (inset, 8).removeFromTop (20);
    lock.setBounds (top.getX() + 70, top.getY() + 1, 16, 16);
    mute.setBounds (top.removeFromRight (92));
    top.removeFromRight (10);
    snap.setBounds (top.removeFromRight (114));
}

//==============================================================================
namespace { const juce::Identifier kVoice { "voice" }; }

HarmoniesView::HarmoniesView (StVoxProcessor& p)
    : proc (p), stage (p), voicing (p), card (p), settings (p),
      list ([] (juce::Graphics& g, juce::Rectangle<float> r)
      {
          const auto box = r.reduced ((float) GridCard::pad);
          style::paintCard (g, box, GridCard::radius, {}, 0.0f);
          g.setFont (st::fonts::semibold (13.7f));
          g.setColour (st::Theme::get().text);
          g.drawText ("Pairs", box.withTrimmedLeft (12.0f).withTrimmedTop (7.4f).withHeight (20.0f), juce::Justification::centredLeft, false);
      }),
      midi (p, ids::midiOn, "MIDI", "MIDI: the voices sing the notes you play instead of intervals. Send MIDI to ST Vox from your DAW."),
      hold (p, ids::midiHold, "Hold", "Hold: the last chord keeps singing after you let go"),
      unison (p, ids::midiUnison, "Unison", "Unison: several voices per note, thicker; fewer different notes"),
      voices (p, ids::midiVoices, {}, { "2", "4", "8" }, "Voices per note"),
      spread (p, ids::midiSpread, "Spread", "Spread: how far the unison voices are detuned against each other")
{
    addAndMakeVisible (floor);
    addAndMakeVisible (stage);
    addAndMakeVisible (voicing);
    addAndMakeVisible (list);
    addAndMakeVisible (card);
    addAndMakeVisible (settings);
    for (int i = 0; i < limits::numPairs; ++i)
    {
        lines.push_back (std::make_unique<PairLine> (p, i));
        lines.back()->onSelect = [this, i] { if (card.getVoice() / 2 != i) selectVoice (i * 2); };
        addAndMakeVisible (*lines.back());
    }
    addAndMakeVisible (midi);
    for (juce::Component* c : { (juce::Component*) &hold, (juce::Component*) &unison, (juce::Component*) &voices, (juce::Component*) &spread }) addChildComponent (c);
    stage.onSelect = [this] (int v) { selectVoice (v); };
    card.onSide = [this] (int v) { selectVoice (v); };
    selectVoice (juce::jlimit (0, limits::numVoices - 1, (int) proc.uiState.getProperty (kVoice, 0)));
    update (true);
}

void HarmoniesView::selectVoice (int v)
{
    if (isOn (proc, ids::pairLink (v / 2))) v &= ~1;
    proc.uiState.setProperty (kVoice, v, nullptr);
    card.show (v);
    stage.setSelected (v);
}

void HarmoniesView::shown (bool v) { if (! v) proc.getEngine().soloVoices.store (0); }

void HarmoniesView::update (bool force)
{
    const bool m = isOn (proc, ids::midiOn), u = isOn (proc, ids::midiUnison);
    if (! force && m == midiShown && u == unisonShown) return;
    midiShown = m; unisonShown = u;
    hold.setVisible (m);
    unison.setVisible (m);
    voices.setVisible (m && u);
    spread.setVisible (m && u);
    resized();
}

void HarmoniesView::tick (double dt)
{
    update (false);
    stage.tick (dt);
    voicing.refresh();
    card.tick();
    settings.tick (dt);
    for (int i = 0; i < (int) lines.size(); ++i) lines[(size_t) i]->update (card.getVoice() / 2 == i);
}

void HarmoniesView::resized()
{
    auto all = getLocalBounds();
    // the same heights as in the correction section, so nothing jumps when the section changes
    constexpr int margin = 14, gap = 8;
    auto bottom = all.removeFromBottom (CardRow::height + 4).withTrimmedTop (ModuleCard::pad).withHeight (ModuleCard::height).reduced (margin, 0);
    floor.setBounds (all);
    stage.setBounds (all);

    const auto pairs = bottom.removeFromLeft (220);
    list.setBounds (pairs.expanded (GridCard::pad));
    bottom.removeFromLeft (gap);
    const int each = (bottom.getWidth() - gap) / 2;
    card.setBounds (bottom.removeFromLeft (each).expanded (GridCard::pad));
    settings.setBounds (bottom.removeFromRight (each).expanded (GridCard::pad));
    auto l = pairs.reduced (6, 0).withTrimmedTop (32).withTrimmedBottom (6);
    const int line = l.getHeight() / limits::numPairs;
    for (auto& x : lines) x->setBounds (l.removeFromTop (line));

    voicing.setBounds (juce::Rectangle<int> (230, 27).withCentre ({ all.getCentreX(), 26 }));
    auto row = juce::Rectangle<int> (18, 13, all.getWidth() - 36, 26);
    midi.setBounds (row.removeFromRight (66));
    if (! midiShown) return;
    row.removeFromRight (8);
    hold.setBounds (row.removeFromRight (64));
    auto left = juce::Rectangle<int> (18, 13, 340, 26);
    unison.setBounds (left.removeFromLeft (82));
    left.removeFromLeft (6);
    voices.setBounds (left.removeFromLeft (104).withHeight (FillSlider::barHeight));
    left.removeFromLeft (8);
    spread.setBounds (left.removeFromLeft (110).withHeight (FillSlider::barHeight));
}

} // namespace stvox
