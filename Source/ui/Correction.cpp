#include "Correction.h"

namespace stvox
{

using style::Module;

namespace
{
    /** Edge of a field in a card, as on the sliders. */
    void drawFieldEdge (juce::Graphics& g, juce::Rectangle<float> r, bool over)
    {
        g.setColour (juce::Colours::white.withAlpha (over ? 0.17f : 0.1f));
        g.drawRoundedRectangle (r.reduced (0.35f), 7.25f, 0.7f);
    }

    /** A dark pill lit in warm white: what can be pressed, or is chosen. */
    void drawWarmPill (juce::Graphics& g, juce::Rectangle<float> r, float radius, float strength)
    {
        const auto c = style::controlColour();
        g.setColour (c.interpolatedWith (juce::Colour (0xff17161a), 0.66f).withMultipliedAlpha (strength));
        g.fillRoundedRectangle (r, radius);
        g.setColour (c.withAlpha (0.7f * strength));
        g.drawRoundedRectangle (r.reduced (0.35f), radius - 0.35f, 0.7f);
    }

    /** The glass of a card whose width is changing: both ends from one picture, its middle stretched between them. */
    void drawMovingGlass (juce::Graphics& g, juce::Rectangle<float> box)
    {
        constexpr int wide = 96, end = 32, tall = ModuleCard::height + 2 * ModuleCard::pad;
        const float scale = g.getInternalContext().getPhysicalPixelScaleFactor();
        const auto key = juce::String ("stvox moving card " + juce::String (scale, 3)).hashCode64();
        auto glass = juce::ImageCache::getFromHashCode (key);
        if (glass.isNull())
        {
            glass = juce::Image (juce::Image::ARGB, juce::roundToInt (wide * scale), juce::roundToInt (tall * scale), true);
            juce::Graphics ig (glass);
            ig.addTransform (juce::AffineTransform::scale (scale));
            style::paintCard (ig, juce::Rectangle<float> (wide, tall).reduced ((float) ModuleCard::pad), 13.8f, style::controlColour(), 0.0f);
            juce::ImageCache::addImageToCache (glass, key);
        }
        const auto all = box.expanded ((float) ModuleCard::pad).toNearestInt();
        const int pe = juce::roundToInt (end * scale), pw = glass.getWidth(), ph = glass.getHeight();
        g.setOpacity (1.0f);
        g.drawImage (glass, all.getX(), all.getY(), end, tall, 0, 0, pe, ph);
        g.drawImage (glass, all.getX() + end, all.getY(), all.getWidth() - 2 * end, tall, pe, 0, pw - 2 * pe, ph);
        g.drawImage (glass, all.getRight() - end, all.getY(), end, tall, pw - pe, 0, pe, ph);
    }

    //==============================================================================
    struct TuneDetail : ModuleDetail
    {
        explicit TuneDetail (StVoxProcessor& p) : ModuleDetail (p, Module::tune, 2, 2)
        {
            slider (ids::tuneTolerance, "Tolerance", "Tolerance: notes this close to the scale note are left as sung", 0, 0);
            slider (ids::tuneHumanize, "Humanize", "Humanize: keeps vibrato and drift on held notes while still catching wrong ones", 0, 1);
            slider (ids::tuneShift, "Pitch", "Pitch: transposes the voice in steps of the scale (semitones in Chromatic)", 1, 0);
            slider (ids::tuneFormant, "Formant", "Formant: makes the voice smaller or bigger without changing its pitch", 1, 1);
        }
    };

    //==============================================================================
    struct GateDetail : ModuleDetail
    {
        explicit GateDetail (StVoxProcessor& p) : ModuleDetail (p, Module::gate, 1, 2)
        {
            slider (ids::gateClose, "Closing", "Closing: the gate shuts below this level. Set it a few dB under Opening so word endings aren't chopped.", 0, 0);
            slider (ids::gateHold, "Hold", "Hold: how long the gate stays open after the voice falls below the closing level", 0, 1);
            slider (ids::gateDepth, "Depth", "Depth: how far a closed gate turns the voice down. A few dB sound more natural than silence.", 1, 0);
            slider (ids::gateRelease, "Release", "Release: how gently the gate closes", 1, 1);
        }
    };

