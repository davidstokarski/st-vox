#include "PluginEditor.h"

using namespace stvox;

namespace { const juce::Identifier kSection { "section" }; }

StVoxEditor::StVoxEditor (StVoxProcessor& p)
    : EditorBase (p, designWidth, designHeight), proc (p), utility (p), correction (p), harmonies (p), effects (p), footer (p), presetName (p, header)
{
    header.setProductName ("Vox");
    header.setLogoColour (st::Theme::get().silkMark);
    header.setMultiViewCallback ([this] { openMultiView(); });
    header.extendSettingsMenu = [this] (juce::PopupMenu& m)
    {
        juce::PopupMenu locks;
        locks.addSectionHeader ("Presets leave these alone");
        for (int i = 0; i < (int) Lock::count; ++i)
        {
            const auto l = (Lock) i;
            const bool closed = proc.isLocked (l);
            locks.addItem (lockName (l), true, closed, [this, l, closed] { proc.setLocked (l, ! closed); utility.refreshLocks(); });
        }
        m.addSubMenu ("Locks", locks);
        if (const int others = (int) StVoxProcessor::getAllInstances().size() - 1; others > 0)
        {
            juce::PopupMenu all;
            all.addSectionHeader ("Take over from this one");
            all.addItem (proc.isMixing() ? "Monitoring: Mixing" : "Monitoring: Tracking", [this] { proc.copyToAllInstances (Lock::monitoring); });
            all.addItem ("Key and reference pitch", [this] { proc.copyToAllInstances (Lock::key); });
            m.addSubMenu (others == 1 ? juce::String ("The other ST Vox") : "All " + juce::String (others) + " other ST Vox", all);
        }
    };

    auto& content = getContent();
    for (juce::Component* c : { (juce::Component*) &utility, (juce::Component*) &footer }) content.addAndMakeVisible (c);
    for (juce::Component* c : { (juce::Component*) &correction, (juce::Component*) &harmonies, (juce::Component*) &effects }) content.addChildComponent (c);
    footer.setBufferedToImage (true);
    header.setBufferedToImage (true);
    footer.toFront (false);
    utility.toFront (false);
    header.toFront (false);

    content.addAndMakeVisible (presetName);
    presetName.onClick = [this] { togglePresets(); };

    utility.tabs.onSelect = [this] (Section s) { showSection (s); };
    utility.onEditScale = [this] { toggleScaleEditor(); };
    viewFade.snap (1.0f);
    showSection ((Section) juce::jlimit (0, 2, (int) proc.uiState.getProperty (kSection, 0)), false);

    dim.snap (isOn (proc, ids::bypass) ? 1.0f : 0.0f);
    content.addMouseListener (this, true);         // a click elsewhere closes the popovers
    clock = std::make_unique<st::FrameClock> (content, [this] (double dt) { onFrame (dt); });
    relayout();
}

StVoxEditor::~StVoxEditor()
{
    getContent().removeMouseListener (this);
    clock.reset();
    multiView.reset();
    scaleEditor.reset();
    browser.reset();
    correction.shown (false);
    harmonies.shown (false);
}

juce::Component& StVoxEditor::view (Section s)
{
    if (s == Section::harmonies) return harmonies;
    if (s == Section::effects) return effects;
    return correction;
}

void StVoxEditor::showSection (Section s, bool animate)
{
    utility.tabs.setSelected (s, animate);
    if (s == section) return;
    if (section != Section::count) view (section).setVisible (false);
    if (section == Section::correction) correction.shown (false);
    if (section == Section::harmonies) harmonies.shown (false);
    section = s;
    proc.uiState.setProperty (kSection, (int) s, nullptr);
    if (s == Section::correction) correction.shown (true);
    if (s == Section::harmonies) harmonies.shown (true);
    viewFade.snap (animate ? 0.0f : 1.0f);
    viewFade.setTarget (1.0f);
    view (s).setAlpha (viewFade.current);
    view (s).setVisible (true);
}

void StVoxEditor::onFrame (double dt)
{
    utility.tick (dt);
    if (section == Section::correction) correction.tick (dt);
    else if (section == Section::harmonies) harmonies.tick (dt);
    else effects.tick (dt);
    if (viewFade.current < 1.0f)
    {
        viewFade.tick (dt, 18.0f);
        view (section).setAlpha (viewFade.current);
    }
    dim.setTarget (isOn (proc, ids::bypass) ? 1.0f : 0.0f);
    if (dim.tick (dt, 10.0f)) getContent().repaint (0, headerHeight, designWidth, designHeight - headerHeight - footerHeight);
    if (scaleEditor != nullptr && scaleFade.tick (dt, 16.0f)) placeScaleEditor();
    if (browser != nullptr && browserFade.tick (dt, 16.0f)) placePresets();
}

