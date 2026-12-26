// The live displays: what is left out or kept from one frame to the next must not show.
//   raster     the pictures of the displays against the plain way to write them (PlainRaster.h), on many random inputs
//   window     what is kept on the screen against all of it drawn anew, on every page; nothing is drawn in silence
//   --raster-cost    what the parts of a picture cost, now and the plain way
#include "PluginEditor.h"
#include "PlainRaster.h"
#include "DisplayTests.h"
#include "Voice.h"
#include <st_shell/testing/st_test_app.h>
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_pictures.h>
#if JUCE_MAC
 #include <libproc.h>
 #include <unistd.h>
#endif

using namespace stvox;

namespace
{
using Columns = std::vector<float>;

/** A component somewhere in a window, at a size of the window that puts it between two device pixels. */
struct Place
{
    juce::Component window, owner;
    float scale;
    Place (juce::Rectangle<int> bounds, float zoom, float screen) : scale (zoom * screen)
    {
        window.setBounds (0, 0, 1000, 700);
        window.addAndMakeVisible (owner);
        owner.setBounds (bounds);
        owner.setTransform (juce::AffineTransform::scale (zoom));
    }
};

struct Scene
{
    struct Item { enum { body, line, glow, bar, upright } kind; Columns y, z, across; float thickness = 1.0f, blur = 1.0f, alpha = 1.0f, alpha2 = 1.0f, from = 0.0f, to = 1.0f; juce::Colour colour; juce::Rectangle<float> box; };
    std::vector<Item> items;
    juce::Range<float> used;
};

juce::Colour rowColour (float y) { return juce::Colour::fromFloatRGBA (0.1f + 0.0001f * y, 0.09f, 0.12f - 0.0001f * y, 1.0f); }

/** One curve per column: smooth, steep, jumping, level or beyond the edges. */
Columns randomCurve (juce::Random& r, int n, float tall)
{
    Columns y ((size_t) n);
    const int kind = r.nextInt (5);
    const float middle = tall * (0.15f + 0.7f * r.nextFloat()), depth = tall * (kind == 1 ? 0.9f : 0.3f) * r.nextFloat(), rate = (kind == 1 ? 0.3f : 0.03f) * r.nextFloat() + 0.002f;
    float at = middle;
    for (int i = 0; i < n; ++i)
    {
        if (kind == 2 && r.nextInt (60) == 0) at = tall * (1.2f * r.nextFloat() - 0.1f);
        y[(size_t) i] = kind == 3 ? middle : kind == 4 ? middle + r.nextFloat() * 4.0f : at + depth * std::sin (rate * (float) i + (kind == 1 ? 3.0f * std::sin (0.011f * (float) i) : 0.0f));
    }
    return y;
}

/** How strongly each column shows: everywhere, fading at the ends, in pieces, dotted or nowhere. */
Columns randomAcross (juce::Random& r, int n)
{
    Columns a ((size_t) n, 1.0f);
    const int kind = r.nextInt (6);
    bool there = r.nextBool();
    for (int i = 0; i < n; ++i)
    {
        const float x = (float) i / (float) n;
        if (kind == 1) a[(size_t) i] = juce::jlimit (0.0f, 1.0f, 6.0f * juce::jmin (x, 1.0f - x));
        if (kind == 2) { if (r.nextInt (50) == 0) there = ! there; a[(size_t) i] = there ? 1.0f : 0.0f; }
        if (kind == 3) a[(size_t) i] = juce::jlimit (0.0f, 1.0f, 1.6f - std::abs (std::fmod ((float) i, 9.0f) - 4.5f));
        if (kind == 4) a[(size_t) i] = x < 0.3f || x > 0.7f ? 0.0f : 0.5f + 0.5f * std::sin (20.0f * x);
        if (kind == 5) a[(size_t) i] = 0.4f * r.nextFloat();
    }
    return a;
}

Scene randomScene (juce::Random& r, int n, float wide, float tall)
{
    Scene s;
    const juce::Colour colours[] = { juce::Colour (0xffe9e2d6), juce::Colour (0xff9d7bff), juce::Colour (0xff8d8b96) };
    for (int k = 2 + r.nextInt (5); --k >= 0;)
    {
        Scene::Item i;
        const int kind = r.nextInt (10);
        i.kind = kind < 3 ? Scene::Item::body : kind < 7 ? Scene::Item::line : kind == 7 ? Scene::Item::glow : kind == 8 ? Scene::Item::bar : Scene::Item::upright;
        i.y = randomCurve (r, n, tall);
        i.z = randomCurve (r, n, tall);
        if (r.nextBool()) std::fill (i.z.begin(), i.z.end(), tall + 6.0f);
        i.across = randomAcross (r, n);
        i.thickness = i.kind == Scene::Item::glow ? 2.0f + 4.0f * r.nextFloat() : 0.5f + 1.6f * r.nextFloat();
        i.blur = 2.0f + 3.0f * r.nextFloat();
        i.alpha = r.nextFloat();
        i.alpha2 = r.nextFloat() * 0.3f;
        i.from = tall * 0.2f * r.nextFloat();
        i.to = tall * (0.4f + 0.7f * r.nextFloat());
        i.colour = colours[r.nextInt (3)];
        i.box = { wide * r.nextFloat(), tall * r.nextFloat(), 4.0f + 90.0f * r.nextFloat(), 3.0f + 30.0f * r.nextFloat() };
        switch (i.kind)
        {
            case Scene::Item::body:    ColumnRaster::include (s.used, i.y, i.across, 2.0f); ColumnRaster::include (s.used, i.z, i.across, 2.0f); break;
            case Scene::Item::line:    ColumnRaster::include (s.used, i.y, i.across, 2.0f + i.thickness); break;
            case Scene::Item::glow:    ColumnRaster::include (s.used, i.y, i.across, ColumnRaster::glowRoom (i.thickness, i.blur)); break;
            case Scene::Item::bar:     s.used = s.used.isEmpty() ? juce::Range<float> (i.box.getY() - 1.0f, i.box.getBottom() + 1.0f) : s.used.getUnionWith ({ i.box.getY() - 1.0f, i.box.getBottom() + 1.0f }); break;
            case Scene::Item::upright: s.used = s.used.isEmpty() ? juce::Range<float> (i.from, i.to) : s.used.getUnionWith ({ i.from, i.to }); break;
        }
        s.items.push_back (std::move (i));
    }
    return s;
}

template <typename Raster>
void write (Raster& raster, const Scene::Item& i)
{
    switch (i.kind)
    {
        case Scene::Item::body:    raster.body (i.y, i.z, i.colour, i.alpha2, i.from, i.alpha2 * 0.2f, i.to, i.across); break;
        case Scene::Item::line:    raster.line (i.y, i.thickness, i.colour, i.alpha, i.across); break;
        case Scene::Item::glow:    raster.glow (i.y, i.thickness, i.blur, i.colour, i.alpha * 0.4f, i.across); break;
        case Scene::Item::bar:     raster.bar (i.box, 4.0f, i.colour, i.alpha2, i.alpha, i.across); break;
        case Scene::Item::upright: raster.upright (i.box.getX(), i.from, i.to, i.alpha2); break;
    }
}

juce::Image canvas (const Place& p)
{
    const auto size = (p.owner.getLocalBounds().toFloat() * p.scale).getSmallestIntegerContainer();
    return { juce::Image::ARGB, size.getWidth() + 2, size.getHeight() + 2, true };
}

template <typename Draw>
void onto (juce::Image& image, const Place& p, Draw&& draw)
{
    juce::Graphics g (image);
    const auto corner = p.window.getLocalPoint (&p.owner, juce::Point<float>()) * (p.scale / p.owner.getTransform().getScaleFactor());
    g.addTransform (juce::AffineTransform::scale (p.scale).translated (corner.x - std::floor (corner.x), corner.y - std::floor (corner.y)));
    draw (g);
}

/** The largest difference of a colour, and how many pixels differ by more than 2. */
std::pair<int, int> difference (const juce::Image& a, const juce::Image& b)
{
    const juce::Image::BitmapData x (a, juce::Image::BitmapData::readOnly), y (b, juce::Image::BitmapData::readOnly);
    int most = 0, count = 0;
    for (int row = 0; row < juce::jmin (x.height, y.height); ++row)
        for (int i = 0; i < juce::jmin (x.width, y.width); ++i)
        {
            const auto *p = x.getPixelPointer (i, row), *q = y.getPixelPointer (i, row);
            int here = 0;
            for (int c = 0; c < x.pixelStride; ++c) here = juce::jmax (here, std::abs ((int) p[c] - (int) q[c]));
            most = juce::jmax (most, here);
            count += here > 2 ? 1 : 0;
        }
    return { most, count };
}
}