    //==============================================================================
    /** Starts, follows and forgets the analysis of the voice. Looks like a slider and fills while it listens. */
    struct AnalyzeBar : juce::Component, juce::SettableTooltipClient
    {
        explicit AnalyzeBar (StVoxProcessor& p) : proc (p)
        {
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
            setTooltip ("Listens to the voice for about ten seconds and works out its EQ. Click again for another singer or microphone; the cross forgets the analysis.");
        }
        juce::Rectangle<float> bar() const { return getLocalBounds().toFloat().removeFromBottom ((float) FillSlider::barHeight); }
        juce::Rectangle<float> cross() const { return bar().removeFromRight (26.0f); }
        void paint (juce::Graphics& g) override
        {
            const auto& t = st::Theme::get();
            const auto& shape = proc.getEngine().shape;
            const bool busy = shape.isAnalysing(), known = shape.hasMeasured(), over = isMouseOver();
            style::paintLabel (g, "Your voice", getLocalBounds().toFloat().withHeight ((float) FillSlider::labelHeight - 2.0f).withTrimmedLeft (1.0f), juce::Justification::centredLeft, over);
            const auto r = bar();
            if (busy || known)
            {
                g.setColour (juce::Colour (0xff0a090c).withAlpha (0.55f));
                g.fillRoundedRectangle (r, 7.6f);
                if (busy)
                {
                    const auto purple = style::moduleColour (Module::shape);
                    const juce::Graphics::ScopedSaveState state (g);
                    juce::Path clip;
                    clip.addRoundedRectangle (r, 7.6f);
                    g.reduceClipRegion (clip);
                    const auto done = r.withWidth (r.getWidth() * shape.progress());
                    g.setColour (purple.withAlpha (0.2f));
                    g.fillRect (done);
                    g.setColour (purple);
                    g.fillRect (done.withTop (r.getBottom() - 1.9f));
                }
                drawFieldEdge (g, r, over);
            }
            else drawWarmPill (g, r, 7.6f, over ? 1.0f : 0.85f);
            g.setFont (st::fonts::semibold (12.5f));
            g.setColour (t.text);
            const auto text = busy ? "Listening  " + juce::String (juce::roundToInt (shape.progress() * 100.0f)) + "%" : juce::String (known ? "Analyzed" : "Analyze");
            if (busy || known) g.drawText (text, r.withTrimmedLeft (9.0f), juce::Justification::centredLeft, false);
            else g.drawText (text, r, juce::Justification::centred, false);
            if (busy || known) st::icons::draw (g, st::icons::Icon::close, juce::Rectangle<float> (9.0f, 9.0f).withCentre (cross().getCentre()), over ? t.text : t.textFaint, 2.2f);
        }
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (! bar().contains (e.position)) return;
            const auto& shape = proc.getEngine().shape;
            if (shape.isAnalysing()) proc.cancelShapeAnalysis();
            else if (shape.hasMeasured() && cross().contains (e.position)) proc.clearShapeAnalysis();
            else proc.startShapeAnalysis();
            repaint();
        }
        StVoxProcessor& proc;
    };

    struct ShapeDetail : ModuleDetail
    {
        explicit ShapeDetail (StVoxProcessor& p) : ModuleDetail (p, Module::shape, 2, 2)
        {
            analyze = &keep (std::make_unique<AnalyzeBar> (p), cell (0, 0));
            keep (std::make_unique<ChoiceBox> (p, ids::shapeTarget, "Target", "Target: the tonal balance Shape brings the voice to"), cell (0, 1));
            slider (ids::shapeTilt, "Tilt", "Tilt: leans the whole balance darker or brighter", 1, 0);
            dynamics = &slider (ids::shapeDynamic, "Dynamics", "Dynamics: holds back resonances and harsh syllables from moment to moment (Mixing only: it needs latency)", 1, 1);
        }
        void refresh() override
        {
            const auto& shape = proc.getEngine().shape;
            const int state = shape.isAnalysing() ? 2 + juce::roundToInt (shape.progress() * 200.0f) : shape.hasMeasured() ? 1 : 0;
            if (state != last) { last = state; analyze->repaint(); }
            if (proc.isMixing() != dynamics->isEnabled()) { dynamics->setEnabled (proc.isMixing()); dynamics->setAlpha (proc.isMixing() ? 1.0f : 0.35f); }
        }
        juce::Component *analyze = nullptr, *dynamics = nullptr;
        int last = -1;
    };

    //==============================================================================
    struct EssDetail : ModuleDetail
    {
        explicit EssDetail (StVoxProcessor& p) : ModuleDetail (p, Module::deEsser, 2, 2)
        {
            choices (ids::essIntensity, "Intensity", { "Soft", "Med", "Hard" }, "How far esses are turned down: Soft up to 8 dB, Medium 14 dB, Hard 22 dB", 0, 0);
            const auto foot = cell (0, 1).withTrimmedTop (FillSlider::labelHeight);
            keep (std::make_unique<TogglePill> (p, ids::essListen, "Listen", "Listen: hear only the band the de-esser works on, to find the esses"), foot.withWidth (74));
            keep (std::make_unique<TogglePill> (p, ids::essLink, "Link", "Link: the two cuts move together and keep their distance"), foot.withTrimmedLeft (74));
            low = &slider (ids::essLow, "Low Cut", "Low Cut: the bottom of the sibilant band. Deeper voices: 4 to 6 kHz, higher ones 6 to 8 kHz.", 1, 0);
            high = &slider (ids::essHigh, "High Cut", "High Cut: the top of the sibilant band", 1, 1);
            lastLow = raw (proc, ids::essLow);
            lastHigh = raw (proc, ids::essHigh);
        }
        void refresh() override
        {
            // linked cuts keep their distance: whichever one is being moved takes the other along
            const float l = raw (proc, ids::essLow), h = raw (proc, ids::essHigh);
            if (isOn (proc, ids::essLink) && (low->isDragging() || high->isDragging()))
            {
                auto follow = [this] (const juce::String& id, float hz)
                {
                    auto& p = proc.param (id);
                    p.beginChangeGesture();
                    p.setValueNotifyingHost (p.convertTo0to1 (hz));
                    p.endChangeGesture();
                };
                if (low->isDragging() && std::abs (l - lastLow) > 0.5f) follow (ids::essHigh, juce::jlimit (3000.0f, 20000.0f, h * l / lastLow));
                else if (high->isDragging() && std::abs (h - lastHigh) > 0.5f) follow (ids::essLow, juce::jlimit (1000.0f, 12000.0f, l * h / lastHigh));
            }
            lastLow = raw (proc, ids::essLow);
            lastHigh = raw (proc, ids::essHigh);
        }
        FillSlider *low = nullptr, *high = nullptr;
        float lastLow = 0.0f, lastHigh = 0.0f;
    };

