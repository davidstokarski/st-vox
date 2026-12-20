#pragma once
#include <st_shell/st_shell.h>

namespace stvox
{

/** The longest block the engine works on. */
constexpr int kBlock = 64;

/** One float per sample of a block, with room for a last group of four. */
struct alignas (16) Row
{
    float v[kBlock + 4];
    float& operator[] (int i) noexcept { return v[i]; }
    const float& operator[] (int i) const noexcept { return v[i]; }
    operator float*() noexcept { return v; }
    operator const float*() const noexcept { return v; }
};

/** Multiplies one or two channels by a smoothed gain (the smoother moves on by n). */
inline void applyGain (st::dsp::LinearSmoother& gain, float* const* x, int nc, int n) noexcept
{
    if (! gain.isSmoothing())
    {
        const float g = gain.getCurrent();
        if (! juce::exactlyEqual (g, 1.0f))
            for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (x[c], g, n);
        return;
    }
    Row g;
    gain.fillRamp (g, n);
    for (int c = 0; c < nc; ++c) juce::FloatVectorOperations::multiply (x[c], g, n);
}

/** out = the louder of one or two channels, sample by sample (absolute values). */
inline void loudest (const float* const* x, int nc, int n, float* out) noexcept
{
    using namespace st::dsp;
    int i = 0;
    for (; i + 4 <= n; i += 4)
    {
        const Float4 a = magnitude (load4 (x[0] + i));
        store4 (out + i, nc > 1 ? larger (a, magnitude (load4 (x[1] + i))) : a);
    }
    for (; i < n; ++i) out[i] = nc > 1 ? juce::jmax (std::abs (x[0][i]), std::abs (x[1][i])) : std::abs (x[0][i]);
}

/** The largest of n values that are not negative. */
inline float highest (const float* x, int n) noexcept { return st::dsp::peakOf (x, n); }

} // namespace stvox
