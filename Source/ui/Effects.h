#pragma once
#include "Controls.h"

namespace stvox
{

/** A time that is either a note value or free: SYNC in the corner switches, the control below follows. */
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
    void paint (juce::Graphics&) final;
    void resized() final;

protected:
    using Rows = std::vector<std::vector<juce::Component*>>;
    StVoxProcessor& proc;
    const juce::Colour colour;
    juce::Rectangle<float> picture;
    Ballistics level;
    float on = 0.0f;                 // 0..1, glides

    /** Two rows of main controls, two of quiet values and two of sends, each with two places (nullptr = empty). Called
        again whenever signature() changes. */
    virtual Rows rows() = 0;
    virtual Rows values() { return {}; }
    virtual Rows sends() = 0;
    /** Anything that decides which controls are shown. */
    virtual int signature() const { return 0; }
    virtual void refresh (double dt) = 0;
    virtual void paintPicture (juce::Graphics&, juce::Rectangle<float>) = 0;
    /** The chosen type, behind the name of the effect. */
    virtual juce::String typeName() const { return {}; }

    void setTypes (const juce::String& id, juce::StringArray names, IconTabs::Painter, const juce::String& tooltip);
    juce::Component* slider (const juce::String& id, const char* label, const char* tip);
    juce::Component* value (const juce::String& id, const char* label, const char* tip);
    /** How far the effect is ducked, at the right edge of its picture. */
    void paintDuck (juce::Graphics&, juce::Rectangle<float>, float gain) const;
    juce::Component* toggle (const juce::String& id, const char* label, const char* tip);
    TimeCell* timeCell (const juce::String& syncId, const juce::String& noteId, const juce::String& freeId, const char* label, const char* tip);

private:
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
    std::vector<std::unique_ptr<EffectPanel>> panels;      // delay, reverb, modulation, doubler
};

} // namespace stvox