    //==============================================================================
    /** EQ: the eight bands along the top, the selected one's controls below. */
    struct EqDetail : ModuleDetail
    {
        struct Bands : juce::Component, juce::SettableTooltipClient
        {
            Bands (StVoxProcessor& p, SpectrumDisplay& d) : proc (p), display (d)
            {
                setTooltip ("The eight bands: click to select, click again (or right-click) to switch one on or off");
                setMouseCursor (juce::MouseCursor::PointingHandCursor);
            }
            void paint (juce::Graphics& g) override
            {
                const auto& t = st::Theme::get();
                const float w = (float) getWidth() / (float) eqband::count;
                for (int b = 0; b < eqband::count; ++b)
                {
                    const auto r = juce::Rectangle<float> (17.0f, 17.0f).withCentre ({ w * ((float) b + 0.5f), (float) getHeight() * 0.5f });
                    const bool on = isOn (proc, ids::eq (b, "on")), sel = display.getSelectedBand() == b;
                    if (sel) drawWarmPill (g, r.expanded (0.5f), 9.0f, on ? 1.0f : 0.45f);
                    g.setColour (on ? (sel ? t.text : t.textDim) : t.textFaint.withAlpha (0.65f));
                    g.setFont (st::fonts::semibold (11.2f));
                    g.drawText (juce::String (b + 1), r, juce::Justification::centred, false);
                }
            }
            void mouseDown (const juce::MouseEvent& e) override
            {
                const int b = juce::jlimit (0, (int) eqband::count - 1, (int) (e.position.x / ((float) getWidth() / (float) eqband::count)));
                if (e.mods.isPopupMenu() || display.getSelectedBand() == b)
                    setParams (proc, "EQ " + eqband::name (b), { { ids::eq (b, "on"), isOn (proc, ids::eq (b, "on")) ? 0.0f : 1.0f } });
                display.selectBand (b);
                repaint();
            }
            StVoxProcessor& proc;
            SpectrumDisplay& display;
        };

        EqDetail (StVoxProcessor& p, SpectrumDisplay& d) : ModuleDetail (p, Module::eq, 2, 2), bands (p, d), display (d)
        {
            bands.setBounds (-4, titleRow, 176, 20);
            bands.setBufferedToImage (true);
            addAndMakeVisible (bands);
            slider (ids::eqOutput, "Output", "Output level of the EQ", 1, 1);
            build (d.getSelectedBand());
        }
        void build (int b)
        {
            band = b;
            freq.reset(); gain.reset(); q.reset(); slope.reset();
            auto make = [&] (std::unique_ptr<FillSlider>& s, const char* id, const char* name, const juce::String& tip, int col, int row)
            {
                s = std::make_unique<FillSlider> (proc, ids::eq (b, id), name, tip);
                s->setBounds (cell (col, row));
                s->setBufferedToImage (true);
                addAndMakeVisible (*s);
            };
            make (freq, "freq", "Frequency", eqband::name (b) + ": frequency", 0, 0);
            if (eqband::isCut (b))
            {
                slope = std::make_unique<ChoiceBox> (proc, ids::eq (b, "slope"), "Slope", "How steep the cut is, per octave");
                slope->setBounds (cell (0, 1));
                slope->setBufferedToImage (true);
                addAndMakeVisible (*slope);
            }
            else
            {
                make (gain, "gain", "Gain", eqband::name (b) + ": gain (before Gain Scale)", 0, 1);
                make (q, "q", "Width", eqband::name (b) + ": Q. Higher is narrower.", 1, 0);
            }
        }
        void refresh() override
        {
            if (display.getSelectedBand() != band) build (display.getSelectedBand());
            int state = band;
            for (int b = 0; b < eqband::count; ++b) state = state * 2 + (isOn (proc, ids::eq (b, "on")) ? 1 : 0);
            if (state != lastState) { lastState = state; bands.repaint(); }
        }
        Bands bands;
        SpectrumDisplay& display;
        std::unique_ptr<FillSlider> freq, gain, q;
        std::unique_ptr<ChoiceBox> slope;
        int band = -1, lastState = -1;
    };

