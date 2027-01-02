#pragma once
#include "ColumnRaster.h"

namespace stvox
{

/** The large live picture of a correction module, across the whole window above the cards. Its graph stays above `floor`,
    just over the lower edge. Only the visible one is ticked. */
class Display : public juce::Component
{
public:
    explicit Display (StVoxProcessor& p) : proc (p) { setOpaque (true); }
    virtual void tick (double dt) = 0;
    /** Called when the display is shown / hidden. */
    virtual void shown (bool visible) { if (! visible) { raster.release(); releasePictures(); } }
    void setFloor (float y) { floor = y; resized(); refresh(); }
    /** For tests: draws everything anew, without anything that was kept. */
    void forgetPictures() { raster.release(); releasePictures(); refresh(); }
    ColumnRaster& getRaster() noexcept { return raster; }

protected:
    StVoxProcessor& proc;
    float floor = 380.0f;
    ColumnRaster raster;

    /** Writes the picture: ground, what moves, end. */
    virtual void render() = 0;
    virtual void releasePictures() {}
    /** Something in the picture changed: all of it is drawn again. */
    void refresh() { raster.invalidate(); repaint(); }
    /** What moves has moved, nothing else changed: only the part it lies in is drawn again. */
    void repaintMoving();
    /** Draws the picture. */
    void paintRaster (juce::Graphics&);
    /** True if a group of values is not what it was the last time. */
    bool changed (std::initializer_list<float> state, int group = 0);

private:
    std::array<std::vector<float>, 3> lastState;
    int unseen = 0;                          // pictures written since the last one that was drawn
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
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    st::Animated centre, presence;
    float middle = 59.0f;               // the note in the middle of the picture: the centre, in steps too small to see
    juce::String note;
    float tagY = 0.0f;                  // where the name of the sung note stands
    int hoverNote = -1;
    void setHover (int note);
    int64_t lastVoiced = -1;            // the newest frame with a voice in it
    bool traces = false;                // is there any voice in the picture
    juce::Rectangle<int> lastTag;       // the note at the head of the traces, as it was drawn last
    float lastTagY = 0.0f, tagPresence = 0.0f;
    juce::String lastNote;
    StillPicture keys;
    static constexpr float keyWidth = 63.0f, rows = 17.0f, tagWidth = 64.0f;

    struct Bar { float x0, x1; int note; };
    std::vector<Bar> bars;
    std::vector<float> runSung, runTuned, smooth;
    ColumnRaster::Columns sung, tuned, high, low, across;

    void render() override;
    void releasePictures() override { keys.release(); }
    void paintKeys (juce::Graphics&) const;
    /** The key that is being sung, or -1. */
    int soundingKey() const { return presence.current > 0.02f ? proc.getEngine().tune.meterTarget.load() : -1; }
    double framesPerPixel() const { return 6.0 * reader.getFrameRate() / (double) ((float) getWidth() - tagWidth - keyWidth - 8.0f); }
    juce::Rectangle<int> keyArea() const { return { 0, 0, (int) keyWidth + 1, getHeight() }; }
    juce::Rectangle<float> tag() const { return juce::Rectangle<float> (39.9f, 20.6f).withCentre ({ (float) getWidth() - tagWidth + 29.6f, juce::jlimit (16.0f, floor - 4.0f, tagY) }); }

