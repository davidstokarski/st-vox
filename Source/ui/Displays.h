#pragma once
#include "Common.h"

namespace stvox
{

/** The moving part of a display, written straight into one opaque image at the screen's resolution. Every line, fill and
    glow in it is a function of x (one y per pixel column), so a dozen soft threads cost a fraction of what stroking paths
    would. All coordinates are those of the component; the image always covers it whole. */
class ColumnRaster
{
public:
    using Columns = std::vector<float>;

    /** The picture has changed: the next begin() asks for a new one. */
    void invalidate() noexcept { dirty = true; }
    /** Returns true if the picture has to be written (backdrop() first). */
    bool begin (juce::Graphics&, const juce::Component& owner);
    /** Shows the picture. */
    void draw (juce::Graphics&);

    int size() const noexcept { return width; }
    float xAt (int column) const noexcept { return ((float) column + 0.5f - phase.x) / scale; }
    float pixel() const noexcept { return 1.0f / scale; }

    /** One opaque colour per row: `plain` left of `from`, `rows` right of it. */
    void backdrop (const std::function<juce::Colour (float y)>& plain, float from = 0.0f, const std::function<juce::Colour (float y)>& rows = {});
    /** Fills between two lines; the opacity goes from a0 at y0 to a1 at y1. `across` = opacity per column, 0 = a gap. */
    void body (const Columns& top, const Columns& bottom, juce::Colour, float a0, float y0, float a1, float y1, const Columns& across);
    void line (const Columns& y, float thickness, juce::Colour, float alpha, const Columns& across);
    /** A soft light along a line. */
    void glow (const Columns& y, float thickness, float blur, juce::Colour, float alpha, const Columns& across);
    /** A rounded bar with a fine edge. */
    void bar (juce::Rectangle<float>, float radius, juce::Colour, float fill, float edge, const Columns& across);
    /** An upright hairline that fades towards both ends. */
    void upright (float x, float y0, float y1, float alpha);

private:
    juce::Image image;
    std::unique_ptr<juce::Image::BitmapData> data;
    int width = 0, height = 0;
    float scale = 0.0f;
    juce::Point<float> phase;                      // where the component starts between two device pixels
    bool dirty = true;
    Columns a, b, softA, softB, rowOpacity;        // scratch
    std::vector<float> cells, cellScratch;

    float toY (float y) const noexcept { return y * scale + phase.y; }
    void place (const Columns& from, Columns& to, Columns& soft, const Columns& across) const;
};

/** The large live picture of a correction module, across the whole window above the cards. Its graph stays above `floor`,
    just over the lower edge. Only the visible one is ticked. */
class Display : public juce::Component
{
public:
    explicit Display (StVoxProcessor& p) : proc (p) { setOpaque (true); }
    virtual void tick (double dt) = 0;
    /** Called when the display is shown / hidden. */
    virtual void shown (bool) {}
    void setFloor (float y) { floor = y; resized(); refresh(); }

protected:
    StVoxProcessor& proc;
    float floor = 380.0f;
    ColumnRaster raster;

    /** Something in the picture moved. */
    void refresh() { raster.invalidate(); repaint(); }
    /** True if what the picture depends on is not what it was the last time. */
    bool changed (std::initializer_list<float> state);

private:
    std::vector<float> lastState;
};

//==============================================================================
/** Tune: the corrected pitch (warm white) and the sung one (purple) scroll over the notes of the scale, the pull between
    them filled in purple. The keyboard on the left edits the scale. */
class PitchDisplay : public Display, public juce::SettableTooltipClient
{
public:
    explicit PitchDisplay (StVoxProcessor&);
    void tick (double dt) override;
    void shown (bool) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hoverNote = -1; refresh(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    st::Animated centre, presence;
    juce::String note;
    float tagY = 0.0f;                  // where the name of the sung note stands
    int hoverNote = -1;
    static constexpr float keyWidth = 63.0f, rows = 17.0f, tagWidth = 64.0f;

    struct Bar { float x0, x1; int note; };
    std::vector<Bar> bars;
    std::vector<float> runSung, runTuned, smooth;
    ColumnRaster::Columns sung, tuned, high, low, across;

    void render (bool on);
    void paintKeys (juce::Graphics&) const;

    float rowHeight() const { return (floor - 10.0f) / rows; }
    float yOf (float midi) const { return 10.0f + (floor - 10.0f) * 0.5f - (midi - centre.current) * rowHeight(); }
    int noteAt (juce::Point<float>) const;
};

//==============================================================================
/** Gate, De-Esser and Compressor: levels over time (warm white) with draggable thresholds, and what is taken away hanging
    from above (purple). */
class DynamicsDisplay : public Display, public juce::SettableTooltipClient
{
public:
    DynamicsDisplay (StVoxProcessor&, style::Module);
    void tick (double dt) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { hover = -1; refresh(); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    const style::Module module;
    const st::LevelHistory& history;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    float reduction = 0.0f;
    int hover = -1, dragged = -1;
    float grabOffset = 0.0f;
    juce::RangedAudioParameter* dragParam = nullptr;

    struct Point { float in, out, gain; };
    std::vector<Point> points, slopes;
    ColumnRaster::Columns in, out, gain, across, gainAcross, plain, worked, line, edge;

    bool sample();
    void render (const EngineSettings&, bool on);

    struct Line { float db; juce::String text; bool strong; };
    std::vector<Line> lines() const;
    float lowest() const { return module == style::Module::gate ? -84.0f : -60.0f; }
    float yOf (float db) const { return juce::jmap (juce::jlimit (lowest(), 0.0f, db), lowest(), 0.0f, floor - 12.0f, 30.0f); }
    float dbAt (float y) const { return juce::jlimit (lowest(), 0.0f, juce::jmap (y, floor - 12.0f, 30.0f, lowest(), 0.0f)); }
    juce::Rectangle<float> pill (int index) const;
    juce::Rectangle<float> ribbon() const { return juce::Rectangle<float> (540.0f, 22.0f).withCentre ({ (float) getWidth() * 0.5f, floor - 18.0f }); }
    float ribbonX (float hz) const;
    int hitTestItem (juce::Point<float>) const;      // 0.. = line, 10 / 11 = band edges, 12 = the band
    void setLine (int line, float db);
    juce::RangedAudioParameter* paramFor (int item) const;
};

//==============================================================================
/** Shape, EQ and Saturation: live spectrum (grey) with curves: warm white for what you set, purple for what is done to the
    voice. */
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
    using Columns = ColumnRaster::Columns;
    Columns across, level, zero, curveY, other, threads;
    bool curveStale = true;
    std::vector<float> samples;

    void render (const EngineSettings&, bool on);
    void renderSpectrum (const EngineSettings&, bool on);
    void renderShape (const EngineSettings&, bool on);
    void renderEq (const EngineSettings&, bool on);
    /** A curve and what lies between it and 0 dB: fill, two threads, glow and line. */
    void renderCurve (const Columns&, juce::Colour, float strength);
    void readSpectrum (const st::SpectrumAnalyzer&, Columns&) const;
    void curve (const std::function<float (double hz)>& db, Columns&);
    void paintGrid (juce::Graphics&, bool gains) const;
    void paintShape (juce::Graphics&) const;
    void paintEq (juce::Graphics&) const;
    void paintSaturation (juce::Graphics&) const;
    void showBandMenu (int band);
    void stopListening();
};

} // namespace stvox