    //==============================================================================
    struct CompDetail : ModuleDetail
    {
        explicit CompDetail (StVoxProcessor& p) : ModuleDetail (p, Module::compressor, 2, 4)
        {
            choices (ids::compType, "Type", { "Opto", "FET", "Multi" }, "Opto: smooth, with a release that follows the phrase. FET: fast, brings every syllable forward. Multi: three bands, dense and even.", 0, 0);
            character[0] = &choices (ids::optoMode, "Mode", { "Comp", "Limit" }, "Comp evens out, Limit holds peaks down harder", 0, 1);
            character[1] = &choices (ids::fetRatio, "Ratio", { "4:1", "6:1", "10:1" }, "Ratio: higher is firmer", 0, 1);
            character[2] = &keep (std::make_unique<ChoiceBox> (p, ids::multiPreset, "Balance", "Dense: thick and loud. Balanced: even. Mid Focus: keeps the words forward."), cell (0, 1));
            slider (ids::compMix, "Mix", "Mix: blends the uncompressed voice back in (parallel compression)", 1, 0);
            static const juce::String outs[] = { ids::optoOutput, ids::fetOutput, ids::multiOutput };
            for (int i = 0; i < 3; ++i) output[(size_t) i] = &slider (outs[i], "Output", "Output level of this compressor type", 1, 1);
            slider (ids::compAttack, "Attack", "Attack: how fast the compressor reacts. 50 % is the type's own character.", 2, 0).text = [this] (float v) { return time (v, true); };
            slider (ids::compRelease, "Release", "Release: how fast it lets go. 50 % is the type's own character.", 2, 1).text = [this] (float v) { return time (v, false); };
            lowCut = &slider (ids::compListenCut, "Ignore Below", "Ignore Below: the compressor doesn't react to what is below this, so plosives and rumble can't pump it (Opto and FET)", 3, 0);
            slider (ids::compTube, "Tube", "Tube: drives a tube stage behind the compressor for warmth", 3, 1);
            refresh();
        }
        /** The time the setting stands for in the chosen type. */
        juce::String time (float percent, bool attack) const
        {
            Compressor::Params p;
            p.type = (CompType) choice (proc, ids::compType);
            p.limit = choice (proc, ids::optoMode) == 1;
            (attack ? p.attack : p.release) = percent * 0.01f;
            const float ms = attack ? Compressor::attackMs (p) : Compressor::releaseMs (p);
            return ms >= 1000.0f ? juce::String (ms * 0.001f, 1) + " s" : (ms < 10.0f ? juce::String (ms, 1) : juce::String (juce::roundToInt (ms))) + " ms";
        }
        void refresh() override
        {
            const int now = choice (proc, ids::compType) * 2 + choice (proc, ids::optoMode);
            if (now == shown) return;
            shown = now;
            for (int i = 0; i < 3; ++i) { character[(size_t) i]->setVisible (now / 2 == i); output[(size_t) i]->setVisible (now / 2 == i); }
            const bool single = now / 2 != (int) CompType::multi;
            lowCut->setEnabled (single);
            lowCut->setAlpha (single ? 1.0f : 0.35f);
            for (auto& c : owned) c->repaint();
        }
        std::array<juce::Component*, 3> character {}, output {};
        juce::Component* lowCut = nullptr;
        int shown = -1;
    };

    //==============================================================================
    struct SatDetail : ModuleDetail
    {
        explicit SatDetail (StVoxProcessor& p) : ModuleDetail (p, Module::saturation, 2, 2)
        {
            choices (ids::satType, "Type", { "Tape", "Tube", "Digital" }, "Tape: round and soft. Tube: warm, even harmonics. Digital: hard and edgy.", 0, 0);
            slider (ids::satDrive, "Drive", "Drive: how hard the stage is pushed. The loudness stays the same.", 0, 1);
            slider (ids::satLowCut, "Low Cut", "Low Cut: everything below stays clean", 1, 0);
            slider (ids::satOutput, "Output", "Output level of the saturator", 1, 1);
        }
    };

    std::unique_ptr<ModuleDetail> makeDetail (StVoxProcessor& p, Module m, SpectrumDisplay* eq)
    {
        switch (m)
        {
            case Module::tune:       return std::make_unique<TuneDetail> (p);
            case Module::gate:       return std::make_unique<GateDetail> (p);
            case Module::shape:      return std::make_unique<ShapeDetail> (p);
            case Module::deEsser:    return std::make_unique<EssDetail> (p);
            case Module::eq:         return std::make_unique<EqDetail> (p, *eq);
            case Module::compressor: return std::make_unique<CompDetail> (p);
            case Module::saturation: return std::make_unique<SatDetail> (p);
            case Module::count:
            default:                 return {};
        }
    }

    juce::String switchId (Module m)
    {
        switch (m)
        {
            case Module::tune:       return ids::tuneOn;
            case Module::gate:       return ids::gateOn;
            case Module::shape:      return ids::shapeOn;
            case Module::deEsser:    return ids::essOn;
            case Module::eq:         return ids::eqOn;
            case Module::compressor: return ids::compOn;
            case Module::saturation:
            case Module::count:
            default:                 return ids::satOn;
        }
    }

    /** Puts every setting of a module back to its default, except its switch. */
    void resetModule (StVoxProcessor& p, Module m)
    {
        static const char* const groups[] = { "tune", "gate", "shape", "deesser", "eq", "compressor", "saturation" };
        p.undoManager.beginNewTransaction ("Reset " + juce::String (style::moduleName (m)));
        for (auto* group : p.getParameterTree().getSubgroups (true))
        {
            if (group->getID() != groups[(size_t) m]) continue;
            for (auto* prm : group->getParameters (true))
            {
                if (juce::exactlyEqual (prm->getValue(), prm->getDefaultValue()) || prm == &p.param (switchId (m))) continue;
                prm->beginChangeGesture();
                prm->setValueNotifyingHost (prm->getDefaultValue());
                prm->endChangeGesture();
            }
        }
    }
}

