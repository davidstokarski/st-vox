#pragma once
#include "Common.h"

namespace stvox
{

/** Preset favourites of this user: every ST Vox window in every project shares them. */
struct Favorites
{
    static bool contains (const st::PresetManager::Preset&);
    static void set (const st::PresetManager::Preset&, bool);
    /** Tests keep theirs here instead of in the user's settings. */
    static juce::PropertySet* testStore;
};

/** The preset list: search on top, categories on the left, presets on the right. A click loads and the list stays open, so
    presets can be compared while the song plays; arrow keys step, typing searches, Return closes. */
class PresetBrowser : public st::Popover, private juce::ChangeListener, private juce::KeyListener
{
public:
    static constexpr int panelWidth = 560, panelHeight = 428;
    explicit PresetBrowser (StVoxProcessor&);
    ~PresetBrowser() override;

    void setSearch (const juce::String& text) { search.setText (text, juce::dontSendNotification); refilter(); }
    void showGroup (const juce::String& name);
    /** What the list shows right now (indices into PresetManager::getPresets). */
    const std::vector<int>& getShown() const noexcept { return shown; }
    void step (int delta);

    bool keyPressed (const juce::KeyPress&) override;

private:
    struct Groups : juce::Component
    {
        explicit Groups (PresetBrowser& b) : owner (b) {}
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        juce::Rectangle<int> row (int) const;
        int rowAt (juce::Point<int>) const;
        PresetBrowser& owner;
        int hover = -1;
    };
    struct List : juce::Component
    {
        static constexpr int rowHeight = 27;
        explicit List (PresetBrowser& b) : owner (b) {}
        void paint (juce::Graphics&) override;
        void mouseMove (const juce::MouseEvent&) override;
        void mouseExit (const juce::MouseEvent&) override { hover = -1; repaint(); }
        void mouseDown (const juce::MouseEvent&) override;
        void mouseDoubleClick (const juce::MouseEvent&) override;
        void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
        float limit() const { return juce::jmax (0.0f, (float) ((int) owner.shown.size() * rowHeight - getHeight())); }
        int rowAt (float y) const;
        bool onStar (juce::Point<float> p) const { return p.x > (float) getWidth() - 40.0f; }
        void reveal (int row);
        /** Scrolls the loaded preset into the middle. */
        void centreCurrent();
        PresetBrowser& owner;
        int hover = -1;
        float scroll = 0.0f;
    };

    StVoxProcessor& proc;
    juce::TextEditor search;
    juce::StringArray groups;                  // "All", "Favorites", the factory categories, "My presets"
    int group = 0;
    std::vector<int> shown;
    std::vector<bool> starred;                 // by preset index
    Groups groupList { *this };
    List list { *this };

    bool searching() const { return search.getText().trim().isNotEmpty(); }
    void rebuild();
    void refilter();
    void choose (int row);
    void star (int row);
    void showMenu (int row);
    void layoutContent (juce::Rectangle<int>) override;
    void paintContent (juce::Graphics&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    bool keyPressed (const juce::KeyPress&, juce::Component*) override;
};

/** Lies over the preset name in the header: a click opens the browser, a right-click the shell's own menu. */
class PresetName : public juce::Component, public juce::SettableTooltipClient
{
public:
    PresetName (StVoxProcessor&, st::HeaderBar&);
    std::function<void()> onClick;
    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    st::HeaderBar& header;
};

} // namespace stvox
