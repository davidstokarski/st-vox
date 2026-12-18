#pragma once
#include "Correction.h"

namespace stvox
{

/** The stage: the lead as a lit column in the middle, the eight voices as strings that swing while they sound. Left-right
    is pan, the length of a string its level. The head of a string says what the voice sings. */
class HarmonyStage : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit HarmonyStage (StVoxProcessor&);
    void tick (double dt);

    /** The voice the card below shows. */
    std::function<void (int voice)> onSelect;
    void setSelected (int voice) { selected = voice; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    static constexpr int lead = 100;
    int hover = -1, dragged = -1, selected = 0;
    bool moved = false;
    juce::Point<float> grab;
    struct Edit { std::unique_ptr<juce::ParameterAttachment> pan, level; };
    std::array<Edit, 2> edits;                                   // the voice and its linked partner
    std::array<Ballistics, limits::numVoices> levels;
    std::array<juce::Point<float>, limits::numVoices> shown;     // heads glide to their place
    std::array<float, limits::numVoices> noteShown {};
    Ballistics leadLevel;
    juce::Point<float> leadShown;
    bool placed = false;
    double time = 0.0;

    juce::Rectangle<float> field() const { return getLocalBounds().toFloat().withTrimmedTop (62.0f).withTrimmedBottom (64.0f).reduced (64.0f, 0.0f); }
    float ground() const { return (float) getHeight() - 18.0f; }
    juce::Point<float> positionOf (int voice) const;
    juce::Point<float> leadPosition() const;
    int itemAt (juce::Point<float>) const;
    bool linked (int voice) const { return isOn (proc, ids::pairLink (voice / 2)); }
    void switchVoice (int voice, bool on);
    void showMenu (int item);
    void resetItem (int item);
    void paintStage (juce::Graphics&) const;
    void paintVoice (juce::Graphics&, int voice, float life, bool midi) const;
    void paintLead (juce::Graphics&, float life) const;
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
    st::IconButton solo;
    bool on = false, selected = false;
    juce::String text;
    juce::Rectangle<float> pill() const { return juce::Rectangle<float> ((float) TogglePill::pillWidth, (float) TogglePill::pillHeight).withCentre ({ 21.0f, (float) getHeight() * 0.5f }); }
};

/** A card of the harmonies section: the frame and the grid of the module cards, three columns of two. */
class GridCard : public juce::Component
{
public:
    static constexpr int pad = 8, inset = 11, gap = 12;
    explicit GridCard (StVoxProcessor& p) : proc (p) {}

protected:
    StVoxProcessor& proc;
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
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    /** Both, left or right. Choosing a side unlinks the pair, Both links it again. */
    struct SideRow : juce::Component, juce::SettableTooltipClient
    {
        std::function<void (int)> onClick;
        int chosen = 0, hover = -1;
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
    void paint (juce::Graphics&) override;
    void resized() override;

private:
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
    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void showVoicingMenu() { voicing.showMenu(); }
    void selectVoice (int);

private:
    StVoxProcessor& proc;
    HarmonyStage stage;
    VoicingBox voicing;
    std::vector<std::unique_ptr<PairLine>> lines;
    PairCard card;
    SettingsCard settings;
    TogglePill midi, hold, unison;
    st::Segmented voices;
    st::NumberBox spread;
    juce::Rectangle<int> list, screen;
    bool midiShown = false, unisonShown = false;
    void update (bool force);
};

} // namespace stvox