//==============================================================================
ModuleCard::ModuleCard (StVoxProcessor& p, Module m, SpectrumDisplay* eq)
    : face (*this), inside (*this), proc (p), module (m), power (p, switchId (m), {}, "Switches " + juce::String (style::moduleName (m)) + " on or off"), mini (p, m), detail (makeDetail (p, m, eq))
{
    struct Hero { juce::String id; const char *label, *tip; };
    std::vector<Hero> list;
    const char* const compression = "Compression: more control. The level is made up as you turn it up.";
    switch (m)
    {
        case Module::tune:       list = { { ids::tuneSpeed, "Attack", "Attack: how fast notes are pulled in. Low is gentle and natural, 100 % is the hard, instant effect, 0 leaves the pitch alone." } }; break;
        case Module::gate:       list = { { ids::gateOpen, "Opening", "Opening: the gate opens when the voice rises above this level. All the way down switches it off." } }; break;
        case Module::shape:      list = { { ids::shapeAmount, "Amount", "Amount: how much of the correction to the target balance is applied" } }; break;
        case Module::deEsser:    list = { { ids::essAmount, "Amount", "Amount: how easily a sound counts as an ess. It works the same on quiet and loud lines." } }; break;
        case Module::eq:         list = { { ids::eqScale, "Gain Scale", "Gain Scale: turns every gain of the EQ up or down together" } }; break;
        case Module::compressor: list = { { ids::optoAmount, "Compression", compression }, { ids::fetAmount, "Compression", compression }, { ids::multiAmount, "Compression", compression } }; break;
        case Module::saturation: list = { { ids::satMix, "Mix", "Mix: how much saturated signal is blended in" } }; break;
        case Module::count:
        default: break;
    }
    // what stands still is drawn once
    face.setInterceptsMouseClicks (false, false);
    for (auto* c : std::initializer_list<juce::Component*> { &face, &mini, &power, &more }) c->setBufferedToImage (true);
    StillImage::keep (plate);
    plate.setInterceptsMouseClicks (false, true);
    addAndMakeVisible (plate);
    addAndMakeVisible (mini);
    plate.addAndMakeVisible (face);
    for (auto& h : list)
    {
        heroes.push_back (std::make_unique<FillSlider> (p, h.id, h.label, h.tip));
        heroes.back()->setBufferedToImage (true);
        plate.addChildComponent (*heroes.back());
    }
    heroes.front()->setVisible (true);
    plate.addAndMakeVisible (power);
    plate.addAndMakeVisible (clip);
    detail->setBufferedToImage (true);          // fades as one picture
    clip.addAndMakeVisible (*detail);
    clip.setVisible (false);
    if (detail->hasMore())
    {
        more.open = (bool) proc.uiState.getProperty (moreKey(), false);
        depth.snap (more.open ? 1.0f : 0.0f);
        more.setMouseCursor (juce::MouseCursor::PointingHandCursor);
        more.setTooltip ("Shows or hides the settings that are rarely needed");
        more.onClick = [this]
        {
            more.open = ! more.open;
            depth.setTarget (more.open ? 1.0f : 0.0f);
            proc.uiState.setProperty (moreKey(), more.open, nullptr);
            more.repaint();
        };
        clip.addAndMakeVisible (more);
    }
    if (m != Module::tune) setTooltip ("Drag to change the order of the modules. Right-click for more.");
    addMouseListener (&inside, true);
}

ModuleCard::~ModuleCard() { removeMouseListener (&inside); }

float ModuleCard::openWidth() const noexcept
{
    const float few = (float) ModuleDetail::widthOf (detail->basic), many = (float) ModuleDetail::widthOf (detail->all);
    return (float) closedWidth + few + (many - few) * smoothstep (depth.current);
}

float ModuleCard::wantedWidth() const noexcept
{
    return (float) (closedWidth + ModuleDetail::widthOf (depth.target > 0.5f ? detail->all : detail->basic));
}

void ModuleCard::setOpenness (float o)
{
    const bool same = juce::exactlyEqual (o, openness);
    openness = o;
    const float a = smoothstep ((o - 0.3f) / 0.6f);
    clip.setVisible (a > 0.01f);
    detail->setAlpha (a * (lit ? 1.0f : 0.5f));
    more.setAlpha (a);
    const bool moves = (o > 0.0f && o < 1.0f) || ! juce::exactlyEqual (depth.current, depth.target);
    if (! same || moves != widening) face.repaint();
    widening = moves;
}

bool ModuleCard::tick (double dt, bool onScreen)
{
    bool moving = false;
    if (! juce::exactlyEqual (depth.current, depth.target)) { depth.tick (dt, 12.0f); moving = true; }
    if (! onScreen) return moving;
    if (clip.isVisible()) detail->refresh();
    if (heroes.size() > 1)
    {
        const int type = choice (proc, ids::compType);
        for (int i = 0; i < (int) heroes.size(); ++i) heroes[(size_t) i]->setVisible (i == type);
    }
    const bool on = isOn (proc, switchId (module)) && isOn (proc, ids::correctionOn);
    if (on != lit)
    {
        lit = on;
        for (auto& h : heroes) h->setAlpha (on ? 1.0f : 0.5f);
        setOpenness (openness);
        face.repaint();
    }
    mini.tick (dt, lit);
    return moving;
}

void ModuleCard::resized()
{
    plate.setBounds (getLocalBounds());
    face.setBounds (getLocalBounds());
    const auto r = getBox().toNearestInt();
    power.setBounds (r.getX() + closedWidth - inset - 29, r.getY() + 8, 31, 20);
    mini.setBounds (r.getX() + inset, r.getY() + 34, closedWidth - 2 * inset, 84);
    for (auto& h : heroes) h->setBounds (r.getX() + inset, r.getY() + ModuleDetail::rowB, closedWidth - 2 * inset, FillSlider::height);
    clip.setBounds (r.withTrimmedLeft (closedWidth).withTrimmedRight (2));
    detail->setBounds (ModuleDetail::gap - inset, 0, ModuleDetail::widthOf (detail->all), r.getHeight());
    more.setBounds (clip.getWidth() - 60, 6, 52, 22);
}

void ModuleCard::MoreButton::paint (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    auto r = getLocalBounds().toFloat();
    const auto colour = isMouseOver() ? t.text : t.textFaint.brighter (0.15f);
    st::icons::draw (g, open ? st::icons::Icon::chevronLeft : st::icons::Icon::chevronRight, r.removeFromRight (14.0f).withSizeKeepingCentre (9.0f, 9.0f), colour, 2.4f);
    g.setFont (st::fonts::semibold (11.2f));
    g.setColour (colour);
    g.drawText (open ? "Less" : "More", r, juce::Justification::centredRight, false);
}

