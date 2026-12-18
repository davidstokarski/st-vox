#pragma once
#include "../Params.h"

namespace stvox
{

/** The eight-band EQ of the vocal chain: low cut, low shelf, four bells, high shelf, high cut. */
class VocalEq
{
public:
    struct Band { bool on = false; float freq = 1000.0f, gainDb = 0.0f, q = 0.71f; int slope = 1; };
    struct Params
    {
        bool on = true;
        std::array<Band, eqband::count> bands;
        float scale = 1.0f;               // multiplies every gain
        float outputDb = 0.0f;
        int audition = -1;                // solo this band's range
    };

    void prepare (double sampleRate);
    void reset() noexcept;
    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    static st::dsp::EqBandSpec spec (int band, const Band&, float scale) noexcept;
    /** Response in dB at a frequency (for the display). */
    static double magnitudeDb (int band, const Band&, float scale, double hz) noexcept;

private:
    struct Slot
    {
        st::dsp::EqCascade filter;
        Band design;
        float scale = 1.0f;
        bool active = false;
        float fade = 0.0f;            // cuts fade in and out
    };
    double fs = 48000.0;
    std::array<Slot, eqband::count> slots;
    st::dsp::EqCascade audition;
    int auditioned = -1;
    float auditionFreq = 0.0f, auditionQ = 0.0f;
    float auditionMix = 0.0f;
    st::dsp::LinearSmoother output { 1.0f };
};

} // namespace stvox