void testRaster (const std::function<void (bool, const juce::String&)>& check)
{
    std::cout << "\nPictures of the displays against the plain way to write them\n";
    juce::Random r (7);
    int most = 0, frames = 0;
    for (const auto& [zoom, screen] : { std::pair (1.0f, 2.0f), std::pair (0.75f, 2.0f), std::pair (1.0f, 1.0f), std::pair (0.9f, 1.0f), std::pair (1.25f, 1.6f), std::pair (0.75f, 1.0f), std::pair (1.4f, 2.0f) })
        for (int round = 0; round < 24; ++round)
        {
            Place place ({ r.nextInt (30), r.nextInt (30), 180 + r.nextInt (420), 60 + r.nextInt (240) }, zoom, screen);
            const float wide = (float) place.owner.getWidth(), tall = (float) place.owner.getHeight();
            ColumnRaster now;
            plain::ColumnRaster before;
            float grid = 40.0f;
            Scene scene;
            // in every other round all rows are said to move: the image then stays where it is, and what is the same again is left in it
            const bool allRows = round % 2 == 1;
            // a few frames in a row: the ground gets its own picture in the second, and changes now and then
            for (int frame = 0; frame < 9; ++frame, ++frames)
            {
                if (frame == 5) grid = 55.0f;
                now.invalidate();
                before.invalidate();
                now.wholePicture = frame == 7;
                auto a = canvas (place), b = canvas (place);
                onto (a, place, [&] (juce::Graphics& g) { before.begin (g, place.owner); });
                onto (b, place, [&] (juce::Graphics& g) { now.begin (g, place.owner); });
                const auto level = Columns ((size_t) now.size(), grid), all = Columns ((size_t) now.size(), 1.0f);
                auto ground = [&] (auto& raster) { raster.backdrop (rowColour, 37.3f, [] (float y) { return rowColour (y).brighter (0.2f); }); raster.line (level, 0.7f, juce::Colours::white, 0.1f, all); };
                if (frame != 4) scene = randomScene (r, now.size(), wide, tall);
                ground (before);
                if (now.ground ({ grid })) ground (now);
                now.moving (allRows ? juce::Range<float> (0.0f, tall) : scene.used);
                for (const auto& i : scene.items) { write (before, i); write (now, i); }
                now.end();
                onto (a, place, [&] (juce::Graphics& g) { before.draw (g); });
                onto (b, place, [&] (juce::Graphics& g) { now.draw (g); });
                const auto [worst, count] = difference (a, b);
                most = juce::jmax (most, worst);
                if (worst > 0)
                {
                    juce::String kinds;
                    for (const auto& i : scene.items) kinds << (int) i.kind << " ";
                    check (false, "raster at " + juce::String (place.scale) + ", round " + juce::String (round) + ", frame " + juce::String (frame) + ": off by " + juce::String (worst) + " in " + juce::String (count) + " pixels (" + kinds + ")");
                }
            }
        }
    std::cout << "  " << frames << " pictures, largest difference " << most << " of 255\n";
}