void ModuleCard::paintFace (juce::Graphics& g) const
{
    const auto& t = st::Theme::get();
    const auto r = getBox();
    const float outline = juce::jmax (openness, lifted ? 0.8f : hover ? 0.22f : 0.0f);
    if (widening)
    {
        drawMovingGlass (g, r);
        g.setColour (style::controlColour().withAlpha (0.55f * outline));           // as paintCard outlines a card
        g.drawRoundedRectangle (r.reduced (0.4f), 13.4f, 0.85f);
    }
    else style::paintCard (g, r, 13.8f, style::controlColour(), outline);
    g.setFont (st::fonts::semibold (13.7f));
    g.setColour (lit ? (openness > 0.5f || hover ? t.text : t.text.withAlpha (0.88f)) : t.textFaint);
    g.drawText (style::moduleName (module), juce::Rectangle<float> (r.getX() + (float) inset + 1.0f, r.getY() + 8.0f, (float) closedWidth - 50.0f, 20.0f), juce::Justification::centredLeft, false);
    if (module != Module::tune && (hover || lifted))
    {
        // a grip: this card can be moved
        g.setColour (juce::Colours::white.withAlpha (lifted ? 0.5f : 0.24f));
        for (int i = -2; i <= 2; ++i) g.fillEllipse (r.getX() + 0.5f * (float) closedWidth + (float) i * 5.0f - 1.0f, r.getY() + 3.5f, 2.0f, 2.0f);
    }
}

void ModuleCard::mouseDown (const juce::MouseEvent& e)
{
    pressed = false;
    if (isBackground (e))
    {
        if (e.mods.isPopupMenu()) { if (onMenu) onMenu(); return; }
        pressed = true;                  // opens when let go, unless it is being moved
    }
    // a control opens its card right away, except the switch
    else if (e.eventComponent != &power && onSelect) onSelect();
}

void ModuleCard::mouseDrag (const juce::MouseEvent& e)
{
    if (! pressed || module == Module::tune) return;
    const float x = e.getEventRelativeTo (getParentComponent()).position.x;
    if (! lifted)
    {
        if (std::abs (e.getDistanceFromDragStartX()) < 6) return;
        if (onLift) onLift (x - (float) e.getDistanceFromDragStartX());
    }
    if (onDrag) onDrag (x);
}

void ModuleCard::mouseUp (const juce::MouseEvent& e)
{
    if (! pressed) return;
    pressed = false;
    if (lifted) { if (onDrop) onDrop(); }
    else if (getBox().contains (e.getEventRelativeTo (this).position) && onSelect) onSelect();
}

void ModuleCard::mouseEnter (const juce::MouseEvent&) { if (! hover) { hover = true; face.repaint(); } }
void ModuleCard::mouseExit (const juce::MouseEvent&)
{
    const bool still = isMouseOver (true);
    if (hover && ! still) { hover = false; face.repaint(); }
}

//==============================================================================
CardRow::CardRow (StVoxProcessor& p, SpectrumDisplay& eq) : proc (p), order (p.getModuleOrder())
{
    for (int i = 0; i < numCards; ++i)
    {
        const auto m = (Module) i;
        cards[(size_t) i] = std::make_unique<ModuleCard> (p, m, &eq);
        auto& c = *cards[(size_t) i];
        c.onSelect = [this, m] { if (onSelect) onSelect (m); };
        c.onMenu = [this, m] { showMenu (m); };
        c.onLift = [this, m] (float x) { lift (m, x); };
        c.onDrag = [this] (float x) { drag (x); };
        c.onDrop = [this] { drop(); };
        addAndMakeVisible (c);
    }
}

void CardRow::open (Module m, bool animate)
{
    selected = m;
    for (int i = 0; i < numCards; ++i)
    {
        opened[(size_t) i].setTarget (i == (int) m ? 1.0f : 0.0f);
        if (! animate) opened[(size_t) i].snap (opened[(size_t) i].target);
    }
    scroll.setTarget (wantedScroll());
    if (! animate) layoutCards (true);
}

float CardRow::widthOf (Module m) const
{
    return (float) ModuleCard::closedWidth + (cards[(size_t) m]->openWidth() - (float) ModuleCard::closedWidth) * opened[(size_t) m].current;
}

std::array<float, (int) Module::count> CardRow::places (const ModuleOrder& o) const
{
    std::array<float, numCards> x {};
    float pos = margin;
    for (int i = 0; i < numCards; ++i)
    {
        const auto m = at (i, o);
        x[(size_t) m] = pos;
        pos += widthOf (m) + gap;
    }
    return x;
}

/** Centres the open card as far as the ends of the row allow, in the layout it will have when everything has settled. */
float CardRow::wantedScroll() const
{
    float x = margin, middle = 0.0f;
    for (int i = 0; i < numCards; ++i)
    {
        const auto m = at (i, order);
        const float w = m == selected ? cards[(size_t) m]->wantedWidth() : (float) ModuleCard::closedWidth;
        if (m == selected) middle = x + 0.5f * w;
        x += w + gap;
    }
    const float whole = x - gap + margin;
    return juce::jlimit (0.0f, juce::jmax (0.0f, whole - (float) getWidth()), middle - 0.5f * (float) getWidth());
}

