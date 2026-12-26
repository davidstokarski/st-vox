#include "ColumnRaster.h"

namespace stvox
{

namespace
{
    inline float clamp01 (float v) noexcept { return juce::jmin (1.0f, juce::jmax (0.0f, v)); }

    /** An opaque colour laid over an opaque pixel with opacity `a` (0..256); two channels at a time. */
    inline juce::uint32 blended (juce::uint32 p, juce::uint32 colour, juce::uint32 a) noexcept
    {
        constexpr juce::uint32 odd = 0x00ff00ffu, half = 0x00800080u;
        const juce::uint32 keep = 256u - a;
        return ((((colour & odd) * a + (p & odd) * keep + half) >> 8) & odd)
             | (((((colour >> 8) & odd) * a + ((p >> 8) & odd) * keep + half)) & ~odd);
    }

    using namespace st::dsp;                // Float4

    /** An opacity of 0..256 as a whole number. */
    inline juce::uint32 whole (float a) noexcept { return (juce::uint32) (int) (a + 0.5f); }

    /** One opacity for a stretch of a row. */
    inline void blendRow (juce::uint32* __restrict px, int n, juce::uint32 ink, juce::uint32 a) noexcept
    {
        for (int x = 0; x < n; ++x) px[x] = blended (px[x], ink, a);
    }

    /** blended() for four pixels at once, with their opacities as they come out of the arithmetic (0..256, not rounded yet).
        The same to the bit: two channels side by side in 16 bits each. */
   #if defined (__clang__) || defined (__GNUC__)
    typedef juce::uint32 Pixels4 __attribute__ ((vector_size (16)));
    typedef juce::uint16 Halves8 __attribute__ ((vector_size (16)));
    struct Ink
    {
        Halves8 odd, even;
        explicit Ink (juce::uint32 c) noexcept
        {
            const juce::uint32 o = c & 0x00ff00ffu, e = (c >> 8) & 0x00ff00ffu;
            odd = (Halves8) Pixels4 { o, o, o, o };
            even = (Halves8) Pixels4 { e, e, e, e };
        }
    };
    inline Pixels4 blended (Pixels4 p, const Ink& ink, Float4 opacity) noexcept
    {
        typedef int Int4 __attribute__ ((vector_size (16)));
        constexpr Halves8 half { 128, 128, 128, 128, 128, 128, 128, 128 }, all = half + half, upper = { 0xff00, 0xff00, 0xff00, 0xff00, 0xff00, 0xff00, 0xff00, 0xff00 };
        constexpr Pixels4 odd { 0x00ff00ffu, 0x00ff00ffu, 0x00ff00ffu, 0x00ff00ffu };
        const auto whole = (Pixels4) __builtin_convertvector (opacity + four (0.5f), Int4);
        const auto a = (Halves8) (whole | (whole << 16)), keep = all - a;
        const Halves8 lo = (Halves8) (p & odd) * keep + ink.odd * a + half, hi = ((Halves8) p >> 8) * keep + ink.even * a + half;
        return (Pixels4) ((lo >> 8) | (hi & upper));
    }
    inline void blend4 (juce::uint32* px, const Ink& ink, Float4 opacity) noexcept
    {
        Pixels4 p;
        std::memcpy (&p, px, sizeof (p));
        p = blended (p, ink, opacity);
        std::memcpy (px, &p, sizeof (p));
    }
    inline void blend4 (const std::array<juce::uint32*, 4>& px, const Ink& ink, Float4 opacity) noexcept
    {
        const Pixels4 p = blended (Pixels4 { *px[0], *px[1], *px[2], *px[3] }, ink, opacity);
        for (size_t i = 0; i < 4; ++i) *px[i] = p[i];
    }
   #else
    struct Ink { juce::uint32 c; explicit Ink (juce::uint32 colour) noexcept : c (colour) {} };
    inline void blend4 (juce::uint32* px, const Ink& ink, Float4 opacity) noexcept
    {
        for (int i = 0; i < 4; ++i) px[i] = blended (px[i], ink.c, whole (lane (opacity, i)));
    }
    inline void blend4 (const std::array<juce::uint32*, 4>& px, const Ink& ink, Float4 opacity) noexcept
    {
        for (int i = 0; i < 4; ++i) *px[(size_t) i] = blended (*px[(size_t) i], ink.c, whole (lane (opacity, i)));
    }
   #endif

    // the smallest and the largest of the four
   #if defined (__aarch64__) && (defined (__clang__) || defined (__GNUC__))
    inline float least4 (Float4 v) noexcept { return vminvq_f32 ((float32x4_t) v); }
    inline float most4 (Float4 v) noexcept  { return vmaxvq_f32 ((float32x4_t) v); }
   #else
    inline float least4 (Float4 v) noexcept { return -largest (-v); }
    inline float most4 (Float4 v) noexcept  { return largest (v); }
   #endif
    inline Float4 clamped (Float4 v) noexcept { return smaller (four (1.0f), larger (four (0.0f), v)); }

