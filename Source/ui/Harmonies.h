#pragma once
#include "Correction.h"
#include "Effects.h"

namespace stvox
{

/** The stage: the lead in the middle, the eight voices beside it as strings of a few nested threads that swing while they
    sound. Left-right is pan, the length of a string its level, which the arc round its head repeats. The head says what
    the voice sings. Only the strips of what moved are painted again; what stands still behind them is in paintFloor. */
class HarmonyStage : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit HarmonyStage (StVoxProcessor&);
    ~HarmonyStage() override { letGo(); }
    void tick (double dt);

    /** The voice the card below shows. */
    std::function<void (int voice)> onSelect;
    void setSelected (int voice) { selected = voice; }

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { if (dragged < 0) setHover (-1); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** What never moves behind the stage: the graphite, the rings around the lead and the floor. */
    static void paintFloor (juce::Graphics&, juce::Rectangle<float>);
    /** Where the voices can stand, and the line their strings are tied to. */
    static juce::Rectangle<float> fieldOf (juce::Rectangle<float> stage) { return stage.withTrimmedTop (62.0f).withTrimmedBottom (64.0f).reduced (64.0f, 0.0f); }
    static float groundOf (juce::Rectangle<float> stage) { return stage.getBottom() - 18.0f; }

private:
    StVoxProcessor& proc;
    static constexpr int lead = 100;
    int hover = -1, dragged = -1, selected = 0;
    void setHover (int item);
    bool moved = false;
    juce::Point<float> from;                                     // the head when the drag began
    st::PointerTrail trail;
    st::WheelTurn wheelTurn;
    int wheelItem = -1;
    st::ValueEntry entry;                                        // the level of the lead
    struct Edit { std::unique_ptr<juce::ParameterAttachment> pan, level; };
    std::array<Edit, 2> edits;                                   // the voice and its linked partner
    void letGo();
    bool placed = false;
    double time = 0.0;

    /** What a voice (or the lead) looks like in this frame; it is painted again only when that changes. */
    struct Look
    {
        juce::Point<float> at;               // the head: glides to its place
        float level = 0.0f, arc = 0.0f, on = 0.0f, chosen = 0.0f, over = 0.0f, alpha = 1.0f;
        juce::String text;
        bool operator== (const Look& o) const
        {
            return at == o.at && juce::exactlyEqual (level, o.level) && juce::exactlyEqual (arc, o.arc) && juce::exactlyEqual (on, o.on) && juce::exactlyEqual (chosen, o.chosen)
                && juce::exactlyEqual (over, o.over) && juce::exactlyEqual (alpha, o.alpha) && text == o.text;
        }
    };
    struct Item
    {
        Look look;
        Ballistics meter;
        st::Animated level, on, chosen, over, alpha;
        float note = 0.0f;
        /** Takes over place, level setting and text, eases the rest towards its targets. True = paint it again. */
        bool update (double dt, bool jump, juce::Point<float> at, float arc, const juce::String& text);
    };
    std::array<Item, limits::numVoices> voices;
    Item main;

    /** A line of text on a small dark pill that fades in and out. */
    struct Tag
    {
        juce::String text;
        juce::Rectangle<float> box;
        st::Animated alpha;
        juce::String measured;                    // the text of `width`: measuring one on every frame costs more than all else here
        float width = 0.0f;
        float widthOf (const juce::String& now, const juce::Font& font)
        {
            if (now != measured) { measured = now; width = st::fonts::stringWidth (font, now); }
            return width;
        }
    };
    Tag hint, message;
    juce::Rectangle<int> strip (const Look&, bool isLead) const;
    void show (Tag&, const juce::String& text, juce::Rectangle<float> box, double dt);
    void paintTag (juce::Graphics&, const Tag&, const juce::Font&, juce::Colour) const;
    juce::String hintText (int item) const;
    juce::String messageText() const;

    std::array<juce::Image, limits::numPairs + 1> glows;         // soft light along a string: the pairs, then the lead
    void paintGlow (juce::Graphics&, int which, juce::Point<float> head, float alpha) const;

    juce::Rectangle<float> field() const { return fieldOf (getLocalBounds().toFloat()); }
    float ground() const { return groundOf (getLocalBounds().toFloat()); }
    juce::Point<float> positionOf (int voice) const;
    juce::Point<float> leadPosition() const;
    int itemAt (juce::Point<float>) const;
    /** Where the text about a head, or the field for its level, stands. */
    juce::Rectangle<float> tagBeside (juce::Point<float> head, bool isLead, float width) const;
    bool linked (int voice) const { return isOn (proc, ids::pairLink (voice / 2)); }
    void switchVoice (int voice, bool on);
    void showMenu (int item);
    void resetItem (int item);
    void paintVoice (juce::Graphics&, int voice) const;
    void paintLead (juce::Graphics&) const;
};

//==============================================================================
/** Steps through the chord voicings, or opens their list. Shows the one the pairs are set to right now. */
class VoicingBox : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit VoicingBox (StVoxProcessor&);
    void refresh();
    void showMenu();
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent& e) override { juce::ignoreUnused (e); showMenu(); }