void CardRow::layoutCards (bool snapScroll)
{
    if (getWidth() == 0) return;
    if (snapScroll) scroll.snap (wantedScroll());
    total = 2.0f * margin - gap;
    for (int i = 0; i < numCards; ++i) total += widthOf ((Module) i) + gap;
    const auto x = places (order);
    const float shift = juce::jlimit (0.0f, limit(), scroll.current);
    for (int i = 0; i < numCards; ++i)
    {
        const float left = (Module) i == lifted ? liftX : x[(size_t) i] + glide[(size_t) i].current - shift;
        const int x0 = juce::roundToInt (left), x1 = juce::roundToInt (left + widthOf ((Module) i));
        cards[(size_t) i]->setBounds (juce::Rectangle<int> (x0, ModuleCard::pad, x1 - x0, ModuleCard::height).expanded (ModuleCard::pad));
        cards[(size_t) i]->setOpenness (opened[(size_t) i].current);
    }
    repaint();
}

/** Takes on an order. The cards slide to their new places. */
void CardRow::arrange (const ModuleOrder& o, bool animate)
{
    const auto before = places (order), after = places (o);
    order = o;
    for (int i = 0; i < numCards; ++i)
    {
        auto& g = glide[(size_t) i];
        if (animate) { g.current += before[(size_t) i] - after[(size_t) i]; g.setTarget (0.0f); }
        else g.snap (0.0f);
    }
}

void CardRow::lift (Module m, float x)
{
    lifted = m;
    auto& card = *cards[(size_t) m];
    liftX = (float) (card.getX() + ModuleCard::pad);
    liftGrab = x - liftX;
    card.setLifted (true);
    card.toFront (false);
}

void CardRow::drag (float x)
{
    if (lifted == Module::count) return;
    pointer = x;
    liftX = x - liftGrab;
    // the place whose spot is nearest to where the card is held
    const float held = liftX + juce::jlimit (0.0f, limit(), scroll.current);
    int best = order.placeOf (lifted);
    float nearest = 1.0e9f;
    for (int place = 0; place < ModuleOrder::movable; ++place)
    {
        auto o = order;
        o.move (lifted, place);
        if (const float d = std::abs (places (o)[(size_t) lifted] - held); d < nearest) { nearest = d; best = place; }
    }
    if (best != order.placeOf (lifted))
    {
        auto o = order;
        o.move (lifted, best);
        arrange (o, true);
    }
    layoutCards (false);
}

void CardRow::drop()
{
    if (lifted == Module::count) return;
    auto& card = *cards[(size_t) lifted];
    card.setLifted (false);
    glide[(size_t) lifted].current = liftX + juce::jlimit (0.0f, limit(), scroll.current) - places (order)[(size_t) lifted];
    glide[(size_t) lifted].setTarget (0.0f);
    lifted = Module::count;
    proc.setModuleOrder (order);
    layoutCards (false);
}

void CardRow::showMenu (Module m)
{
    juce::PopupMenu menu;
    const int place = order.placeOf (m);
    if (m != Module::tune)
    {
        menu.addItem (1, "Move Left", place > 0);
        menu.addItem (2, "Move Right", place < ModuleOrder::movable - 1);
        menu.addItem (3, "Restore the Factory Order", order.toNumber() != 0);
        menu.addSeparator();
    }
    menu.addItem (4, "Reset " + juce::String (style::moduleName (m)));
    st::showMenu (menu, cards[(size_t) m].get(), [safe = juce::Component::SafePointer<CardRow> (this), m, place] (int r)
    {
        if (safe == nullptr || r == 0) return;
        if (r == 4) { resetModule (safe->proc, m); return; }
        auto o = r == 3 ? ModuleOrder() : safe->proc.getModuleOrder();
        if (r < 3) o.move (m, place + (r == 1 ? -1 : 1));
        safe->proc.setModuleOrder (o);
    }, true);
}

void CardRow::tick (double dt)
{
    const bool holding = juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown();
    const bool moves = lifted != Module::count;
    if (! moves)
        if (const auto now = proc.getModuleOrder(); now.toNumber() != order.toNumber()) { arrange (now, placed); layoutCards (false); }

    // the row waits until a control that opened a card is let go, so nothing slides away under the pointer
    bool moving = false;
    for (int i = 0; i < numCards; ++i)
    {
        const auto& c = cards[(size_t) i];
        moving = c->tick (dt, c->getRight() > 0 && c->getX() < getWidth()) || moving;
    }
    if (moving) scroll.setTarget (wantedScroll());
    if (! holding || dragging || moves || ! placed)
    {
        if (moves)
        {
            // near an edge the row moves along
            const float push = pointer < 50.0f ? pointer - 50.0f : pointer > (float) getWidth() - 50.0f ? pointer - (float) getWidth() + 50.0f : 0.0f;
            if (! juce::exactlyEqual (push, 0.0f) && limit() > 0.0f)
            {
                scroll.snap (juce::jlimit (0.0f, limit(), scroll.current + juce::jlimit (-60.0f, 60.0f, push) * 12.0f * (float) dt));
                drag (pointer);
            }
        }
        else for (auto& o : opened) if (! juce::exactlyEqual (o.current, o.target)) { o.tick (dt, 13.0f); if (std::abs (o.current - o.target) < 0.001f) o.snap (o.target); moving = true; }
        for (auto& g : glide) if (! juce::exactlyEqual (g.current, g.target)) { g.tick (dt, 14.0f); if (std::abs (g.current) < 0.3f) g.snap (0.0f); moving = true; }
        if (! juce::exactlyEqual (scroll.current, scroll.target)) { scroll.tick (dt, dragging ? 40.0f : 13.0f); if (std::abs (scroll.current - scroll.target) < 0.2f) scroll.snap (scroll.target); moving = true; }
        placed = true;
    }
    if (moving) layoutCards (false);
}

