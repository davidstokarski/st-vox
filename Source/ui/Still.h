#pragma once
#include "Common.h"

// What stands still while something beside or behind it moves is drawn from pictures. On a Mac all that lies between two things
// that moved is painted again with them, so a meter at the top and a picture at the bottom of the window have everything in
// between drawn on every frame.
namespace stvox
{

/** For tests: everything is painted directly, as if there were no pictures. */
inline bool paintWithoutPictures = false;

/** Where a component's top left falls between two pixels of the screen, at `scale` of them to a px of its own. Inside a component
    that JUCE keeps as an image: of that image. */
juce::Point<float> pixelPhase (const juce::Component&, float scale);

/** A picture of something that stands still, for contents that depend on a few numbers and a text. Like st::StillPicture: while
    they change, and in the first frame after that, it is painted directly. Unlike that one it also lies exactly on the pixels
    inside a component that JUCE keeps as an image (the miniatures on the cards), and costs nothing outside of what is drawn. */
class StillPicture
{
public:
    struct Key { std::vector<float> numbers; juce::String text; bool operator== (const Key&) const = default; };

    /** `draw` paints the content, in the owner's coordinates, inside `area`. */
    void paint (juce::Graphics&, const juce::Component& owner, juce::Rectangle<int> area, const Key&, const std::function<void (juce::Graphics&)>& draw);
    void release() { image = {}; known.reset(); }

private:
    std::optional<Key> known;
    juce::Rectangle<int> keptArea;
    juce::Point<float> phase;
    float scale = 0.0f;
    juce::Image image;
};

/** Keeps a component and all in it as an image, like setBufferedToImage(), with two differences: the image lies exactly on the
    pixels of the screen, so at no size of the window does anything look softer than without it, and while something in the
    component changes with every frame it is painted directly (an image for one frame costs more than it saves). */
class StillImage : public juce::CachedComponentImage
{
public:
    /** The component owns it. */
    static void keep (juce::Component& c) { c.setCachedComponentImage (new StillImage (c)); }

    void paint (juce::Graphics&) override;
    bool invalidateAll() override { valid.clear(); changed = true; return true; }
    bool invalidate (const juce::Rectangle<int>& area) override;
    void releaseResources() override { image = {}; }

private:
    explicit StillImage (juce::Component& c) : owner (c) {}

    juce::Component& owner;
    juce::Image image;
    juce::RectangleList<int> valid;            // in pixels of the image
    float scale = 1.0f;
    juce::Point<float> phase;
    bool changed = true;                       // since it was painted last

    juce::Rectangle<int> onPixels (juce::Rectangle<int> r) const { return (r.toFloat() * scale + phase).getSmallestIntegerContainer(); }
};

} // namespace stvox
