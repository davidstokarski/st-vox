#include "Still.h"

namespace stvox
{

juce::Point<float> pixelPhase (const juce::Component& c, float scale)
{
    auto* top = c.getParentComponent();
    while (top != nullptr && top->getParentComponent() != nullptr
           && (top->getCachedComponentImage() == nullptr || dynamic_cast<StillImage*> (top->getCachedComponentImage()) != nullptr)) top = top->getParentComponent();
    const float own = juce::Component::getApproximateScaleFactorForComponent (&c);
    if (top == nullptr || own <= 0.0f) return {};
    const auto p = top->getLocalPoint (&c, juce::Point<float>()) * (scale * juce::Component::getApproximateScaleFactorForComponent (top) / own);
    auto part = [] (float v) { const float f = std::round ((v - std::floor (v)) * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
    return { part (p.x), part (p.y) };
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
    if (std::abs (wanted - scale) > 0.001f || where != phase)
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
    g.addTransform (juce::AffineTransform::translation (-phase.x, -phase.y).scaled (1.0f / scale));
    g.drawImageAt (image, 0, 0);
}

} // namespace stvox