juce::Rectangle<float> CardRow::barThumb() const
{
    const auto tr = barTrack();
    if (limit() <= 0.0f) return tr;
    const float w = juce::jmax (60.0f, tr.getWidth() * (float) getWidth() / total);
    return tr.withWidth (w).translated ((tr.getWidth() - w) * juce::jlimit (0.0f, 1.0f, scroll.current / limit()), 0.0f);
}

void CardRow::paintOverChildren (juce::Graphics& g)
{
    const auto& t = st::Theme::get();
    const float now = juce::jlimit (0.0f, limit(), scroll.current);
    auto edge = [&] (bool left, float amount)
    {
        if (amount <= 0.01f) return;
        constexpr float w = 20.0f;
        const float x = left ? 0.0f : (float) getWidth() - w;
        g.setGradientFill (juce::ColourGradient (t.bg0.withAlpha (0.85f * amount), left ? 0.0f : (float) getWidth(), 0.0f, t.bg0.withAlpha (0.0f), left ? w : x, 0.0f, false));
        g.fillRect (x, 0.0f, w, (float) getHeight() - 9.0f);
    };
    edge (true, juce::jlimit (0.0f, 1.0f, now / 20.0f));
    edge (false, juce::jlimit (0.0f, 1.0f, (limit() - now) / 20.0f));
    if (limit() <= 0.0f) return;
    g.setColour (juce::Colours::white.withAlpha (0.06f));
    g.fillRoundedRectangle (barTrack(), 1.4f);
    g.setColour (juce::Colours::white.withAlpha (dragging ? 0.5f : barHover ? 0.4f : 0.28f));
    g.fillRoundedRectangle (barThumb(), 1.4f);
}

void CardRow::mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails& w)
{
    const float d = std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY;
    scroll.setTarget (juce::jlimit (0.0f, limit(), scroll.target - d * 600.0f));
}

void CardRow::mouseMove (const juce::MouseEvent& e)
{
    const bool over = barTrack().expanded (0.0f, 5.0f).contains (e.position);
    if (over != barHover) { barHover = over; repaint(); }
}

void CardRow::mouseDown (const juce::MouseEvent& e)
{
    if (! barTrack().expanded (0.0f, 5.0f).contains (e.position)) return;
    dragging = true;
    const auto thumb = barThumb();
    grab = thumb.contains (e.position.withY (thumb.getCentreY())) ? e.position.x - thumb.getX() : thumb.getWidth() * 0.5f;
    mouseDrag (e);
}

void CardRow::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging) return;
    const float room = barTrack().getWidth() - barThumb().getWidth();
    if (room > 0.0f) scroll.setTarget (juce::jlimit (0.0f, 1.0f, (e.position.x - grab - barTrack().getX()) / room) * limit());
    repaint();
}

//==============================================================================
namespace { const juce::Identifier kModule { "module" }; }

CorrectionView::CorrectionView (StVoxProcessor& p)
    : proc (p), pitch (p), gate (p, Module::gate), ess (p, Module::deEsser), comp (p, Module::compressor), shape (p, Module::shape), eq (p, Module::eq), sat (p, Module::saturation),
      displays { &pitch, &gate, &shape, &ess, &eq, &comp, &sat }, row (p, eq)
{
    selected = (Module) juce::jlimit (0, (int) Module::count - 1, (int) proc.uiState.getProperty (kModule, 0));
    for (auto* d : displays) addChildComponent (d);
    addAndMakeVisible (row);
    row.onSelect = [this] (Module m) { select (m); };
    row.open (selected, false);
    displays[(size_t) selected]->setVisible (true);
    fade.snap (1.0f);
}

void CorrectionView::shown (bool v)
{
    visible = v;
    displays[(size_t) selected]->shown (v);
}

void CorrectionView::select (Module m, bool animate)
{
    if (m != selected)
    {
        displays[(size_t) selected]->setVisible (false);
        if (visible) displays[(size_t) selected]->shown (false);
        selected = m;
        proc.uiState.setProperty (kModule, (int) m, nullptr);
        displays[(size_t) selected]->setVisible (true);
        if (visible) displays[(size_t) selected]->shown (true);
        fade.snap (animate ? 0.0f : 1.0f);
        fade.setTarget (1.0f);
        row.open (m, animate);
    }
}

void CorrectionView::tick (double dt)
{
    displays[(size_t) selected]->tick (dt);
    if (fade.current < 1.0f)
    {
        fade.tick (dt, 16.0f);
        if (fade.current > 0.98f) fade.snap (1.0f);
        repaint (screen);
    }
    row.tick (dt);
}

void CorrectionView::resized()
{
    auto r = getLocalBounds();
    row.setBounds (r.removeFromBottom (CardRow::height + 4).withTrimmedBottom (4));
    screen = r;
    for (auto* d : displays)
    {
        d->setBounds (screen);
        d->setFloor ((float) screen.getHeight() - 10.0f);
    }
}

/** A display that has just been opened comes out of the dark (a veil costs far less than a transparent display). */
void CorrectionView::paintOverChildren (juce::Graphics& g)
{
    if (fade.current >= 1.0f) return;
    g.setColour (juce::Colour (0xff131216).withAlpha (1.0f - fade.current));
    g.fillRect (screen);
}

} // namespace stvox
