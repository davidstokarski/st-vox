#pragma once
#include "Controls.h"

namespace stvox
{

/** The graphite of a section: a touch lighter at the top than the backdrop around it. */
void paintDisplay (juce::Graphics&, juce::Rectangle<float>);

/** Something that stands still behind moving pictures: drawn once into an image. */
struct StaticLayer : juce::Component
{
    explicit StaticLayer (std::function<void (juce::Graphics&, juce::Rectangle<float>)> f, bool opaque = false) : draw (std::move (f))
    {
        setInterceptsMouseClicks (false, false);
        setOpaque (opaque);
        setBufferedToImage (true);
    }
    void paint (juce::Graphics& g) override { draw (g, getLocalBounds().toFloat()); }
    std::function<void (juce::Graphics&, juce::Rectangle<float>)> draw;
};

/** A time that is either a note value or free: Sync in the corner switches, the control below follows. */
class TimeCell : public juce::Component
{
public:
    TimeCell (StVoxProcessor&, const juce::String& syncId, const juce::String& noteId, const juce::String& freeId,
              const juce::String& label, const juce::String& tooltip);
    void refresh();
    void resized() override;

private:
    struct SyncTag : st::ParameterControl
    {
        SyncTag (StVoxProcessor&, const juce::String& id);
        void paint (juce::Graphics&) override;
        void mouseEnter (const juce::MouseEvent&) override { repaint(); }
        void mouseExit (const juce::MouseEvent&) override { repaint(); }
        void mouseUp (const juce::MouseEvent&) override;
        bool on() const { return normValue >= 0.5f; }
    };
    FillSlider free;
    ChoiceBox note;
    SyncTag sync;
    bool synced = false;
};

/** One effect. All four share one skeleton, so that a row means the same in every column: name and switch, types as drawn
    symbols, a live picture, up to four main controls, quiet values that are set once, and what is sent where. */
class EffectPanel : public juce::Component
{
public:
    static constexpr int pad = 8;
    EffectPanel (StVoxProcessor&, const juce::String& title, const juce::String& onId, juce::Colour);
    void tick (double dt);
    void resized() final;
    /** Card, name, divider and the well of the picture. The view draws them into its ground, as they rarely change. */
    void paintFrame (juce::Graphics&) const;
    std::function<void()> onFrameChange;

protected:
    using Rows = std::vector<std::vector<juce::Component*>>;
    StVoxProcessor& proc;
    const juce::Colour colour;
    Ballistics level;
    float on = 0.0f;                 // 0..1, glides

    /** Two rows of main controls, two of quiet values and two of sends, each with two places (nullptr = empty). Called
        again whenever signature() changes. */
    virtual Rows rows() = 0;
    virtual Rows values() { return {}; }
    virtual Rows sends() = 0;
    /** Anything that decides which controls are shown. */
    virtual int signature() const { return 0; }
    /** Moves the picture on and hands everything it shows to changed(). */
    virtual void refresh (double dt) = 0;
    /** Draws into the whole well. The panel dims a switched off effect. */
    virtual void paintPicture (juce::Graphics&, juce::Rectangle<float> well) = 0;
    /** The chosen type, behind the name of the effect. */
    virtual juce::String typeName() const { return {}; }

    void setTypes (const juce::String& id, juce::StringArray names, IconTabs::Painter, const juce::String& tooltip);
    juce::Component* slider (const juce::String& id, const char* label, const char* tip);
    juce::Component* value (const juce::String& id, const char* label, const char* tip);
    /** The numbers a picture is drawn from: it is painted again only when one of them moves. */
    void changed (std::initializer_list<float> numbers);
    /** The length of the effect in the picture's corner. */
    static void paintLength (juce::Graphics&, juce::Rectangle<float> well, const juce::String& value, const juce::String& unit);
    /** How far the effect is ducked, at the right edge of its picture: rises while the lead sings. */
    void paintDuck (juce::Graphics&, juce::Rectangle<float> well) const;
    void refreshDuck (const juce::String& id, float gain, double dt);
    /** 0.88 in silence, 1 while the effect sounds; switched off it rests at 1 under the dimming. */
    float glowing (float top) const { return 1.0f - 0.12f * on * (1.0f - level.norm (-50.0f, top)); }
    /** False once nothing has come out of the effect for a while: what moves on its own then rests. True at first, for a second. */
    bool sounds (double dt) { heard = level.db > -70.0f ? 1.0f : juce::jmax (0.0f, heard - (float) dt); return heard > 0.0f; }
    float heard = 1.0f;
    st::Animated duckShown;          // its bar
    float ducked = 0.0f;
    juce::Component* toggle (const juce::String& id, const char* label, const char* tip);
    TimeCell* timeCell (const juce::String& syncId, const juce::String& noteId, const juce::String& freeId, const char* label, const char* tip);

private:
    struct Picture : juce::Component
    {
        explicit Picture (EffectPanel& p) : panel (p) { setInterceptsMouseClicks (false, false); }
        void paint (juce::Graphics&) override;
        EffectPanel& panel;
    };
    Picture picture { *this };
    std::vector<float> drawn;
    bool placed = false;
    void frameChanged() { if (onFrameChange) onFrameChange(); }
    float dimmed() const { return 0.5f + 0.5f * on; }
    juce::String title, onId;
    TogglePill power;
    std::unique_ptr<IconTabs> type;
    std::vector<std::unique_ptr<juce::Component>> owned;
    std::vector<TimeCell*> timeCells;
    juce::Rectangle<int> mix;
    int lastSignature = -1;
};

/** Delay, reverb, modulation and doubler side by side. */
class EffectsView : public juce::Component
{
public:
    explicit EffectsView (StVoxProcessor&);
    void tick (double dt);
    void shown (bool) {}
    void resized() override;

private:
    StaticLayer ground { [this] (juce::Graphics& g, juce::Rectangle<float> r) { paintGround (g, r); }, true };
    std::vector<std::unique_ptr<EffectPanel>> panels;      // delay, reverb, modulation, doubler
    void paintGround (juce::Graphics&, juce::Rectangle<float>) const;
};

} // namespace stvox