//==============================================================================
namespace
{
/** What is on the screen: the parts of the window that asked for it are drawn again, the others stay as they were. */
class Screen : public juce::CachedComponentImage
{
public:
    Screen (juce::Component& c, float s) : owner (c), scale (s), image (juce::Image::ARGB, juce::roundToInt ((float) c.getWidth() * s), juce::roundToInt ((float) c.getHeight() * s), true) { invalidateAll(); }

    bool invalidateAll() override { return invalidate (owner.getLocalBounds()); }
    bool invalidate (const juce::Rectangle<int>& area) override { old.add ((area.toFloat() * scale).getSmallestIntegerContainer()); return true; }
    void releaseResources() override {}
    void paint (juce::Graphics& g) override { owner.paintEntireComponent (g, false); }

    /** Draws what asked for it. Returns false if nothing did. */
    bool update()
    {
        old.clipTo (image.getBounds());
        if (old.isEmpty()) return false;
        juce::Graphics g (image);
        g.reduceClipRegion (old);
        old.clear();
        g.addTransform (juce::AffineTransform::scale (scale));
        owner.paintEntireComponent (g, true);
        return true;
    }

    juce::Component& owner;
    const float scale;
    juce::Image image;
    juce::RectangleList<int> old;
};

template <typename Type>
void every (juce::Component& root, const std::function<void (Type&)>& fn)
{
    if (auto* t = dynamic_cast<Type*> (&root)) fn (*t);
    for (auto* c : juce::Array<juce::Component*> (root.getChildren())) every<Type> (*c, fn);
}

struct TestWindow
{
    StVoxProcessor& p;
    std::unique_ptr<juce::AudioProcessorEditor> owned;
    StVoxEditor* e = nullptr;
    Screen* screen = nullptr;                   // the editor owns it
    juce::AudioBuffer<float> song = TestVoice::phrase (48000.0, { 57, 59, 60, 64, 62, 57, 0, 55, 57, 60, 67, 64, 62, 60, 59, 57, 0 }, 0.42, 28.0, 38.0, true);
    int at = 0;

