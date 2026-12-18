#pragma once
#include "Common.h"

namespace stvox
{

/** The large live picture of a correction module, across the whole window above the cards. Its graph stays above `floor`,
    just over the lower edge. Only the visible one is ticked. */
class Display : public juce::Component
{
public:
    explicit Display (StVoxProcessor& p) : proc (p) {}
    virtual void tick (double dt) = 0;
    /** Called when the display is shown / hidden. */
    virtual void shown (bool) {}
    void setFloor (float y) { floor = y; resized(); repaint(); }

protected:
    StVoxProcessor& proc;
    float floor = 380.0f;
};

//==============================================================================
/** Tune: the sung pitch (grey) and the corrected one (colour) scroll over the notes of the scale. The keyboard on the
    left edits the scale. */
class PitchDisplay : public Display, public juce::SettableTooltipClient
{
public:
    explicit PitchDisplay (StVoxProcessor&);
    void tick (double dt) override;
    void shown (bool) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverNote = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    st::Animated centre, presence;
    juce::String note;
    float tagY = 0.0f;                  // where the name of the sung note stands
    int hoverNote = -1;
    static constexpr float keyWidth = 62.0f, rows = 17.0f, tagWidth = 64.0f;

    float rowHeight() const { return (floor - 10.0f) / rows; }
    float yOf (float midi) const { return 10.0f + (floor - 10.0f) * 0.5f - (midi - centre.current) * rowHeight(); }
    int noteAt (juce::Point<float>) const;
};

//==============================================================================
/** Gate, De-Esser and Compressor: levels over time with draggable thresholds and the gain reduction from above. */
class DynamicsDisplay : public Display, public juce::SettableTooltipClient
{
public:
    DynamicsDisplay (StVoxProcessor&, style::Module);
    void tick (double dt) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    const style::Module module;
    const st::LevelHistory& history;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    st::HistoryPaths paths;
    float reduction = 0.0f, openLight = 0.0f;
    int hover = -1, dragged = -1;
    float grabOffset = 0.0f;
    juce::RangedAudioParameter* dragParam = nullptr;

    struct Line { float db; juce::String text; bool strong; };
    std::vector<Line> lines() const;
    float lowest() const { return module == style::Module::gate ? -84.0f : -60.0f; }
    float yOf (float db) const { return juce::jmap (juce::jlimit (lowest(), 0.0f, db), lowest(), 0.0f, floor - 12.0f, 30.0f); }
    float dbAt (float y) const { return juce::jlimit (lowest(), 0.0f, juce::jmap (y, floor - 12.0f, 30.0f, lowest(), 0.0f)); }
    juce::Rectangle<float> pill (int line) const;
    juce::Rectangle<float> ribbon() const { return juce::Rectangle<float> (540.0f, 22.0f).withCentre ({ (float) getWidth() * 0.5f, floor - 18.0f }); }
    float ribbonX (float hz) const;
    int hitTestItem (juce::Point<float>) const;      // 0.. = line, 10 / 11 = band edges, 12 = the band
    void setLine (int line, float db);
    juce::RangedAudioParameter* paramFor (int item) const;
};

//==============================================================================
/** Shape, EQ and Saturation: live spectrum with curves. */
class SpectrumDisplay : public Display, public juce::SettableTooltipClient
{
public:
    SpectrumDisplay (StVoxProcessor&, style::Module);
    ~SpectrumDisplay() override;
    void tick (double dt) override;
    void shown (bool) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** EQ: the band the tile's knobs edit. */
    int getSelectedBand() const noexcept { return selected; }
    void selectBand (int);
    std::function<void (int)> onBandSelected;
    /** EQ: +-12 or +-24 dB. Kept with the session. */
    float getRange() const;
    void setRange (float);

    static juce::Colour bandColour (int band);

private:
    const style::Module module;
    st::SpectrumAnalyzer before, after;
    int selected = eqband::bell2, hover = -1, dragged = -1;
    bool moved = false, listening = false;
    st::Animated gainRange;
    juce::Point<float> grab;
    std::unique_ptr<juce::ParameterAttachment> freqEdit, gainEdit;
    float sweep = 0.0f;
    std::array<float, Shape::kDynBands> dyn {};
    float live = 0.0f;                         // saturation: peak level of the voice
    uint32_t lastPosition = 0;

    juce::Rectangle<float> plot() const { return { 0.0f, 26.0f, (float) getWidth(), floor - 26.0f - 16.0f }; }
    float xOf (double hz) const { return plot().getX() + plot().getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0)); }
    double hzAt (float x) const { return 20.0 * std::pow (1000.0, juce::jlimit (0.0, 1.0, (double) ((x - plot().getX()) / plot().getWidth()))); }
    float yOfGain (float db) const { const auto r = plot(); return r.getCentreY() - db / gainRange.current * r.getHeight() * 0.5f; }
    float gainAt (float y) const { const auto r = plot(); return (r.getCentreY() - y) / (r.getHeight() * 0.5f) * gainRange.current; }
    juce::Point<float> handle (int band, const EngineSettings&) const;
    juce::Rectangle<float> listenButton (const EngineSettings&) const;
    int bandAt (juce::Point<float>) const;
    void paintGrid (juce::Graphics&, bool gains) const;
    void paintSpectrum (juce::Graphics&, juce::Colour, float strength) const;
    void paintShape (juce::Graphics&) const;
    void paintEq (juce::Graphics&) const;
    void paintSaturation (juce::Graphics&) const;
    juce::Path curve (const std::function<float (double hz)>& db) const;
    void showBandMenu (int band);
    void stopListening();
};

} // namespace stvox