void StVoxEditor::layout (juce::Rectangle<int>)
{
    const auto all = getContent().getLocalBounds();
    utility.setBounds (0, headerHeight, designWidth, UtilityBar::height);
    const auto body = juce::Rectangle<int> (0, headerHeight + UtilityBar::height, designWidth, designHeight - headerHeight - UtilityBar::height - footerHeight);
    for (juce::Component* c : { (juce::Component*) &correction, (juce::Component*) &harmonies, (juce::Component*) &effects }) c->setBounds (body);
    footer.setBounds (all.withTop (designHeight - footerHeight));
    placeScaleEditor();
    presetName.setBounds (header.getPresetArea().translated (header.getX(), header.getY()));
    placePresets();
    if (multiView != nullptr) multiView->setBounds (all);
}

void StVoxEditor::paintBackground (juce::Graphics& g, juce::Rectangle<int> area)
{
    // static: render once per physical scale, blit afterwards
    const float pixelScale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto full = getContent().getLocalBounds();
    if (backdrop.isNull() || std::abs (pixelScale - backdropScale) > 0.01f)
    {
        backdropScale = pixelScale;
        backdrop = juce::Image (juce::Image::RGB, juce::roundToInt ((float) full.getWidth() * pixelScale), juce::roundToInt ((float) full.getHeight() * pixelScale), true);   // (its last row may be half covered)
        juce::Graphics bg (backdrop);
        bg.addTransform (juce::AffineTransform::scale (pixelScale));
        style::paintBackdrop (bg, full.toFloat());
        style::paintHeader (bg, full.toFloat().withHeight ((float) headerHeight));
    }
    g.drawImage (backdrop, area.toFloat(), juce::RectanglePlacement::stretchToFit);
}

void StVoxEditor::paintOverlay (juce::Graphics& g, juce::Rectangle<int>)
{
    // bypassed: the window dims (the footer stays bright, so Bypass is easy to find again)
    if (dim.current <= 0.001f) return;
    g.setColour (juce::Colours::black.withAlpha (0.42f * dim.current));
    g.fillRect (0, headerHeight, designWidth, designHeight - headerHeight - footerHeight);
}

//==============================================================================
void StVoxEditor::toggleScaleEditor()
{
    if (scaleEditor != nullptr) { scaleEditor.reset(); return; }
    browser.reset();
    scaleEditor = std::make_unique<ScalePopover> (proc);
    scaleEditor->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StVoxEditor> (this)] { if (safe != nullptr) safe->scaleEditor.reset(); });
    };
    getContent().addAndMakeVisible (*scaleEditor);
    scaleEditor->toFront (true);
    scaleFade.snap (0.0f);
    scaleFade.setTarget (1.0f);
    placeScaleEditor();
}

void StVoxEditor::placeScaleEditor()
{
    if (scaleEditor == nullptr) return;
    const int m = st::Popover::margin;
    const auto size = st::Popover::totalSize (ScalePopover::panelWidth, ScalePopover::panelHeight);
    const auto anchor = utility.getScaleAnchor().translated (utility.getX(), utility.getY());
    const int x = juce::jlimit (-m + 8, designWidth - size.x + m - 8, anchor.getCentreX() - size.x / 2);
    scaleEditor->setBounds (x, anchor.getBottom() - m + 8 - juce::roundToInt ((1.0f - scaleFade.current) * 10.0f), size.x, size.y);
    scaleEditor->setAlpha (scaleFade.current);
}

void StVoxEditor::togglePresets()
{
    if (browser != nullptr) { browser.reset(); return; }
    scaleEditor.reset();
    browser = std::make_unique<PresetBrowser> (proc);
    browser->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StVoxEditor> (this)] { if (safe != nullptr) safe->browser.reset(); });
    };
    getContent().addAndMakeVisible (*browser);
    browser->toFront (true);
    browserFade.snap (0.0f);
    browserFade.setTarget (1.0f);
    placePresets();
}

void StVoxEditor::placePresets()
{
    if (browser == nullptr) return;
    const auto size = st::Popover::totalSize (PresetBrowser::panelWidth, PresetBrowser::panelHeight);
    browser->setBounds (presetName.getBounds().getCentreX() - size.x / 2, headerHeight - st::Popover::margin + 2 - juce::roundToInt ((1.0f - browserFade.current) * 10.0f), size.x, size.y);
    browser->setAlpha (browserFade.current);
}

void StVoxEditor::mouseDown (const juce::MouseEvent& e)
{
    auto inside = [&e] (juce::Component* c) { return c != nullptr && (e.eventComponent == c || c->isParentOf (e.eventComponent)); };
    if (scaleEditor != nullptr && ! inside (scaleEditor.get()) && ! inside (&utility)) scaleEditor.reset();
    // the arrows beside the name step through the presets while the list is open
    if (browser != nullptr && ! inside (browser.get()) && ! inside (&header) && ! inside (&presetName)) browser.reset();
}

void StVoxEditor::openMultiView()
{
    if (multiView != nullptr) { multiView.reset(); return; }
    st::MultiView::Options o;
    o.leftmostKind = "ST Vox";
    multiView = std::make_unique<st::MultiView> (proc, o);
    multiView->onClose = [this]
    {
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<StVoxEditor> (this)] { if (safe != nullptr) safe->multiView.reset(); });
    };
    getContent().addAndMakeVisible (*multiView);
    multiView->setBounds (getContent().getLocalBounds());
    multiView->toFront (true);
}
