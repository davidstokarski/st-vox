#include "VocalEq.h"

namespace stvox
{

using namespace st::dsp;

EqBandSpec VocalEq::spec (int b, const Band& band, float scale) noexcept
{
    EqBandSpec s;
    s.shape = eqband::shape (b);
    s.freq = band.freq;
    s.gainDb = eqband::isCut (b) ? 0.0 : (double) juce::jlimit (-30.0f, 30.0f, band.gainDb * scale);
    s.q = band.q;
    s.order = eqband::isCut (b) ? eqband::orderForSlope (band.slope) : 2;
    return s;
}

double VocalEq::magnitudeDb (int b, const Band& band, float scale, double hz) noexcept
{
    if (! band.on) return 0.0;
    return eq::designAnalog (spec (b, band, scale)).magnitudeDb (hz);
}

void VocalEq::prepare (double sampleRate)
{
    fs = sampleRate;
    output.prepare (fs, 20.0);
    reset();
}

void VocalEq::reset() noexcept
{
    for (auto& s : slots) { s.filter.reset(); s.active = false; s.fade = 0.0f; }
    audition.reset();
    auditioned = -1;
    auditionMix = 0.0f;
    output.setCurrentAndTarget (output.getTarget());
}

void VocalEq::process (float* const* x, int nc, int n, const Params& p) noexcept
{
    for (int b = 0; b < eqband::count; ++b)
    {
        auto& s = slots[(size_t) b];
        Band want = p.bands[(size_t) b];
        want.freq = juce::jlimit (10.0f, (float) (fs * 0.49), want.freq);
        const bool cut = eqband::isCut (b);
        const bool on = p.on && want.on;

        // a band that does nothing (off or 0 dB) fades to flat first, then costs nothing
        if (! on)
        {
            if (! s.active) continue;
            if (cut && s.fade <= 0.0f) { s.active = false; continue; }
            want.gainDb = 0.0f;
        }
        else if (! cut && ! s.active && std::abs (want.gainDb * p.scale) < 0.005f) continue;

        const auto& d = s.design;
        const bool changed = ! s.active || want.slope != d.slope || ! juce::exactlyEqual (want.freq, d.freq) || ! juce::exactlyEqual (want.gainDb, d.gainDb)
                          || ! juce::exactlyEqual (want.q, d.q) || ! juce::exactlyEqual (p.scale, s.scale);
        if (changed)
        {
            if (! s.active && ! cut)
            {
                // start flat, so that the first move glides as well
                Band flat = want;
                flat.gainDb = 0.0f;
                s.filter.reset();
                s.filter.setDesign (eq::designDigital (spec (b, flat, 1.0f), fs), false);
            }
            else if (! s.active) s.filter.reset();
            s.filter.setDesign (eq::designDigital (spec (b, want, p.scale), fs), s.active || ! cut);
            s.design = want;
            s.scale = p.scale;
            s.active = true;
        }
        if (cut)
        {
            const float f0 = s.fade, step = (float) n / (float) (fs * 0.012);
            s.fade = on ? juce::jmin (1.0f, f0 + step) : juce::jmax (0.0f, f0 - step);
            const bool fading = f0 < 1.0f || s.fade < 1.0f;
            float t[2][64];
            if (fading)
                for (int c = 0; c < juce::jmin (nc, 2); ++c) std::copy_n (x[c], n, t[c]);
            if (nc == 2) s.filter.process (x[0], x[1], n);             // both sides at once: the same as one after the other
            else for (int c = 0; c < nc; ++c) s.filter.process (c, x[c], n);
            if (fading)
                for (int c = 0; c < juce::jmin (nc, 2); ++c)
                    for (int i = 0; i < n; ++i) x[c][i] = t[c][i] + (f0 + (s.fade - f0) * (float) (i + 1) / (float) n) * (x[c][i] - t[c][i]);
        }
        else if (nc == 2) s.filter.process (x[0], x[1], n);
        else for (int c = 0; c < nc; ++c) s.filter.process (c, x[c], n);
        s.filter.advance();
        if (! cut && std::abs (want.gainDb * p.scale) < 0.005f && ! changed) s.active = false;
    }

    // audition: only the range the band works on
    const int solo = p.on ? p.audition : -1;
    if (solo >= 0)
    {
        const auto& band = p.bands[(size_t) solo];
        if (solo != auditioned || ! juce::exactlyEqual (band.freq, auditionFreq) || ! juce::exactlyEqual (band.q, auditionQ))
        {
            EqBandSpec s;
            const auto kind = eqband::shape (solo);
            s.shape = kind == EqShape::lowCut || kind == EqShape::lowShelf ? EqShape::highCut
                    : kind == EqShape::highCut || kind == EqShape::highShelf ? EqShape::lowCut : EqShape::bandPass;
            s.freq = juce::jlimit (20.0, fs * 0.45, (double) band.freq);
            s.q = s.shape == EqShape::bandPass ? juce::jmax (1.0, (double) band.q) : 0.7071;
            s.order = 4;
            if (solo != auditioned) audition.reset();
            audition.setDesign (eq::designDigital (s, fs), solo == auditioned);
            auditioned = solo;
            auditionFreq = band.freq;
            auditionQ = band.q;
        }
    }
    if (auditioned >= 0 && (solo >= 0 || auditionMix > 0.0f))
    {
        const float m0 = auditionMix;
        auditionMix = solo >= 0 ? juce::jmin (1.0f, m0 + (float) n / (float) (fs * 0.01)) : juce::jmax (0.0f, m0 - (float) n / (float) (fs * 0.01));
        for (int c = 0; c < nc; ++c)
        {
            float t[64];
            std::copy_n (x[c], n, t);
            audition.process (c, t, n);
            for (int i = 0; i < n; ++i) x[c][i] += (m0 + (auditionMix - m0) * (float) (i + 1) / (float) n) * (t[i] - x[c][i]);
        }
        audition.advance();
        if (solo < 0 && auditionMix <= 0.0f) auditioned = -1;
    }

    output.setTarget (p.on ? dbToGain (p.outputDb) : 1.0f);
    if (output.isSmoothing() || ! juce::exactlyEqual (output.getCurrent(), 1.0f))
        for (int i = 0; i < n; ++i)
        {
            const float g = output.getNext();
            for (int c = 0; c < nc; ++c) x[c][i] *= g;
        }
}

} // namespace stvox
