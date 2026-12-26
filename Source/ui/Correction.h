#pragma once
#include "Displays.h"
#include "Miniature.h"

namespace stvox
{

/** The controls of a module beyond its main one, shown while its card is open. They sit in columns of two, as wide as the
    main control and level with it, so every open card reads the same. Columns behind `basic` hold what is set rarely:
    "More" in the corner shows them. */
class ModuleDetail : public juce::Component
{
public:
    static constexpr int column = 128, gap = 14, rowA = 61, rowB = 127, titleRow = 8;
    ModuleDetail (StVoxProcessor& p, style::Module m, int basicColumns, int allColumns)
        : proc (p), module (m), colour (style::moduleColour (m)), basic (basicColumns), all (allColumns) {}
    /** Follows the settings that decide which controls are shown. Called while visible. */
    virtual void refresh() {}

    static constexpr int widthOf (int columns) { return columns * (column + gap); }
    bool hasMore() const noexcept { return all > basic; }

    StVoxProcessor& proc;
    const style::Module module;
    const juce::Colour colour;
    const int basic, all;

protected:
    std::vector<std::unique_ptr<juce::Component>> owned;

    static juce::Rectangle<int> cell (int col, int row) { return { col * (column + gap), row == 0 ? rowA : rowB, column, FillSlider::height }; }
    template <typename T> T& keep (std::unique_ptr<T> c, juce::Rectangle<int> r)
    {
        auto& ref = *c;
        owned.push_back (std::move (c));
        ref.setBounds (r);
        ref.setBufferedToImage (true);              // drawn again only when it changes, not with the picture beside it
        addAndMakeVisible (ref);
        return ref;
    }
    FillSlider& slider (const juce::String& id, const juce::String& label, const juce::String& tooltip, int col, int row)
    {
        return keep (std::make_unique<FillSlider> (proc, id, label, tooltip), cell (col, row));
    }
    ChoiceRow& choices (const juce::String& id, const juce::String& label, juce::StringArray names, const juce::String& tooltip, int col, int row)
    {
        return keep (std::make_unique<ChoiceRow> (proc, id, label, std::move (names), tooltip), cell (col, row));
    }
};

//==============================================================================
/** One module of the correction chain: always its name, switch, live miniature and main control; opened, all of it. */
class ModuleCard : public juce::Component, public juce::SettableTooltipClient
{
public:
    static constexpr int pad = 8;                  // room for the shadow around the card
    static constexpr int closedWidth = 150, height = 176, inset = 11;

    ModuleCard (StVoxProcessor&, style::Module, SpectrumDisplay* eq);
    ~ModuleCard() override;

    std::function<void()> onSelect, onMenu;
    /** Dragging the card by anything that is not a control. x: the pointer in the parent's coordinates. */
    std::function<void (float x)> onLift, onDrag;
    std::function<void()> onDrop;

    style::Module getModule() const noexcept { return module; }
    float openWidth() const noexcept;
    /** The width it is on its way to. */
    float wantedWidth() const noexcept;
    void setOpenness (float);
    void setLifted (bool b) { lifted = b; face.repaint(); }
    /** Returns true while its width is changing. */
    bool tick (double dt, bool onScreen);

    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    bool hitTest (int x, int y) override { return getBox().contains ((float) x, (float) y); }

private:
    /** The glass of the card with its name, kept as an image. */
    struct Face : juce::Component
    {
        explicit Face (const ModuleCard& c) : card (c) {}
        void paint (juce::Graphics& g) override { card.paintFace (g); }
        const ModuleCard& card;
    } face;                                                // both set up in the constructor (Windows compiler)

    /** "More" and "Less" in the corner of an open card. */
    struct MoreButton : juce::Component, juce::SettableTooltipClient
    {
        std::function<void()> onClick;
        bool open = false;
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent& e) override { if (getLocalBounds().contains (e.getPosition()) && onClick) onClick(); }
    };

    /** Passes on what happens on the controls inside the card (the card's own events arrive anyway). */
    struct Inside : juce::MouseListener
    {
        explicit Inside (ModuleCard& c) : card (c) {}
        void mouseDown (const juce::MouseEvent& e) override { if (e.eventComponent != &card) card.mouseDown (e); }
        void mouseDrag (const juce::MouseEvent& e) override { if (e.eventComponent != &card) card.mouseDrag (e); }
        void mouseUp (const juce::MouseEvent& e) override { if (e.eventComponent != &card) card.mouseUp (e); }
        void mouseEnter (const juce::MouseEvent& e) override { if (e.eventComponent != &card) card.mouseEnter (e); }
        void mouseExit (const juce::MouseEvent& e) override { if (e.eventComponent != &card) card.mouseExit (e); }
        ModuleCard& card;
    } inside;