    explicit TestWindow (StVoxProcessor& processor) : p (processor) {}

    void open (float size, float pixels)
    {
        owned.reset (p.createEditor());
        e = dynamic_cast<StVoxEditor*> (owned.get());
        e->driveFramesManually();
        resize (size, pixels);
        e->setVisible (true);
    }

    void resize (float size, float pixels)
    {
        auto even = [size] (int v) { return 2 * juce::roundToInt ((float) v * size * 0.5f); };          // a window ends on a whole pixel
        e->setSize (even (StVoxEditor::designWidth), even (StVoxEditor::designHeight));
        screen = new Screen (*e, pixels);
        e->setCachedComponentImage (screen);
    }

    /** Some frames with singing or silence. Returns how many of them had anything to draw. */
    int play (int frames, bool sings = true)
    {
        int drawn = 0;
        juce::AudioBuffer<float> block (2, 400);
        juce::MidiBuffer midi;
        for (int f = 0; f < frames; ++f)
        {
            block.clear();
            if (sings) for (int i = 0; i < 400; ++i) { for (int c = 0; c < 2; ++c) block.setSample (c, i, song.getSample (c, at)); at = (at + 1) % song.getNumSamples(); }
            for (int k = 0; k < 2; ++k) { p.processBlock (block, midi); if (! sings) block.clear(); }
            e->stepFrame (800.0 / 48000.0);
            drawn += screen->update() ? 1 : 0;
        }
        return drawn;
    }

