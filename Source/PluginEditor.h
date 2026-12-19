#pragma once
#include "PluginProcessor.h"
#include "ui/Correction.h"
#include "ui/Harmonies.h"
#include "ui/Effects.h"
#include "ui/Utility.h"
#include "ui/Presets.h"

class StVoxEditor : public st::EditorBase
{
public:
    explicit StVoxEditor (StVoxProcessor&);
    ~StVoxEditor() override;

    static constexpr int designWidth = 1100, designHeight = 700, footerHeight = stvox::StatusBar::height;

    void showSection (stvox::Section, bool animate = true);
    void openPresets() { if (browser == nullptr) togglePresets(); }
    stvox::PresetBrowser* getPresetBrowser() noexcept { return browser.get(); }
    void openScaleEditor() { if (scaleEditor == nullptr) toggleScaleEditor(); }
    stvox::CorrectionView& getCorrection() noexcept { return correction; }
    stvox::HarmoniesView& getHarmonies() noexcept { return harmonies; }
    using st::EditorBase::getContent;
    stvox::UtilityBar& getUtility() noexcept { return utility; }
    st::HeaderBar& getHeader() noexcept { return header; }
    void openMultiView();
    /** Recording / tests: stops the display clock; frames are then advanced with stepFrame (deterministic). */
    void driveFramesManually() { clock.reset(); }
    void stepFrame (double dt) { onFrame (dt); }

    void mouseDown (const juce::MouseEvent&) override;

private:
    StVoxProcessor& proc;
    stvox::UtilityBar utility;
    stvox::CorrectionView correction;
    stvox::HarmoniesView harmonies;
    stvox::EffectsView effects;
    stvox::StatusBar footer;
    stvox::PresetName presetName;
    std::unique_ptr<stvox::ScalePopover> scaleEditor;
    std::unique_ptr<stvox::PresetBrowser> browser;
    std::unique_ptr<st::MultiView> multiView;
    stvox::Section section = stvox::Section::count;
    st::Animated scaleFade, browserFade, dim, viewFade;
    std::unique_ptr<st::FrameClock> clock;
    juce::Image backdrop;
    float backdropScale = 0.0f;

    juce::Component& view (stvox::Section);
    void layout (juce::Rectangle<int> body) override;
    void paintBackground (juce::Graphics&, juce::Rectangle<int> area) override;
    void paintOverlay (juce::Graphics&, juce::Rectangle<int> area) override;
    void onFrame (double dt);
    void toggleScaleEditor();
    void placeScaleEditor();
    void togglePresets();
    void placePresets();
};