    juce::Component plate;                                 // all but the miniature: kept as an image
    StVoxProcessor& proc;
    const style::Module module;
    TogglePill power;
    Miniature mini;
    std::vector<std::unique_ptr<FillSlider>> heroes;       // the compressor has one per type
    std::unique_ptr<ModuleDetail> detail;
    juce::Component clip;                                  // cuts the detail off at the card's edge
    MoreButton more;
    st::Animated depth;                                    // 1 = the rare columns are shown
    float openness = 0.0f;
    bool hover = false, lit = true, lifted = false, pressed = false;
    bool widening = false;                                 // its width is changing

    void paintFace (juce::Graphics&) const;
    juce::Rectangle<float> getBox() const { return getLocalBounds().toFloat().reduced ((float) pad); }
    bool isBackground (const juce::MouseEvent& e) const { return e.eventComponent == this || e.eventComponent == &plate || e.eventComponent == &clip || e.eventComponent == detail.get(); }
    juce::Identifier moreKey() const { return juce::Identifier ("more_" + juce::String ((int) module)); }
};

//==============================================================================
/** The row of cards in the order of the signal: scrolls sideways (wheel, trackpad or the thin bar below) and keeps the
    open card in view. Every card behind Tune can be dragged to another place. */
class CardRow : public juce::Component
{
public:
    static constexpr int height = ModuleCard::height + 2 * ModuleCard::pad + 6;
    CardRow (StVoxProcessor&, SpectrumDisplay& eq);
    std::function<void (style::Module)> onSelect;
    void open (style::Module, bool animate);
    void tick (double dt);

    void paintOverChildren (juce::Graphics&) override;
    void resized() override { layoutCards (true); }
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override { dragging = false; repaint(); }
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override { barHover = false; repaint(); }

private:
    StVoxProcessor& proc;
    std::array<std::unique_ptr<ModuleCard>, (int) style::Module::count> cards;     // by module, not by place
    std::array<st::Animated, (int) style::Module::count> opened;
    std::array<st::Animated, (int) style::Module::count> glide;                    // how far a card still is from its place
    ModuleOrder order;
    style::Module selected = style::Module::tune;
    st::Animated scroll;
    float total = 0.0f, grab = 0.0f;
    bool dragging = false, barHover = false, placed = false;

    style::Module lifted = style::Module::count;       // count = none
    float liftGrab = 0.0f, liftX = 0.0f, pointer = 0.0f;

    static constexpr float gap = 8.0f, margin = 14.0f;
    static constexpr int numCards = (int) style::Module::count;
    style::Module at (int place, const ModuleOrder& o) const { return place == 0 ? style::Module::tune : o.modules[(size_t) place - 1]; }
    float widthOf (style::Module) const;
    float limit() const { return juce::jmax (0.0f, total - (float) getWidth()); }
    float wantedScroll() const;
    /** Where each card belongs in an order (by module, without scrolling). */
    std::array<float, (int) style::Module::count> places (const ModuleOrder&) const;
    void arrange (const ModuleOrder&, bool animate);
    void lift (style::Module, float x);
    void drag (float x);
    void drop();
    void showMenu (style::Module);
    juce::Rectangle<float> barTrack() const { return { margin, (float) getHeight() - 6.0f, (float) getWidth() - 2.0f * margin, 3.0f }; }
    juce::Rectangle<float> barThumb() const;
    void layoutCards (bool snapScroll);
};

//==============================================================================
/** The correction section: the display of the open module above the row of cards. */
class CorrectionView : public juce::Component
{
public:
    explicit CorrectionView (StVoxProcessor&);

    void tick (double dt);
    void shown (bool);
    void select (style::Module, bool animate = true);
    style::Module getSelected() const noexcept { return selected; }
    SpectrumDisplay& getEqDisplay() noexcept { return eq; }

    void paintOverChildren (juce::Graphics&) override;
    void resized() override;

private:
    StVoxProcessor& proc;
    PitchDisplay pitch;
    DynamicsDisplay gate, ess, comp;
    SpectrumDisplay shape, eq, sat;
    std::array<Display*, (int) style::Module::count> displays;
    CardRow row;
    style::Module selected = style::Module::tune;
    st::Animated fade;
    bool visible = false;
    juce::Rectangle<int> screen;
};

} // namespace stvox
