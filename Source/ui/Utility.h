#pragma once
#include "Controls.h"
#include "Still.h"

namespace stvox
{

enum class Section { correction, harmonies, effects, count };

/** The three sections as drawn symbols in the middle of the utility bar: click to open one, double-click to switch it on or
    off. The power symbol beside it only shows under the mouse and while the section is off. */
class SectionTabs : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int cellWidth = 104;
    explicit SectionTabs (StVoxProcessor&);
    std::function<void (Section)> onSelect;
    void setSelected (Section, bool animate = true);
    void tick (double dt);

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    std::array<std::unique_ptr<PowerButton>, 3> power;
    Section selected = Section::correction;
    st::Animated light;                         // place of the lines under the open section
    int hover = -1, lastState = -1;
    juce::Rectangle<float> tab (int) const;
    int tabAt (juce::Point<float>) const;
    void showPower();
    static juce::String switchId (int);
};

/** Upright level meter (two thin bars with their held peaks) or gain reduction meter with a small scale. */
class UprightMeter : public juce::Component
{
public:
    enum class Kind { level, reduction };
    explicit UprightMeter (Kind k) : kind (k) { setInterceptsMouseClicks (false, false); }
    /** Levels in dB, or the reduction (negative dB) in `left`. */
    void update (float left, float right, double dt);
    float getHeldPeak() const noexcept { return juce::jmax (peakA.db, peakB.db); }
    void paint (juce::Graphics&) override;

private:
    const Kind kind;
    static constexpr float lowest = -54.0f;             // the lower end of the level meter
    std::array<float, 4> seen { lowest, lowest, lowest, lowest };       // the levels and held peaks as they were drawn last
    StillPicture numbers;
    struct Held { float db = -100.0f, age = 0.0f; void update (float now, float dt); };
    Ballistics a, b;
    Held peakA, peakB;
    float reduction = 0.0f;
};

/** Key and scale: the shell's menu control as a dark pill. */
class KeyPill : public st::Dropdown
{
public:
    using st::Dropdown::Dropdown;
    void paint (juce::Graphics&) override;
};

/** Has the key found from the voice: a few bars of a waveform that move, in purple, while it listens. */
class KeyEar : public juce::Component, public juce::SettableTooltipClient
{
public:
    explicit KeyEar (StVoxProcessor&);
    void tick (double dt);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    double phase = 0.0;
    bool busy = false;
};

/** How far the search for the key is, as a field that fills. In the utility bar it lies over the scale while it listens, and for
    a moment afterwards if no key was clear. In the popover it stays, and offers to begin. */
class KeyProgress : public juce::Component, public juce::SettableTooltipClient
{
public:
    KeyProgress (StVoxProcessor&, bool always);
    std::function<void()> onShowAnswers;             // a click on "No clear key"
    void tick (double dt);
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseUp (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    const bool always;
    KeyFinder::Outcome outcome = KeyFinder::Outcome::none;
    double message = 0.0;                            // seconds left of "No clear key"
    int last = -1;
};

/** The reference pitch, as plain text. */
class ReferencePitch : public st::NumberBox
{
public:
    using st::NumberBox::NumberBox;
    void paint (juce::Graphics&) override;
};

/** Everything that belongs to the singer and the song rather than to the sound, in one row under the header: input, input
    mode, monitoring, the sections, key, limiter and output. The locks, and the buttons that hand a setting to every other
    ST Vox, stay out of sight until the mouse is over the bar. */
class UtilityBar : public juce::Component
{
public:
    static constexpr int height = 94;
    explicit UtilityBar (StVoxProcessor&);
    std::function<void()> onEditScale;
    SectionTabs tabs;
    juce::Rectangle<int> getScaleAnchor() const { return scale.getBounds(); }
    void tick (double dt);
    void refreshLocks();
    /** Snapshots: shows what is hidden until the mouse is over the bar. */
    void reveal() { shown.snap (1.0f); revealed = true; }

    void resized() override;

private:
    /** Everything but the meters and what moves while it listens for the key: kept as an image. */
    struct Ground : juce::Component
    {
        explicit Ground (UtilityBar& b) : bar (b) { setInterceptsMouseClicks (false, true); }
        void paint (juce::Graphics& g) override { bar.paintGround (g); }
        UtilityBar& bar;
    } ground;
    void paintGround (juce::Graphics&);

    StVoxProcessor& proc;
    std::unique_ptr<st::Knob> input, ceiling, output;
    bool started = false;                       // the meters have been read once
    UprightMeter inMeter { UprightMeter::Kind::level }, outMeter { UprightMeter::Kind::level }, limitMeter { UprightMeter::Kind::reduction };
    SlideSwitch mode, monitoring;
    ReferencePitch reference;
    KeyPill root, scale;
    KeyEar ear;
    KeyProgress progress;
    st::IconButton keys { st::icons::Icon::pencil, "Edit the notes of the scale" };
    TogglePill limiterOn;
    std::array<std::unique_ptr<LockButton>, 6> locks;
    struct Cell { juce::Rectangle<int> area; const char* title; };
    std::array<Cell, 6> cells;
    std::vector<float> dividers;
    double lockClock = 0.0;
    st::Animated shown;                                    // 1 = the mouse is over the bar
    bool revealed = false;
    st::IconButton monitoringForAll { st::icons::Icon::copy, {} }, keyForAll { st::icons::Icon::copy, {} };
    int others = -1;
    void showTools();
};

/** Bypass in the footer: quiet text, lit with a small light in front while the plug-in is bypassed. */
class BypassText : public st::ToggleChip
{
public:
    using st::ToggleChip::ToggleChip;
    void paint (juce::Graphics&) override;
};

/** Slim tray at the bottom: bypass, and what the host tells and is told. */
class StatusBar : public juce::Component, private juce::Timer
{
public:
    static constexpr int height = 32;
    explicit StatusBar (StVoxProcessor&);
    void paint (juce::Graphics&) override;
    void resized() override;

private:
    StVoxProcessor& proc;
    BypassText bypass;
    juce::String routing, latency, tempo;                   // "Mixing", "69.6 ms latency", "120.0 BPM"
    void timerCallback() override;
};

/** The notes of the scale on an octave of keys, and below them the keys the voice was heard in: a click takes one. */
class ScalePopover : public st::Popover, private juce::Timer
{
public:
    static constexpr int panelWidth = 300, panelHeight = 210;
    explicit ScalePopover (StVoxProcessor&);

private:
    StVoxProcessor& proc;
    int hover = -1, lastMask = -1, hoverAnswer = -1;
    KeyFinder::Answers answers;
    KeyEar ear;
    KeyProgress progress;
    juce::Rectangle<float> keys, foot;
    bool showsAnswers() const;
    juce::Rectangle<float> answer (int) const;
    int answerAt (juce::Point<float>) const;
    juce::Rectangle<float> key (int pitchClass) const;
    int keyAt (juce::Point<float>) const;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = hoverAnswer = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void timerCallback() override;
};

} // namespace stvox
