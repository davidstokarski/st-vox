#pragma once
#include "../Params.h"

namespace stvox
{

/** Saturation, 4x oversampled, with the compressor's tube colour in the same oversampled section.

      Tape      a magnetic coating: soft and round, loud highs give way first
      Tube      a triode whose resting point moves: even harmonics that grow into the note
      Digital   hard-edged clipping

    Tape, Tube and the compressor's tube colour are the shell's analog parts (st_shell/dsp/Analog.h).

    Drive is loudness compensated (measured per type on a voice-like signal), so Mix compares fairly. The low cut keeps
    everything below it clean. */
class Saturation
{
public:
    struct Params
    {
        bool on = true;
        SatType type = SatType::tape;
        float mix = 0.0f, drive = 0.4f, lowCut = 20.0f, outputDb = 0.0f;
        float tube = 0.0f;             // the tube stage of the compressor, 0..1
    };

    void prepare (double sampleRate, int maxBlock);
    void reset() noexcept;
    int latencySamples() const noexcept { return latency; }
    void process (float* const* x, int numChannels, int n, const Params&) noexcept;

    /** The transfer curve of a type (for the display): input and output -1..1, including the level compensation. */
    static float shape (SatType, float drive, float x) noexcept;

private:
    static constexpr int kFactorIndex = 2;      // 4x
    st::dsp::Oversampler oversampler;
    st::dsp::DelayLine clean;
    double fs = 48000.0;
    int latency = 0;
    std::array<st::dsp::OnePole, 2> split;
    std::array<st::dsp::DcBlocker, 2> dc, driveDc;
    std::array<st::dsp::analog::Colour, 2> colour, tubeColour;
    bool colourRuns = false, tubeRuns = false;      // not running, they start at rest
    st::dsp::LinearSmoother mix, drive, tube, output { 1.0f }, engaged;
    juce::AudioBuffer<float> wet;
    float lastSplit = 0.0f;
    SatType type = SatType::tape, nextType = SatType::tape;
    float typeFade = 1.0f;
    float invTypeFade = 0.003f;
    float lastOutputDb = 1.0e9f, cachedOutputGain = 1.0f;
    float lastDrive0 = -1.0f, cachedDriveGain = 1.0f;
};

} // namespace stvox