    float rowHeight() const { return (floor - 10.0f) / rows; }
    float yOf (float midi) const { return 10.0f + (floor - 10.0f) * 0.5f - (midi - middle) * rowHeight(); }
    int noteAt (juce::Point<float>) const;
};

//==============================================================================
/** Gate, De-Esser and Compressor: levels over time (warm white) with draggable thresholds, and what is taken away hanging
    from above (purple). */
class DynamicsDisplay : public Display, public juce::SettableTooltipClient
{
public:
    DynamicsDisplay (StVoxProcessor&, style::Module);
    ~DynamicsDisplay() override { letGo(); }
    void tick (double dt) override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { setHover (-1); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    const style::Module module;
    const st::LevelHistory& history;
    st::HistoryReader reader;
    st::SmoothScroll scroll;
    float reduction = 0.0f;
    int hover = -1, dragged = -1;
    void setHover (int item);
    st::PointerTrail trail;
    float from = 0.0f;                                // the line (on the screen)...
    juce::Range<float> fromBand;                      // ...and the band (Hz) when the drag began
    juce::RangedAudioParameter* dragParam = nullptr;
    void letGo();
    st::WheelTurn wheelTurn;
    int wheelItem = -1;
    st::ValueEntry entry;
    int typed = -1;                                   // the item `entry` belongs to

    struct Point { float in, out, gain; };
    std::vector<Point> points, slopes;
    ColumnRaster::Columns in, out, gain, across, gainAcross, plain, worked, line, edge;
    st::LevelHistory::Frame lastLevel;       // the history as it is drawn: the level it has now, and since when
    int64_t levelSince = 0;
    bool still = false;                      // the same level from edge to edge: scrolling doesn't show
    std::array<StillPicture, 2> grips;
    StillPicture numbers, ribbonBack, ribbonFront, offTag;

    bool sample();
    void render() override;
    void releasePictures() override;
    bool isOnNow (const EngineSettings&) const;
    /** Follows the history. Returns true if what it looks like is the same as in the frame before. */
    bool standsStill (int fresh);
    void paintRibbon (juce::Graphics&, const EngineSettings&);

    struct Line { float db; juce::String text; bool strong; };
    std::vector<Line> lines() const;
    float lowest() const { return module == style::Module::gate ? -84.0f : -60.0f; }
    float yOf (float db) const { return juce::jmap (juce::jlimit (lowest(), 0.0f, db), lowest(), 0.0f, floor - 12.0f, 30.0f); }
    float dbAt (float y) const { return juce::jlimit (lowest(), 0.0f, juce::jmap (y, floor - 12.0f, 30.0f, lowest(), 0.0f)); }
    juce::Rectangle<float> pill (int index) const;
    juce::Rectangle<float> ribbon() const { return juce::Rectangle<float> (540.0f, 22.0f).withCentre ({ (float) getWidth() * 0.5f, floor - 18.0f }); }
    float ribbonX (float hz) const;
    int hitTestItem (juce::Point<float>) const;      // 0.. = line, 10 / 11 = band edges, 12 = the band
    /** What a drag or the wheel moves: linked edges go together. */
    int movedBy (int item) const { return (item == 10 || item == 11) && isOn (proc, ids::essLink) ? 12 : item; }
    void setLine (float db);
    /** Both edges after one of them, or both, went from `from` by `ratio`. */
    juce::Range<float> bandAfter (int item, juce::Range<float> from, float ratio) const;
    juce::Range<float> band() const { return { raw (proc, ids::essLow), raw (proc, ids::essHigh) }; }
    void setItem (int item, float normalised);
    void resetItem (int item);
    void showBandMenu();
    juce::RangedAudioParameter* paramFor (int item) const;
};

//==============================================================================
/** Shape, EQ and Saturation: live spectrum (grey) with curves: warm white for what you set, purple for what is done to the
    voice. */
class SpectrumDisplay : public Display, public juce::SettableTooltipClient, public juce::KeyListener
{
public:
    SpectrumDisplay (StVoxProcessor&, style::Module);
    ~SpectrumDisplay() override;
    void tick (double dt) override;
    void shown (bool) override;
    void resized() override;
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { if (dragged < 0) setHover (-1); }
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

    /** EQ: the band the tile's knobs edit. */
    int getSelectedBand() const noexcept { return selected; }
    void selectBand (int);
    std::function<void (int)> onBandSelected;
    /** Opens a field beside a band's point: 0 frequency, 1 gain, 2 Q (a cut has only its frequency). Tab goes on to the next one. */
    void typeBand (int band, int field = 0);
    using juce::Component::keyPressed;
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
    /** EQ: +-12 or +-24 dB. Kept with the session. */
    float getRange() const;
    void setRange (float);

private:
    const style::Module module;
    st::SpectrumAnalyzer before, after;
    int selected = eqband::bell2, hover = -1, dragged = -1;
    void setHover (int item);
    bool moved = false, listening = false;
    bool pendingToggle = false;                // Alt was held at the press: a click switches the band
    enum class Along { both, x, y } along = Along::both;      // Alt holds a drag to one axis
    st::Animated gainRange;
    juce::Point<float> from;                   // the handle when the drag began
    float fromGain = 0.0f;                     // ...and the gain
    st::PointerTrail trail;
    st::WheelTurn wheelTurn;
    int wheelItem = -1;
    st::ValueEntry entry;
    int entryBand = 0, entryField = 0;
    std::unique_ptr<juce::ParameterAttachment> freqEdit, gainEdit;
    float sweep = 0.0f;
    std::array<float, Shape::kDynBands> dyn {};
    float live = 0.0f;                         // saturation: peak level of the voice
    static constexpr float seenFrom = 0.003f;  // the level from which it is drawn
    uint32_t lastPosition = 0;