    /** What is on the screen against the same drawn anew without anything that is kept: the largest difference, and the number of
        pixels that are off by more than `fine`. */
    std::pair<int, int> compare (int fine)
    {
        const auto kept = screen->image.createCopy();
        every<Display> (*e, [] (Display& d) { d.forgetPictures(); });
        paintWithoutPictures = true;
        juce::Image anew (juce::Image::ARGB, kept.getWidth(), kept.getHeight(), true);
        {
            juce::Graphics g (anew);
            g.addTransform (juce::AffineTransform::scale (screen->scale));
            e->paintEntireComponent (g, true);
        }
        paintWithoutPictures = false;
        const juce::Image::BitmapData x (kept, juce::Image::BitmapData::readOnly), y (anew, juce::Image::BitmapData::readOnly);
        int most = 0, count = 0;
        where = {};
        for (int row = 0; row < juce::jmin (x.height, y.height); ++row)
            for (int i = 0; i < juce::jmin (x.width, y.width); ++i)
            {
                const auto a = x.getPixelColour (i, row), b = y.getPixelColour (i, row);
                const int here = juce::jmax (std::abs (a.getRed() - b.getRed()), std::abs (a.getGreen() - b.getGreen()), std::abs (a.getBlue() - b.getBlue()));
                most = juce::jmax (most, here);
                if (here <= fine) continue;
                ++count;
                where = where.isEmpty() ? juce::Rectangle<int> (i, row, 1, 1) : where.getUnion ({ i, row, 1, 1 });
            }
        if (count > 0) st::testing::saveDifference (kept, anew, where.getCentre(), "window");
        rounding = st::testing::onlyRounding (count, kept, anew);
        return { most, count };
    }
    juce::Rectangle<int> where;                 // of the last difference
    bool rounding = true;                       // the last difference was no more than that
};
}