private:
    StVoxProcessor& proc;
    st::IconButton previous { st::icons::Icon::chevronLeft, "Previous voicing" }, next { st::icons::Icon::chevronRight, "Next voicing" };
    juce::String text;
    int current = -1;                   // index of the voicing the pairs match, -1 none
    bool usable = true;
    int find() const;
    void step (int delta);
};

/** One line of the voice list: switch, what the pair sings, solo. */
class PairLine : public juce::Component
{
public:
    PairLine (StVoxProcessor&, int pair);
    std::function<void()> onSelect;
    void update (bool selected);
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    const int pair;
    const juce::Colour colour;
    struct SoloButton : st::IconButton
    {
        SoloButton (const juce::String& tooltip, juce::Colour c) : IconButton (st::icons::Icon::headphones, tooltip), lit (c) {}
        void paintButton (juce::Graphics&, bool over, bool down) override;
        juce::Colour lit;
    };
    SoloButton solo;
    bool on = false, selected = false;
    juce::String text;
    juce::Rectangle<float> pill() const { return juce::Rectangle<float> ((float) TogglePill::pillWidth, (float) TogglePill::pillHeight).withCentre ({ 21.0f, (float) getHeight() * 0.5f }); }
};

/** A card of the harmonies section: the frame and the grid of the module cards, three columns of two. */
class GridCard : public juce::Component
{
public:
    static constexpr int pad = 8, inset = 11, gap = 12;
    static constexpr float radius = 13.75f;
    explicit GridCard (StVoxProcessor& p) : proc (p) { addAndMakeVisible (back); }
    void resized() override { back.setBounds (getLocalBounds()); }

protected:
    StVoxProcessor& proc;
    StaticLayer back { [this] (juce::Graphics& g, juce::Rectangle<float>) { paintBack (g); } };
    virtual void paintBack (juce::Graphics&) const = 0;
    juce::Rectangle<int> cell (int col, int row) const;
    void paintFrame (juce::Graphics&, const juce::String& title, float alpha = 1.0f, int indent = 0) const;
};

/** Everything about the chosen pair: both voices together, or one side at a time. */
class PairCard : public GridCard
{
public:
    explicit PairCard (StVoxProcessor&);
    void show (int voice);
    int getVoice() const noexcept { return voice; }
    std::function<void (int voice)> onSide;
    void tick();
    void resized() override;

private:
    void paintBack (juce::Graphics&) const override;
    /** Both, left or right. Choosing a side unlinks the pair, Both links it again. */
    struct SideRow : juce::Component, juce::SettableTooltipClient
    {
        std::function<void (int)> onClick;
        int chosen = 0, hover = -1;
        juce::Colour colour;
        juce::Rectangle<float> cell (int) const;
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
    };
    int voice = 0, lastKey = -1;
    bool linked = true, on = false, mixing = true, midi = false;
    static constexpr int count = 5;
    std::array<std::unique_ptr<FillSlider>, count> sliders;
    SideRow sides;
    void choose (int side);
    void build();
    void update (bool force);
};

/** What all voices share: variation, filters, level and width. */
class SettingsCard : public GridCard
{
public:
    explicit SettingsCard (StVoxProcessor&);
    void tick (double dt);
    void resized() override;

private:
    void paintBack (juce::Graphics& g) const override { paintFrame (g, "All voices"); }
    LockButton lock;
    FillSlider pitch, time, lowCut, highCut, voices, width;
    TogglePill snap, mute;
    st::Animated shown;                 // the lock shows while the mouse is over the card
};

//==============================================================================
class HarmoniesView : public juce::Component
{
public:
    explicit HarmoniesView (StVoxProcessor&);
    void tick (double dt);
    void shown (bool);
    void resized() override;
    void showVoicingMenu() { voicing.showMenu(); }
    void selectVoice (int);

private:
    StVoxProcessor& proc;
    StaticLayer floor { HarmonyStage::paintFloor, true };
    HarmonyStage stage;
    VoicingBox voicing;
    std::vector<std::unique_ptr<PairLine>> lines;
    PairCard card;
    SettingsCard settings;
    StaticLayer list;                   // the card behind the lines of the pairs
    TogglePill midi, hold, unison;
    ChoiceRow voices;
    PillValue spread;
    bool midiShown = false, unisonShown = false;
    void update (bool force);
};

} // namespace stvox