    juce::Rectangle<float> plot() const { return { 0.0f, 26.0f, (float) getWidth(), floor - 26.0f - 16.0f }; }
    float xOf (double hz) const { return plot().getX() + plot().getWidth() * (float) (std::log (hz / 20.0) / std::log (1000.0)); }
    double hzAt (float x) const { return 20.0 * std::pow (1000.0, juce::jlimit (0.0, 1.0, (double) ((x - plot().getX()) / plot().getWidth()))); }
    float yOfGain (float db) const { const auto r = plot(); return r.getCentreY() - db / gainRange.current * r.getHeight() * 0.5f; }
    float gainAt (float y) const { const auto r = plot(); return (r.getCentreY() - y) / (r.getHeight() * 0.5f) * gainRange.current; }
    juce::Point<float> handle (int band, const EngineSettings&) const;
    juce::Rectangle<float> listenButton (const EngineSettings&) const;
    int bandAt (juce::Point<float>) const;
    int itemAt (juce::Point<float>) const;           // EQ: a band, or 100 = the listen button; saturation: 0 = the low cut
    juce::Rectangle<float> cutTagArea (const EngineSettings&) const;
    using Columns = ColumnRaster::Columns;
    Columns across, level, zero, curveY, other, threads, behind, sides, dots, voiceY, targetY;
    bool curveStale = true;
    std::vector<float> samples, curvesOf;      // curvesOf: what the curves of Shape were worked out from
    float busiest = 0.0f;                      // Shape: how much Dynamics does right now
    StillPicture hertz, decibels, legend, hint, boxBack, boxFront, cutHandle, cutTag;
    std::array<StillPicture, eqband::count> bandPictures;

    void render() override;
    void releasePictures() override;
    bool isOnNow (const EngineSettings&) const;
    bool hasLowCut (const EngineSettings& s) const { return s.sat.lowCut > 20.5f || hover == 0 || dragged == 0 || entry.isOpen(); }
    void renderSpectrum (const EngineSettings&, bool on);
    void prepareShape (const EngineSettings&);
    void renderShape (bool on);
    /** Returns true if the band in hand does something on its own. */
    bool prepareEq (const EngineSettings&);
    void renderEq (bool on, bool own);
    /** A curve and what lies between it and 0 dB: fill, two threads, glow and line. */
    void renderCurve (const Columns&, juce::Colour, float strength);
    void readSpectrum (const st::SpectrumAnalyzer&, Columns&) const;
    void curve (const std::function<float (double hz)>& db, Columns&);
    void paintGrid (juce::Graphics&, bool gains);
    void paintShape (juce::Graphics&);
    void paintEq (juce::Graphics&);
    void paintBand (juce::Graphics&, const EngineSettings&, int band, bool crossed) const;
    void paintSaturation (juce::Graphics&);
    /** Shape: how far it has listened. */
    juce::Rectangle<float> progressBar() const { return juce::Rectangle<float> (260.0f, 4.0f).withCentre ({ (float) getWidth() * 0.5f, 40.0f + (floor - 80.0f) * 0.5f + 38.0f }); }
    /** Saturation: the box with the transfer curve. */
    juce::Rectangle<float> box() const { const float size = juce::jmin (270.0f, (float) getHeight() - 52.0f); return juce::Rectangle<float> (size, size).withPosition ((float) getWidth() - size - 18.0f, 32.0f); }
    void showBandMenu (int band);
    void invertGain (int band);
    void resetCut();
    void stopListening();
    void letGo();
};

} // namespace stvox