void testWindow (const std::function<void (bool, const juce::String&)>& check)
{
    std::cout << "\nThe window drawn in parts against all of it drawn anew, and its rest in silence\n";
    auto p = std::make_unique<StVoxProcessor>();
    p->setPlayConfigDetails (2, 2, 48000.0, 400);
    p->prepareToPlay (48000.0, 400);
    auto set = [&] (const juce::String& id, float plain) { auto& prm = p->param (id); prm.setValueNotifyingHost (prm.convertTo0to1 (plain)); };
    auto setAll = [&]
    {
        set (ids::tuneOn, 1.0f);           set (ids::tuneSpeed, 62.0f);      set (ids::scale, 2.0f);       set (ids::root, 9.0f);
        set (ids::gateOpen, -38.0f);       set (ids::gateClose, -46.0f);     set (ids::shapeAmount, 80.0f); set (ids::shapeDynamic, 45.0f);
        set (ids::essAmount, 55.0f);       set (ids::eq (0, "on"), 1.0f);    set (ids::eq (2, "gain"), -3.5f);
        set (ids::optoAmount, 52.0f);      set (ids::satMix, 35.0f);         set (ids::satDrive, 60.0f);   set (ids::satLowCut, 180.0f);
        set (ids::delayOn, 1.0f);          set (ids::reverbOn, 1.0f);        set (ids::modOn, 1.0f);       set (ids::doublerOn, 1.0f);
        p->applyVoicing (3);
        p->applyPendingChanges();
    };

    struct Page { const char* name; juce::String param; float value; };
    const Page pages[] = { { "tune", ids::tuneSpeed, 20.0f }, { "gate", ids::gateOpen, -30.0f }, { "shape", ids::shapeAmount, 40.0f }, { "de-esser", ids::essAmount, 30.0f },
                           { "eq", ids::eq (2, "gain"), 4.0f }, { "compressor", ids::optoAmount, 70.0f }, { "saturation", ids::satMix, 80.0f },
                           { "harmonies", ids::voice (0, "level"), -9.0f }, { "effects", ids::delayFeedback, 70.0f } };
    // At whole sizes hardly a pixel may differ. In between, components end within a pixel, and there the system itself draws a part of the
    // window a little fainter than all of it (up to 8 of 255, on the hairline over the display); and it rounds a letter's place to a
    // part of a pixel, now and then the other way (a few pixels, up to 27).
    struct Size { float window, pixels; bool whole; };
    for (const auto size : { Size { 1.0f, 2.0f, true }, Size { 0.75f, 2.0f, false }, Size { 0.87f, 1.5f, false } })
        for (int page = 0; page < (int) std::size (pages); ++page)
        {
            setAll();
            const auto name = juce::String (pages[page].name) + " at " + juce::String (juce::roundToInt (size.window * 100.0f)) + " % x " + juce::String (size.pixels, 1);
            p->uiState.setProperty ("section", page < 7 ? 0 : page - 6, nullptr);
            p->uiState.setProperty ("module", juce::jmin (page, 6), nullptr);
            TestWindow w (*p);
            w.open (size.window, size.pixels);
            int worst = 0, states = 0;
            bool whole = size.whole;
            auto same = [&] (const juce::String& what)
            {
                const auto [most, count] = w.compare (whole ? 3 : 8);
                worst = juce::jmax (worst, most);
                ++states;
                check (w.rounding || (! whole && count <= 300 && most <= 32), name + ", " + what + ": " + juce::String (count) + " pixels differ by up to " + juce::String (most) + " in " + w.where.toString());
                w.play (4);                                 // what was let go of is kept again
            };
            // some frames for what glides, and the messages of the controls
            auto settle = [&] (int frames = 9) { w.play (3); st::pumpMessages (0.01); w.play (frames); };
            w.play (90);
            same ("playing");
            w.play (37);
            same ("a little later");
            const int drawn = w.play (30);
            check (drawn == 30, name + ": only " + juce::String (drawn) + " of 30 frames drawn while it plays");

            set (pages[page].param, pages[page].value);
            settle();
            same ("another value");
            if (size.window >= 1.0f)
            {
                // the pointer on the display and on the cards, a click, popovers, another size and back, a preset
                using st::testing::mouseEvent;
                auto pointer = [&] (juce::Component& c, const juce::String& what)
                {
                    for (const auto at : { juce::Point<float> (0.02f, 0.4f), { 0.31f, 0.52f }, { 0.68f, 0.71f } })
                    {
                        const auto place = juce::Point<float> ((float) c.getWidth(), (float) c.getHeight()) * at;
                        c.mouseMove (mouseEvent (c, place));
                        settle();
                        same ("the pointer on the " + what);
                        st::testing::click (c, place);
                        settle();
                        same ("a click on the " + what);
                    }
                    c.mouseExit (mouseEvent (c, {}));
                    settle();
                    same ("the pointer away from the " + what);
                };
                every<Display> (*w.e, [&] (Display& d) { if (d.isShowing() || (d.isVisible() && page < 7)) pointer (d, "display"); });
                if (page == 7) every<HarmonyStage> (*w.e, [&] (HarmonyStage& h) { pointer (h, "stage"); });
                if (page < 7)
                {
                    int n = 0;
                    every<ModuleCard> (*w.e, [&] (ModuleCard& c)
                    {
                        if (++n > 2) return;
                        c.mouseEnter (mouseEvent (c, { 20.0f, 20.0f }));
                        settle();
                        same ("the pointer on a card");
                        c.mouseExit (mouseEvent (c, {}));
                    });
                }
                w.e->openPresets();
                settle (30);
                same ("the presets open");
                // (what a child that goes leaves behind is only drawn again in a window on the screen)
                w.e->getUtility().onEditScale();
                w.e->repaint();
                settle (30);
                same ("the scale open");
                w.e->mouseDown (mouseEvent (w.e->getCorrection(), { 500.0f, 200.0f }));
                w.e->repaint();
                settle (30);
                same ("the scale closed");
                w.resize (0.8f, 2.0f);
                whole = false;
                settle();
                same ("a smaller window");
                whole = true;
                w.resize (1.0f, 2.0f);
                settle();
                same ("the old size");
                p->presets.loadPreset (4 + page);
                settle (30);
                same ("another preset");
                setAll();
                settle();
            }
            // the longest tails: the effects, the meters, the history running out of the picture
            for (int i = 0; i < 20 && w.play (60, false) > 0; ++i) {}
            const int resting = w.play (120, false);
            check (resting <= 2, name + ": " + juce::String (resting) + " of 120 frames drawn in silence");
            same ("in silence");
            std::cout << "  " << name.paddedRight (' ', 26) << juce::String (states).paddedLeft (' ', 3) << " states, largest difference " << worst << " of 255, " << resting << " frames in 2 s of silence\n";
        }
}

