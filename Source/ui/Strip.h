#pragma once
#include "Common.h"

namespace stvox
{

/** ST Vox's module in the multiview (st::MultiView via StVoxProcessor::createStripView): the sung note and how far it is
    moved, the three section switches, a level history with the gain reduction, and the main knob of every stage. Other
    ST plug-ins render it off screen and forward the mouse, so it is knobs and self-handled clicks only. */
class StripView : public juce::Component, private juce::Timer
{
public:
    explicit StripView (StVoxProcessor&);
    ~StripView() override;

    static int widthFor (int height);
    int getNumKnobs() const noexcept { return (int) knobs.size(); }
    st::Knob* getKnob (int i) noexcept { return juce::isPositiveAndBelow (i, (int) knobs.size()) ? knobs[(size_t) i].get() : nullptr; }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    std::vector<std::unique_ptr<st::Knob>> knobs;          // the last three are the compressor types' amounts
    juce::Rectangle<int> noteArea, historyArea, powerArea;
    juce::String note;
    float cents = 0.0f, reduction = 0.0f, presence = 0.0f;

    static int knobWidth (int height);
    static int historyWidth (int height);
    static constexpr int shownKnobs = 7;
    juce::Rectangle<int> sectionDot (int) const;
    void timerCallback() override;
};

} // namespace stvox