    /** The rows and columns of a picture that a body or a line touches come in groups of so many columns. */
    constexpr int group = 8;
}

//==============================================================================
void ColumnRaster::Layer::open (juce::Image::BitmapData::ReadWriteMode mode)
{
    data = std::make_unique<juce::Image::BitmapData> (image, mode);
    pixels = reinterpret_cast<juce::uint32*> (data->data);             // 0xAARRGGBB, JUCE's layout on macOS and Windows
    stride = data->lineStride / 4;
}

bool ColumnRaster::begin (juce::Graphics& g, const juce::Component& owner)
{
    const float screen = g.getInternalContext().getPhysicalPixelScaleFactor(), wanted = juce::jlimit (1.0f, 2.0f, screen);
    // drawn smaller or larger than it is (a small window on plain pixels, a large one on fine ones) a part of it would not always
    // fall quite where all of it does
    inOnePiece = std::abs (screen - wanted) > 0.001f;
    auto sixteenth = [] (float v) { const float f = std::round (v * 16.0f) / 16.0f; return f >= 1.0f ? 0.0f : f; };
    const auto exact = pixelPhase (owner, wanted);
    const juce::Point<float> where (sixteenth (exact.x), sixteenth (exact.y));
    const auto device = (owner.getLocalBounds().toFloat() * wanted + where).getSmallestIntegerContainer();
    const int w = juce::jmax (1, device.getRight()), h = juce::jmax (1, device.getBottom());
    if (w != width || h != height || std::abs (wanted - scale) > 0.001f || where != phase || (front.image.isNull() && base.image.isNull()))
    {
        width = w;
        height = h;
        scale = wanted;
        phase = where;
        groundReady = false;
        groundKey.clear();
        dirty = true;
    }
    if (! dirty) return false;
    dirty = false;
    return true;
}

void ColumnRaster::release()
{
    base = {};
    front = {};
    groundReady = false;
    groundKey.clear();
    dirty = true;
}

bool ColumnRaster::ground (std::initializer_list<float> key)
{
    const bool same = std::equal (key.begin(), key.end(), groundKey.begin(), groundKey.end());
    if (same && groundReady) return false;
    // a ground that changes with every frame would only be one more picture: it gets its own when it has stood still
    groundKey = key;
    groundReady = same;
    front.held.clear();
    on = same ? &base : &front;
    auto& l = *on;
    if (l.image.isNull() || l.image.getWidth() != width || l.image.getHeight() != height) { l.image = {}; l.image = juce::Image (juce::Image::ARGB, width, height, false); }
    l.r0 = l.c0 = 0;
    l.r1 = height;
    l.c1 = width;
    l.across = (width + tile - 1) / tile;
    l.tiles.assign ((size_t) l.across * (size_t) height, written);
    l.open (juce::Image::BitmapData::writeOnly);
    return true;
}

void ColumnRaster::moving (float top, float bottom, float left, float right)
{
    if (! groundReady) return;                      // the whole picture is being written
    if (on == &base && base.pixels != nullptr)
    {
        finish (base);
        base.close();
    }
    on = &front;
    auto& l = front;
    int r0 = juce::jlimit (0, height, (int) std::floor (toY (top))), r1 = juce::jlimit (0, height, (int) std::ceil (toY (bottom)));
    l.c0 = juce::jlimit (0, width, (int) std::floor (left * scale + phase.x)) / tile * tile;
    l.c1 = juce::jmin (width, (juce::jlimit (0, width, (int) std::ceil (right * scale + phase.x)) + tile - 1) / tile * tile);
    if (wholePicture || inOnePiece) { r0 = l.c0 = 0; r1 = height; l.c1 = width; }
    if (r1 <= r0 || l.c1 <= l.c0)
    {
        l.r0 = l.r1 = l.c0 = l.c1 = l.across = 0;
        return;
    }
    // the image grows and shrinks in steps: a new one costs more than some rows too many
    constexpr int step = 64;
    if (l.image.isNull() || l.image.getWidth() != l.c1 - l.c0 || l.image.getHeight() < r1 - r0 || l.image.getHeight() >= r1 - r0 + 3 * step)
    {
        l.image = {};
        l.held.clear();
        l.image = juce::Image (juce::Image::ARGB, l.c1 - l.c0, juce::jmin (height, (r1 - r0 + step + step / 2) / step * step), false);
    }
    const int start = juce::jmin (r0, height - l.image.getHeight());
    l.across = (l.c1 - l.c0 + tile - 1) / tile;
    const auto count = (size_t) l.across * (size_t) l.image.getHeight();
    if (start != l.r0 || l.c0 != heldFrom || l.held.size() != count) l.held.assign (count, written);
    heldFrom = l.c0;
    l.r0 = start;
    l.r1 = l.r0 + l.image.getHeight();
    l.tiles.resize (count);
    base.open (juce::Image::BitmapData::readOnly);
    for (int row = l.r0; row < l.r1; ++row)
    {
        const auto* from = base.tileRow (row) + l.c0 / tile;
        std::copy (from, from + l.across, l.tileRow (row) + l.c0 / tile);
    }
    l.open (juce::Image::BitmapData::writeOnly);
}

void ColumnRaster::end()
{
    if (front.pixels != nullptr) finish (front);
    front.close();
    base.close();
    shown = false;
}

juce::Rectangle<int> ColumnRaster::movingArea() const
{
    if (scale <= 0.0f) return {};
    return ((juce::Rectangle<int>::leftTopRightBottom (front.c0, front.r0, front.c1, front.r1).toFloat() - phase) / scale).getSmallestIntegerContainer();
}

void ColumnRaster::draw (juce::Graphics& g)
{
    shown = true;
    juce::Graphics::ScopedSaveState state (g);
    g.addTransform (juce::AffineTransform::translation (st::paint::pastThePixel - phase.x, st::paint::pastThePixel - phase.y).scaled (1.0f / scale));
    g.setOpacity (1.0f);
    const auto part = juce::Rectangle<int>::leftTopRightBottom (front.c0, front.r0, front.c1, front.r1);
    if (groundReady)
    {
        // the ground beside what moves (the clip reaches out over the edges: there the component ends between two pixels)
        const juce::Rectangle<int> image (width, height), all = image.expanded (2);
        for (const auto& r : { all.withBottom (part.getY()), all.withTop (part.getBottom()), part.withLeft (all.getX()).withRight (part.getX()), part.withLeft (part.getRight()).withRight (all.getRight()) })
        {
            if (! r.intersects (image) || ! g.clipRegionIntersects (r)) continue;
            const juce::Graphics::ScopedSaveState clipped (g);
            g.reduceClipRegion (r);
            g.drawImageAt (base.image, 0, 0);
        }
    }
    if (! part.isEmpty()) g.drawImageAt (front.image, part.getX(), part.getY());
}

void ColumnRaster::fillIn (int t, int from, int to)
{
    auto& l = *on;
    const int x0 = t * tile, n = juce::jmin (tile, l.c1 - x0);
    if (from >= to) return;
    auto* state = l.tileRow (from) + t;
    auto* px = l.row (from) + x0;
    const auto* below = base.pixels != nullptr && on != &base ? base.row (from) + x0 : nullptr;
    for (int row = from; row < to; ++row, state += l.across, px += l.stride, below = below != nullptr ? below + base.stride : nullptr)
    {
        if (*state == written) continue;
        if (*state == asGround) { if (n == tile) std::memcpy (px, below, tile * sizeof (juce::uint32)); else std::copy_n (below, n, px); }
        else if (n == tile) { for (int x = 0; x < tile; ++x) px[x] = *state; }
        else std::fill_n (px, n, *state);
        *state = written;
    }
}

void ColumnRaster::finish (Layer& l)
{
    // On Windows the memory handed out for writing is new each time; elsewhere it is that of the last picture, and tiles that
    // are the same again are left alone.
   #if ! JUCE_WINDOWS
    if (l.held.size() == l.tiles.size())
    {
        auto* tiles = l.tiles.data();
        auto* held = l.held.data();
        for (int row = l.r0; row < l.r1; ++row, tiles += l.across, held += l.across)
        {
            if (std::memcmp (tiles, held, (size_t) l.across * sizeof (juce::uint32)) == 0) continue;
            auto* px = l.row (row) + l.c0;
            const auto* below = base.pixels != nullptr ? base.row (row) + l.c0 : nullptr;
            for (int t = 0; t < l.across; ++t)
            {
                const auto state = tiles[t];
                if (state == held[t]) continue;
                held[t] = state;
                if (state == written) continue;
                const int x0 = t * tile, n = juce::jmin (tile, l.c1 - l.c0 - x0);
                if (state == asGround) std::copy_n (below + x0, n, px + x0); else std::fill_n (px + x0, n, state);
            }
        }
        return;
    }
   #endif
    for (int row = l.r0; row < l.r1; ++row)
    {
        auto* tiles = l.tileRow (row) + l.c0 / tile;
        auto* px = l.row (row) + l.c0;
        for (int t = 0, next; t < l.across; t = next)
        {
            const auto state = tiles[t];
            next = t + 1;
            if (state == written) { tiles[t] = asGround; continue; }      // (only looked at again in the ground: uneven)
            while (next < l.across && tiles[next] == state) ++next;
            const int x0 = t * tile, x1 = juce::jmin (next * tile, l.c1 - l.c0);
            if (state == asGround) std::copy (base.row (row) + l.c0 + x0, base.row (row) + l.c0 + x1, px + x0);
            else std::fill (px + x0, px + x1, state);
        }
    }
}

void ColumnRaster::include (juce::Range<float>& rows, const Columns& y, const Columns& across, float room)
{
    float lo = 1.0e9f, hi = -1.0e9f;
    const size_t n = juce::jmin (y.size(), across.size());
    for (size_t i = 0; i < n; ++i)
    {
        if (across[i] <= 0.0f) continue;
        // a steep edge is soft over as many rows as it crosses (see place())
        const bool l = i > 0 && across[i - 1] > 0.0f, r = i + 1 < n && across[i + 1] > 0.0f;
        const float soft = std::abs ((r ? y[i + 1] : y[i]) - (l ? y[i - 1] : y[i])) * (l && r ? 0.25f : 0.5f);
        lo = juce::jmin (lo, y[i] - soft);
        hi = juce::jmax (hi, y[i] + soft);
    }
    if (lo > hi) return;
    const auto all = juce::Range<float> (lo - room, hi + room);
    rows = rows.isEmpty() ? all : rows.getUnionWith (all);
}

//==============================================================================
void ColumnRaster::backdrop (const std::function<juce::Colour (float)>& plain, float from, const std::function<juce::Colour (float)>& rows)
{
    auto& l = *on;
    const int start = rows ? juce::jlimit (0, width, juce::roundToInt (from * scale + phase.x)) : width;
    for (int row = l.r0; row < l.r1; ++row)
    {
        const float y = ((float) row + 0.5f - phase.y) / scale;
        const auto left = plain (y).getARGB() | 0xff000000u, right = start < width ? rows (y).getARGB() | 0xff000000u : left;
        auto* tiles = l.tileRow (row);
        for (int t = 0; t < l.across; ++t) tiles[t] = t * tile < start ? left : right;
        if (start % tile == 0 || start >= width) continue;
        const int t = start / tile;
        fillIn (t, row, row + 1);
        auto* px = l.row (row);
        std::fill (px + start, px + juce::jmin ((t + 1) * tile, width), right);
    }
}

/** A line in pixels, and over how many rows it is cut off in each column (half of them): a steep stretch is as soft as the rows
    it crosses. Lines don't reach over gaps. */
void ColumnRaster::place (const Columns& from, Columns& to, Columns& soft, const Columns& across)
{
    const auto n = (size_t) width;
    // one more on both sides, and room for the last group
    to.resize (n + 2 + group);
    soft.resize (n + 2 + group);
    padded.resize (n + 2 + group);
    padded[0] = 0.0f;
    std::copy_n (across.begin(), n, padded.begin() + 1);
    std::fill (padded.begin() + (std::ptrdiff_t) n + 1, padded.end(), 0.0f);
    to[0] = 0.0f;
    for (size_t i = 0; i < n; ++i) to[i + 1] = toY (from[i]);
    std::fill (to.begin() + (std::ptrdiff_t) n + 1, to.end(), 0.0f);
    const float* y = to.data(); const float* w = padded.data(); float* s = soft.data();
    const Float4 none = four (0.0f), one = four (1.0f), half = four (0.5f);
    for (size_t i = 1; i <= n; i += 4)
    {
        const Float4 here = load4 (y + i), wl = load4 (w + i - 1), wr = load4 (w + i + 1);
        const Float4 before = ifLarger (wl, none, load4 (y + i - 1), here), after = ifLarger (wr, none, load4 (y + i + 1), here);
        store4 (s + i, half * larger (one, magnitude (after - before) * ifLarger (smaller (wl, wr), none, half, one)));
    }
}

void ColumnRaster::body (const Columns& topLine, const Columns& bottomLine, juce::Colour colour, float a0, float y0, float a1, float y1, const Columns& across)
{
    auto& l = *on;
    if (l.r1 <= l.r0) return;
    place (topLine, a, softA, across);
    place (bottomLine, b, softB, across);
    const float* ta = a.data() + 1; const float* tb = b.data() + 1; const float* sa = softA.data() + 1; const float* sb = softB.data() + 1; const float* al = padded.data() + 1;
    auto drawn = [&] (int x) { return al[x] >= 0.003f && tb[x] > ta[x]; };
    int x0 = 0, x1 = width;
    while (x0 < x1 && ! drawn (x0)) ++x0;
    while (x1 > x0 && ! drawn (x1 - 1)) --x1;
    if (x0 >= x1) return;
    float first = (float) height, last = 0.0f;
    {
        Float4 lo = four (first), hi = four (last);
        const Float4 least = four (0.0029999f);
        for (int x = x0; x < x1; x += 4)
        {
            const Float4 ya = load4 (ta + x), yb = load4 (tb + x), w = ifLarger (yb, ya, load4 (al + x), four (0.0f)), two = four (2.0f);
            lo = smaller (lo, ifLarger (w, least, ya - two * load4 (sa + x), lo));
            hi = larger (hi, ifLarger (w, least, yb + two * load4 (sb + x), hi));
        }
        first = least4 (lo);
        last = most4 (hi);
    }
    x0 = juce::jmax (x0, l.c0);
    x1 = juce::jmin (x1, l.c1);
    const int r0 = juce::jmax (l.r0, (int) std::floor (first)), r1 = juce::jmin (l.r1, (int) std::ceil (last) + 1);
    if (x0 >= x1 || r0 >= r1) return;

    const juce::uint32 colourNow = colour.getARGB() | 0xff000000u;
    const Ink ink (colourNow);
    strengths.resize ((size_t) (r1 - r0));
    for (int row = r0; row < r1; ++row)
    {
        const float s = 256.0f * clamp01 (juce::jmap (clamp01 ((((float) row + 0.5f - phase.y) / scale - y0) / (y1 - y0)), a0, a1));
        strengths[(size_t) (row - r0)] = s < 0.5f ? 0.0f : s;
    }
    const float* strong = strengths.data() - r0;
    auto rowAfter = [r0, r1] (float y) { return juce::jlimit (r0, r1, (int) std::ceil (juce::jlimit (-1.0e6f, 1.0e6f, y) - 0.5f)); };     // the first whose middle lies below y
    constexpr float spare = 0.02f;

    /** Where the edges cross some columns, and the opacity across them. */
    struct Part
    {
        Float4 topFrom = four (1.0e9f), topTo = four (-1.0e9f), bottomFrom = four (1.0e9f), bottomTo = four (-1.0e9f), least = four (1.0e9f), most = four (0.0f);
        void take (const Part& o) noexcept
        {
            topFrom = smaller (topFrom, o.topFrom);
            topTo = larger (topTo, o.topTo);
            bottomFrom = smaller (bottomFrom, o.bottomFrom);
            bottomTo = larger (bottomTo, o.bottomTo);
            least = smaller (least, o.least);
            most = larger (most, o.most);
        }
    };

    for (int t = x0 / tile; t <= (x1 - 1) / tile; ++t)
    {
        const int tileStart = t * tile, tileEnd = juce::jmin (l.c1, tileStart + tile), from = juce::jmax (x0, tileStart), to = juce::jmin (x1, tileEnd);
        // In the first and last tile some columns are left out. Tiles are wide enough for whole groups, but for the last.
        const bool simple = from == tileStart && to == tileEnd && (to - from) % group == 0;
        if (! simple)
        {
            float top = 1.0e9f, bottom = -1.0e9f, most = 0.0f;
            for (int x = from; x < to; ++x)
            {
                top = juce::jmin (top, ta[x] - sa[x]);
                bottom = juce::jmax (bottom, tb[x] + sb[x]);
                most = juce::jmax (most, al[x]);
            }
            if (most * 256.0f < 0.5f) continue;
            const int e0 = rowAfter (top - spare), e1 = juce::jmax (e0, rowAfter (bottom + spare));
            fillIn (t, e0, e1);
            for (int row = e0; row < e1; ++row)
            {
                const float yy = (float) row + 0.5f;
                auto* px = l.row (row);
                for (int x = from; x < to; ++x)
                    px[x] = blended (px[x], colourNow, whole (strong[row] * (clamp01 ((yy - ta[x]) * (0.5f / sa[x]) + 0.5f) * clamp01 ((tb[x] - yy) * (0.5f / sb[x]) + 0.5f)) * al[x]));
            }
            continue;
        }

        Part all;
        std::array<Part, tile / group> parts;
        const int groups = (to - from) / group;
        for (int k = 0; k < groups; ++k)
        {
            auto& p = parts[(size_t) k];
            for (int x = from + k * group; x < from + (k + 1) * group; x += 4)
            {
                const Float4 ya = load4 (ta + x), yb = load4 (tb + x), ra = load4 (sa + x), rb = load4 (sb + x), w = load4 (al + x);
                p.take ({ ya - ra, ya + ra, yb - rb, yb + rb, w, w });
            }
            all.take (p);
        }
        const float most = most4 (all.most);
        if (most * 256.0f < 0.5f) continue;
        const bool even = juce::exactlyEqual (least4 (all.least), most);
        const int begin = rowAfter (least4 (all.topFrom) - spare), stop = juce::jmax (begin, rowAfter (most4 (all.bottomTo) + spare));
        int full0 = juce::jlimit (begin, stop, rowAfter (most4 (all.topTo) + spare)), full1 = juce::jlimit (begin, stop, rowAfter (least4 (all.bottomFrom) - spare));
        if (full1 <= full0) full0 = full1 = stop;

        // the rows in which an edge crosses the tile, group by group: above it, in it, and below it
        fillIn (t, begin, full0);
        fillIn (t, full1, stop);
        for (int k = 0; k < groups; ++k)
        {
            const auto& p = parts[(size_t) k];
            const int x = from + k * group;
            const float mostHere = most4 (p.most);
            if (mostHere * 256.0f < 0.5f) continue;
            const bool evenHere = juce::exactlyEqual (least4 (p.least), mostHere);
            const int in0 = rowAfter (least4 (p.topFrom) - spare), in1 = rowAfter (most4 (p.topTo) + spare), out0 = rowAfter (least4 (p.bottomFrom) - spare), out1 = rowAfter (most4 (p.bottomTo) + spare);
            const Float4 w0 = load4 (al + x), w1 = load4 (al + x + 4);
            for (const auto& [e0, e1] : { std::pair (begin, full0), std::pair (full1, stop) })
            {
                const int last1 = juce::jmin (e1, out1);
                for (int row = juce::jmax (e0, in0); row < last1; ++row)
                {
                    const float strength = strong[row];
                    if (strength <= 0.0f) continue;
                    auto* px = l.row (row) + x;
                    if (row >= in1 && row < out0)
                    {
                        if (evenHere) { blendRow (px, group, colourNow, whole (strength * mostHere)); continue; }
                        blend4 (px, ink, four (strength) * w0);
                        blend4 (px + 4, ink, four (strength) * w1);
                        continue;
                    }
                    const Float4 yy = four ((float) row + 0.5f), half = four (0.5f), s = four (strength);
                    for (int i = 0; i < group; i += 4)
                    {
                        const Float4 above = clamped ((yy - load4 (ta + x + i)) * (half / load4 (sa + x + i)) + half), below = clamped ((load4 (tb + x + i) - yy) * (half / load4 (sb + x + i)) + half);
                        blend4 (px + i, ink, s * (above * below) * (i == 0 ? w0 : w1));
                    }
                }
            }
        }

        if (even)
        {
            // the same everywhere in the tile
            for (int row = full0; row < full1; ++row)
            {
                const auto opacityHere = whole (strong[row] * most);
                if (opacityHere == 0) continue;
                auto& state = l.tileRow (row)[t];
                if (state > written) { state = blended (state, colourNow, opacityHere); continue; }
                fillIn (t, row, row + 1);
                blendRow (l.row (row) + from, to - from, colourNow, opacityHere);
            }
            continue;
        }
        fillIn (t, full0, full1);
        for (int row = full0; row < full1; ++row)
        {
            const Float4 strength = four (strong[row]);
            auto* px = l.row (row) + from;
            for (int x = 0; x < to - from; x += 4) blend4 (px + x, ink, strength * load4 (al + from + x));
        }
    }
}

void ColumnRaster::line (const Columns& y, float thickness, juce::Colour colour, float alpha, const Columns& across)
{
    auto& l = *on;
    if (l.r1 <= l.r0) return;
    const float half = 0.5f * thickness * scale, full = juce::jmin (1.0f, 2.0f * half), beside = juce::jlimit (0.0f, 1.0f, half - 0.5f);
    const juce::uint32 ink = colour.getARGB() | 0xff000000u;

    // how far the line runs up or down within each column (halfway to its neighbours); index 0 is the column before the first
    const auto n = (size_t) width;
    for (auto* c : { &padded, &there, &centre, &reach, &extent, &weight, &perRow, &opacity }) c->resize (n + 2 + group);
    there[0] = 0.0f;
    std::copy_n (across.begin(), n, there.begin() + 1);
    std::fill (there.begin() + (std::ptrdiff_t) n + 1, there.end(), 0.0f);
    padded[0] = 0.0f;
    for (size_t i = 0; i < n; ++i) padded[i + 1] = toY (y[i]);
    std::fill (padded.begin() + (std::ptrdiff_t) n + 1, padded.end(), 0.0f);
    float* pc = centre.data(); float* pr = reach.data(); float* pw = weight.data(); float* pe = extent.data(); float* pp = perRow.data(); float* po = opacity.data();
    const float* v = padded.data(); const float* w = there.data();
    pc[0] = pr[0] = pw[0] = po[0] = 0.0f;
    {
        const Float4 none = four (0.0f), one = four (1.0f), middle = four (0.5f), room = four (half + 0.5f), strong = four (alpha), least = four (0.0029999f);
        for (size_t i = 1; i <= n; i += 4)
        {
            const Float4 here = load4 (v + i), show = load4 (w + i), visible = ifLarger (show, none, one, none);
            const Float4 before = ifLarger (load4 (w + i - 1), none, middle * (load4 (v + i - 1) + here), here), after = ifLarger (load4 (w + i + 1), none, middle * (load4 (v + i + 1) + here), here);
            const Float4 lo = smaller (before, smaller (here, after)), hi = larger (before, larger (here, after));
            const Float4 far = middle * (hi - lo) * visible, stretch = squareRoot (one + four (4.0f) * far * far), much = smaller (one, strong * show);
            store4 (pc + i, middle * (lo + hi) * visible);
            store4 (pr + i, far);
            store4 (pw + i, clamped (far - middle));                     // 0 = level, 1 = steep
            store4 (pe + i, smaller (room * stretch, room + far));
            store4 (pp + i, one / stretch);
            store4 (po + i, ifLarger (much, least, four (256.0f) * much, none));
        }
        std::fill (weight.begin() + (std::ptrdiff_t) n + 1, weight.end(), 0.0f);
        std::fill (opacity.begin() + (std::ptrdiff_t) n + 1, opacity.end(), 0.0f);
    }

    const Ink inks (ink);
    const Float4 most = four (full), room = four (half + 0.5f), one = four (1.0f), none = four (0.0f), middle = four (0.5f), side = four (beside);
    // how much a line covers of four pixels, whose middles lie `off` its centre
    auto own = [most, room, none] (Float4 off, Float4 per, Float4 far) { return larger (none, smaller (most, smaller (room - off * per, far - off))); };
    const auto rowStep = (std::ptrdiff_t) l.stride;
    const int firstRow = l.r0, rowsThere = l.r1 - l.r0, lastRow = l.r1 - 1;
    auto* const pixels = l.pixels - (std::ptrdiff_t) l.r0 * rowStep - l.c0;
    for (int x = l.c0; x < l.c1; x += 4)
    {
        const auto i = (size_t) x + 1;
        const Float4 o = load4 (po + i);
        if (most4 (o) <= 0.0f) continue;
        const Float4 c = load4 (pc + i), e = load4 (pe + i);
        Float4 up = ifLarger (o, none, c - e, four (1.0e9f)), down = ifLarger (o, none, c + e, four (-1.0e9f));
        // a steep stretch in the next column is wider than that column: it covers part of this one
        const Float4 wl = load4 (pw + i - 1), wr = load4 (pw + i + 1);
        const bool steep = beside > 0.0f && most4 (larger (wl, wr)) > 0.0f;
        const Float4 cl = load4 (pc + i - 1), cr = load4 (pc + i + 1), fl = load4 (pr + i - 1) + middle, fr = load4 (pr + i + 1) + middle;
        if (steep)
        {
            const Float4 farUp = smaller (ifLarger (wl, none, cl - fl, up), ifLarger (wr, none, cr - fr, up)), farDown = larger (ifLarger (wl, none, cl + fl, down), ifLarger (wr, none, cr + fr, down));
            up = ifLarger (o, none, smaller (up, farUp), up);
            down = ifLarger (o, none, larger (down, farDown), down);
        }
        // from the first row whose middle it can reach to the last
        const int g0 = juce::jmax (firstRow, (int) std::ceil (least4 (up) - 0.51f)), g1 = juce::jmin (lastRow, (int) std::floor (most4 (down) - 0.49f));
        if (g0 > g1) continue;
        fillIn (x / tile, g0, g1 + 1);
        const Float4 per = load4 (pp + i);
        const int columns = juce::jmin (4, l.c1 - x), tallest = (int) (most4 (down - up) + 0.03f) + 1;
        if (columns == 4 && ! steep && 3 * (g1 - g0) < 4 * tallest)
        {
            // a level stretch: row by row
            auto* px = pixels + g0 * rowStep + x;
            for (int row = g0; row <= g1; ++row, px += rowStep) blend4 (px, inks, o * own (magnitude (four ((float) row + 0.5f) - c), per, e));
            continue;
        }
        if (columns == 4 && tallest <= juce::jmin (24, rowsThere))
        {
            // a slope: each of the four columns from where the line begins in it (above and below that it covers nothing)
            std::array<juce::uint32*, 4> px;
            float ys[4];
            for (int k = 0; k < 4; ++k)
            {
                const int from = po[i + (size_t) k] > 0.0f ? juce::jlimit (firstRow, lastRow + 1 - tallest, (int) std::ceil (lane (up, k) - 0.51f)) : juce::jmin (g0, lastRow + 1 - tallest);
                px[(size_t) k] = pixels + from * rowStep + x + k;
                ys[k] = (float) from + 0.5f;
            }
            Float4 yy = load4 (ys);
            for (int row = 0; row < tallest; ++row, yy = yy + four (1.0f))
            {
                Float4 much = own (magnitude (yy - c), per, e);
                if (steep) much = larger (much, side * larger (wl * smaller (one, fl - magnitude (yy - cl)), wr * smaller (one, fr - magnitude (yy - cr))));
                blend4 (px, inks, o * much);
                for (auto& at : px) at += rowStep;
            }
            continue;
        }
        for (int k = 0; k < columns; ++k)
        {
            const auto j = i + (size_t) k;
            if (po[j] <= 0.0f) continue;
            const int r0 = juce::jmax (firstRow, (int) std::floor (lane (up, k) - 0.5f)), r1 = juce::jmin (lastRow, (int) std::ceil (lane (down, k) - 0.5f));
            const Float4 yc = four (pc[j]), slope = four (pp[j]), far = four (pe[j]), strength = four (po[j]);
            const Float4 leftAt = four (pc[j - 1]), leftFar = four (pr[j - 1]) + middle, leftMuch = four (pw[j - 1]), rightAt = four (pc[j + 1]), rightFar = four (pr[j + 1]) + middle, rightMuch = four (pw[j + 1]);
            auto much = [&] (Float4 yy) { return larger (own (magnitude (yy - yc), slope, far), side * larger (leftMuch * clamped (leftFar - magnitude (yy - leftAt)), rightMuch * clamped (rightFar - magnitude (yy - rightAt)))); };
            const float steps[] = { 0.5f, 1.5f, 2.5f, 3.5f };
            const Float4 step = load4 (steps);
            auto* px = pixels + r0 * rowStep + x + k;
            int row = r0;
            for (; row + 3 <= r1; row += 4, px += 4 * rowStep)              // four rows at once
                blend4 ({ px, px + rowStep, px + 2 * rowStep, px + 3 * rowStep }, inks, strength * much (four ((float) row) + step));
            for (; row <= r1; ++row, px += rowStep) *px = blended (*px, ink, whole (lane (strength * much (four ((float) row + 0.5f)), 0)));
        }
    }
}

void ColumnRaster::glow (const Columns& y, float thickness, float blur, juce::Colour colour, float alpha, const Columns& across)
{
    // a wide stroke at low resolution, blurred with two boxes, laid over the picture
    auto& l = *on;
    if (l.r1 <= l.r0) return;
    const float cell = juce::jmax (1.0f, 0.5f * blur * scale);
    const int w = (int) std::ceil ((float) width / cell) + 1, h = (int) std::ceil ((float) height / cell) + 1;
    constexpr int r = 2;
    cells.assign ((size_t) w * (size_t) h, 0.0f);
    cellScratch.resize ((size_t) w * (size_t) h);
    const float half = 0.5f * thickness * scale / cell;
    int r0 = h, r1 = 0;
    for (int c = 0; c < w; ++c)
    {
        // the stretch of the line in this column of cells
        float lo = 1.0e9f, hi = -1.0e9f, strength = 0.0f;
        int n = 0;
        for (int x = (int) ((float) c * cell); x < juce::jmin (width, (int) ((float) (c + 1) * cell)); ++x, ++n)
        {
            if (across[(size_t) x] <= 0.0f) continue;
            const float v = toY (y[(size_t) x]) / cell;
            lo = juce::jmin (lo, v);
            hi = juce::jmax (hi, v);
            strength += across[(size_t) x];
        }
        if (strength <= 0.0f) continue;
        strength /= (float) n;
        const float steep = juce::jmin (1.0f, 2.5f / juce::jmax (1.0f, hi - lo + 1.0f));      // a steep stretch glows no stronger than a level one
        const int from = juce::jmax (0, (int) std::floor (lo - half)), to = juce::jmin (h - 1, (int) std::ceil (hi + half));
        for (int row = from; row <= to; ++row)
        {
            const float at = (float) row + 0.5f;
            cells[(size_t) row * (size_t) w + (size_t) c] = strength * juce::jmax (steep, 0.4f) * clamp01 (juce::jmin (at - lo, hi - at) + half + 0.5f);
        }
        r0 = juce::jmin (r0, from);
        r1 = juce::jmax (r1, to + 1);
    }
    if (r1 <= r0) return;
    r0 = juce::jmax (0, r0 - 2 * r);
    r1 = juce::jmin (h, r1 + 2 * r);
    constexpr float share = 1.0f / (float) (2 * r + 1);
    for (int pass = 0; pass < 2; ++pass)
    {
        for (int row = r0; row < r1; ++row)
        {
            const float* __restrict s = &cells[(size_t) row * (size_t) w];
            float* __restrict d = &cellScratch[(size_t) row * (size_t) w];
            auto near = [&] (int x)
            {
                float sum = 0.0f;
                for (int k = -r; k <= r; ++k) sum += s[juce::jlimit (0, w - 1, x + k)];
                return sum * share;
            };
            for (int x = 0; x < juce::jmin (r, w); ++x) d[x] = near (x);
            for (int x = r; x < w - r; ++x) d[x] = (s[x - 2] + s[x - 1] + s[x] + s[x + 1] + s[x + 2]) * share;
            for (int x = juce::jmax (r, w - r); x < w; ++x) d[x] = near (x);
        }
        for (int row = r0; row < r1; ++row)
        {
            float* __restrict d = &cells[(size_t) row * (size_t) w];
            std::fill (d, d + w, 0.0f);
            for (int k = juce::jmax (r0, row - r); k <= juce::jmin (r1 - 1, row + r); ++k)
            {
                const float* __restrict s = &cellScratch[(size_t) k * (size_t) w];
                for (int x = 0; x < w; ++x) d[x] += s[x] * share;
            }
        }
    }

    // where each column lies between two cells
    const auto columns = (size_t) width;
    cellOf.resize (columns);
    cellPart.resize (columns);
    {
        const float step = 1.0f / cell;
        for (int x = 0; x < width; ++x)
        {
            const float c = juce::jmax (0.0f, ((float) x + 0.5f) * step - 0.5f);
            const int i = juce::jmin (w - 2, (int) c);
            cellOf[(size_t) x] = i;
            cellPart[(size_t) x] = c - (float) i;
        }
    }
    const juce::uint32 ink = colour.getARGB() | 0xff000000u;
    const int first = juce::jmax (l.r0, (int) ((float) r0 * cell)), last = juce::jmin (l.r1, (int) ((float) r1 * cell));
    const float strength = 256.0f * clamp01 (alpha), nothing = 0.5f / juce::jmax (1.0e-3f, strength);
    const Ink inks (ink);
    a.resize (columns);
    b.resize (columns);
    int held = -1;
    auto& runs = lit;                                   // the columns with any light in the two rows of cells in hand
    for (int row = first; row < last; ++row)
    {
        const float at = juce::jmax (0.0f, ((float) row + 0.5f) / cell - 0.5f), mix = at - std::floor (at);
        if ((int) at != held)
        {
            held = (int) at;
            const float* s0 = &cells[(size_t) juce::jlimit (0, h - 1, held) * (size_t) w];
            const float* s1 = &cells[(size_t) juce::jlimit (0, h - 1, held + 1) * (size_t) w];
            runs.clear();
            for (int c = 0; c < w; ++c)
            {
                if (s0[c] < nothing && s1[c] < nothing) continue;
                const int from = juce::jmax (l.c0, (int) std::floor (((float) c - 0.5f) * cell) - 1), to = juce::jmin (l.c1, (int) std::ceil (((float) c + 1.5f) * cell) + 1);
                if (from >= to) continue;
                if (! runs.empty() && from <= runs.back().getEnd()) runs.back().setEnd (to); else runs.push_back ({ from, to });
            }
            for (const auto& run : runs)
                for (int x = run.getStart(); x < run.getEnd(); ++x)
                {
                    const int i = cellOf[(size_t) x];
                    const float f = cellPart[(size_t) x];
                    a[(size_t) x] = s0[i] + (s0[i + 1] - s0[i]) * f;
                    b[(size_t) x] = s1[i] + (s1[i + 1] - s1[i]) * f;
                }
        }
        for (const auto& run : runs)
        {
            fillIn (run.getStart(), run.getEnd(), row, row + 1);
            const int n = run.getLength();
            auto* px = l.row (row) + run.getStart();
            const float* g0 = a.data() + run.getStart(); const float* g1 = b.data() + run.getStart();
            int x = 0;
            for (const Float4 all = four (strength), part = four (mix); x + 4 <= n; x += 4)
            {
                const Float4 above = load4 (g0 + x);
                blend4 (px + x, inks, all * (above + (load4 (g1 + x) - above) * part));
            }
            for (; x < n; ++x) px[x] = blended (px[x], ink, whole (strength * (g0[x] + (g1[x] - g0[x]) * mix)));
        }
    }
}

void ColumnRaster::bar (juce::Rectangle<float> r, float radius, juce::Colour colour, float fill, float edge, const Columns& across)
{
    auto& l = *on;
    const juce::uint32 ink = colour.getARGB() | 0xff000000u;
    const float cx = r.getCentreX() * scale + phase.x, cy = toY (r.getCentreY()), hw = 0.5f * r.getWidth() * scale, hh = 0.5f * r.getHeight() * scale;
    const float round = juce::jmin (radius * scale, hw, hh), rim = 0.35f * scale;
    const int x0 = juce::jmax (l.c0, (int) std::floor (cx - hw)), x1 = juce::jmin (l.c1, (int) std::ceil (cx + hw) + 1);
    const int r0 = juce::jmax (l.r0, (int) std::floor (cy - hh)), r1 = juce::jmin (l.r1, (int) std::ceil (cy + hh) + 1);
    if (x0 >= x1 || r0 >= r1) return;
    fillIn (x0, x1, r0, r1);
    for (int row = r0; row < r1; ++row)
    {
        auto* __restrict px = l.row (row);
        const float* __restrict w = across.data();
        const float dy = std::abs ((float) row + 0.5f - cy) - hh + round;
        for (int x = x0; x < x1; ++x)
        {
            const float dx = std::abs ((float) x + 0.5f - cx) - hw + round;
            const float out = std::sqrt (juce::square (juce::jmax (0.0f, dx)) + juce::square (juce::jmax (0.0f, dy))) + juce::jmin (0.0f, juce::jmax (dx, dy)) - round;
            const float inside = clamp01 (0.5f - out), onEdge = inside * clamp01 (rim + 0.5f - std::abs (out + rim));
            px[x] = blended (px[x], ink, whole (256.0f * w[x] * (fill * inside + (edge - fill * edge) * onEdge)));
        }
    }
}

void ColumnRaster::upright (float x, float y0, float y1, float alpha)
{
    auto& l = *on;
    const float at = x * scale + phase.x, half = juce::jmax (0.5f, 0.35f * scale);
    const int r0 = juce::jmax (l.r0, (int) toY (y0)), r1 = juce::jmin (l.r1, (int) toY (y1));
    for (int column = juce::jmax (l.c0, (int) std::floor (at - half)); column < juce::jmin (l.c1, (int) std::ceil (at + half) + 1); ++column)
    {
        const float much = clamp01 (half + 0.5f - std::abs ((float) column + 0.5f - at));
        if (much <= 0.0f || r0 >= r1) continue;
        fillIn (column / tile, r0, r1);
        for (int row = r0; row < r1; ++row)
        {
            const float part = (((float) row + 0.5f - phase.y) / scale - y0) / (y1 - y0);
            auto& px = l.row (row)[column];
            px = blended (px, 0xffffffffu, whole (256.0f * alpha * much * clamp01 (3.3f * juce::jmin (part, 1.0f - part))));
        }
    }
}

} // namespace stvox