/** What the process has done so far: thousands of instructions where the system counts them, else microseconds. */
static double work()
{
   #if JUCE_MAC
    rusage_info_v4 used {};
    if (proc_pid_rusage (getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*> (&used)) == 0) return (double) used.ri_instructions * 1.0e-3;
   #endif
    return 1000.0 * juce::Time::getMillisecondCounterHiRes();
}

void printRasterCost()
{
    Place place ({ 0, 0, 1100, 382 }, 1.0f, 2.0f);
    juce::Random r (3);
    ColumnRaster now;
    plain::ColumnRaster before;
    juce::Image small (juce::Image::ARGB, 8, 8, true);
    onto (small, place, [&] (juce::Graphics& g) { now.begin (g, place.owner); before.begin (g, place.owner); });
    const auto n = (size_t) now.size();
    Columns wave (n), floor (n, 390.0f), whole (n, 1.0f), uneven (n), hanging (n), faded (n);
    for (size_t i = 0; i < n; ++i)
    {
        const float x = (float) i;
        wave[i] = 150.0f + 80.0f * std::sin (0.02f * x) * std::sin (0.0031f * x) + 25.0f * std::sin (0.11f * x);
        uneven[i] = 0.5f + 0.5f * std::sin (0.01f * x);
        hanging[i] = 30.0f + 25.0f * std::sin (0.03f * x);
        faded[i] = juce::jlimit (0.0f, 1.0f, juce::jmin (x / 240.0f, ((float) n - x) / 160.0f));
    }
    auto ground = [&] (auto& raster) { raster.backdrop (rowColour); raster.line (Columns (n, 100.0f), 0.7f, juce::Colours::white, 0.1f, whole); };
    for (int k = 0; k < 2; ++k) { if (now.ground ({ 1.0f })) ground (now); now.moving (0.0f, 382.0f); now.end(); }
    struct Part { const char* name; std::function<void (ColumnRaster&)> a; std::function<void (plain::ColumnRaster&)> b; };
    auto both = [] (const char* name, auto f) { return Part { name, [f] (ColumnRaster& x) { f (x); }, [f] (plain::ColumnRaster& x) { f (x); } }; };
    const juce::Colour ink (0xffe9e2d6);
    const std::vector<Part> parts {
        { "nothing", [] (ColumnRaster&) {}, [] (plain::ColumnRaster&) {} },
        both ("body, even", [&] (auto& x) { x.body (wave, floor, ink, 0.17f, 30.0f, 0.035f, 372.0f, whole); }),
        both ("body, fading ends", [&] (auto& x) { x.body (wave, floor, ink, 0.17f, 30.0f, 0.035f, 372.0f, faded); }),
        both ("body, uneven", [&] (auto& x) { x.body (wave, floor, ink, 0.17f, 30.0f, 0.035f, 372.0f, uneven); }),
        both ("line, thin", [&] (auto& x) { x.line (wave, 0.7f, ink, 0.2f, whole); }),
        both ("line, clear", [&] (auto& x) { x.line (wave, 1.5f, ink, 1.0f, whole); }),
        both ("line, level", [&] (auto& x) { x.line (hanging, 0.7f, ink, 0.2f, whole); }),
        both ("glow", [&] (auto& x) { x.glow (hanging, 4.0f, 4.0f, ink, 0.28f, whole); }) };
    constexpr int rounds = 200;
    auto time = [] (auto&& f) { const auto t = work(); for (int i = 0; i < rounds; ++i) f(); return (work() - t) / rounds; };
    double emptyNow = 0.0, emptyBefore = 0.0;
    for (const auto& p : parts)
    {
        double a = time ([&] { now.ground ({ 1.0f }); now.moving (0.0f, 382.0f); p.a (now); now.end(); });
        double b = time ([&] { ground (before); p.b (before); });
        if (&p == &parts.front()) { emptyNow = a; emptyBefore = b; } else { a -= emptyNow; b -= emptyBefore; }
        std::cout << "  " << juce::String (p.name).paddedRight (' ', 20) << juce::String (b, 0).paddedLeft (' ', 6) << " plain   " << juce::String (a, 0).paddedLeft (' ', 6) << " now\n";
    }
}
