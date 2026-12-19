#pragma once
#include "Controls.h"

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
    struct Held { float db = -100.0f, age = 0.0f; bool update (float now, float dt); };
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

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    StVoxProcessor& proc;
    std::unique_ptr<st::Knob> input, ceiling, output;
    bool started = false;                       // the meters have been read once
    UprightMeter inMeter { UprightMeter::Kind::level }, outMeter { UprightMeter::Kind::level }, limitMeter { UprightMeter::Kind::reduction };
    SlideSwitch mode, monitoring;
    ReferencePitch reference;
    KeyPill root, scale;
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

/** The notes of the scale on an octave of keys. */
class ScalePopover : public st::Popover, private juce::Timer
{
public:
    static constexpr int panelWidth = 300, panelHeight = 168;
    explicit ScalePopover (StVoxProcessor&);

private:
    StVoxProcessor& proc;
    int hover = -1, lastMask = -1;
    juce::Rectangle<float> keys;
    juce::Rectangle<float> key (int pitchClass) const;
    int keyAt (juce::Point<float>) const;
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void timerCallback() override;
};

} // namespace stvox
