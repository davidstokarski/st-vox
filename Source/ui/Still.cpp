#include "Still.h"

namespace stvox
{

juce::Point<float> pixelPhase (const juce::Component& c, float scale)
{
    // up to the window, or to the component whose image this is painted into
    auto* top = &c;
    while (top->getParentComponent() != nullptr
           && (top->getCachedComponentImage() == nullptr || dynamic_cast<StillImage*> (top->getCachedComponentImage()) != nullptr)) top = top->getParentComponent();
    const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
    if (top == &c || own <= 0.0f) return {};
    const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale * juce::Component::getApproximateScaleFactorForComponent (top) / own);
    auto part = [] (float v) { const float f = v - std::floor (v); return f < 0.002f || f > 0.998f ? 0.0f : f; };
    return { part (p.x), part (p.y) };
}

void StillPicture::paint (juce::Graphics& g, const juce::Component& owner, juce::Rectangle<int> area, const Key& key, const std::function<void (juce::Graphics&)>& draw)
{
    if (area.isEmpty() || ! g.clipRegionIntersects (area)) return;
    const juce::Graphics::ScopedSaveState state (g);
    if (paintWithoutPictures) { draw (g); return; }
    const float wanted = g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto where = pixelPhase (owner, wanted);
    if (! known.has_value() || ! (*known == key) || area != keptArea || std::abs (wanted - scale) > 0.001f || where.getDistanceFrom (phase) > 0.01f)
    {
        image = {};
        known = key;
        keptArea = area;
        scale = wanted;
        phase = where;
        draw (g);
        return;
    }
    const auto pixels = (area.toFloat() * scale + phase).getSmallestIntegerContainer();
    const auto place = juce::AffineTransform::scale (scale).translated (phase - pixels.getPosition().toFloat());
    if (image.isNull())
    {
        image = juce::Image (juce::Image::ARGB, pixels.getWidth(), pixels.getHeight(), true);
        juce::Graphics into (image);
        into.addTransform (place);
        draw (into);
    }
    g.setOpacity (1.0f);
    g.drawImageTransformed (image, juce::AffineTransform::translation (st::paint::pastThePixel, st::paint::pastThePixel).followedBy (place.inverted()));
}

bool StillImage::invalidate (const juce::Rectangle<int>& area)
{
    valid.subtract (onPixels (area));
    changed = true;
    return true;
}

void StillImage::paint (juce::Graphics& g)
{
    if (paintWithoutPictures) { owner.paintEntireComponent (g, false); return; }
    const float wanted = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto where = pixelPhase (owner, wanted);
    if (std::abs (wanted - scale) > 0.001f || where.getDistanceFrom (phase) > 0.01f)
    {
        scale = wanted;
        phase = where;
        valid.clear();
        changed = true;
    }
    const auto all = onPixels (owner.getLocalBounds());
    if (image.isValid() && image.getBounds() != all) { image = {}; changed = true; }
    if (changed)
    {
        changed = false;
        owner.paintEntireComponent (g, false);
        return;
    }
    if (all.isEmpty()) return;
    if (image.isNull())
    {
        image = juce::Image (juce::Image::ARGB, all.getWidth(), all.getHeight(), true, *g.getInternalContext().getPreferredImageTypeForTemporaryImages());
        image.setBackupEnabled (false);
        valid.clear();
    }
    // the graphics device that held the image has gone (Windows)
    if (auto data = image.getPixelData())
        if (auto* backup = data->getBackupExtensions(); backup != nullptr && backup->needsBackup() && ! backup->canBackup()) valid.clear();
    if (! valid.containsRectangle (all))
    {
        juce::Graphics into (image);
        auto& context = into.getInternalContext();
        for (const auto& r : valid) context.excludeClipRectangle (r);
        context.setFill (juce::Colours::transparentBlack);
        context.fillRect (all, true);
        context.setFill (juce::Colours::black);
        into.addTransform (juce::AffineTransform::scale (scale).translated (phase));
        owner.paintEntireComponent (into, true);
        valid = all;
    }
    const juce::Graphics::ScopedSaveState state (g);
    g.setColour (juce::Colours::black.withAlpha (owner.getAlpha()));
    g.addTransform (juce::AffineTransform::translation (st::paint::pastThePixel - phase.x, st::paint::pastThePixel - phase.y).scaled (1.0f / scale));
    g.drawImageAt (image, 0, 0);
}

} // namespace stvox
