#pragma once
#include "KeyFinder.h"
#include "NoteChooser.h"

namespace stvox
{

/** Pitch correction: moves every note toward the nearest note of the scale.

      Attack      how fast (0 = not at all, just above = barely, 100 % = at once)
      Tolerance   notes closer than this to the scale note are left alone
      Humanize    holds back on sustained notes, so that vibrato and drift survive
      Shift       transposes: semitones in Chromatic, steps of the scale otherwise
      Formant     moves the vocal colour independently of the pitch

    It also keeps the pitch marks of its output: the harmonies are built from them, so there is one pitch tracker in the
    plugin. The tracker runs whenever Tune or the harmonies need it. Output: the input `latency` samples later. */
class Tune
{
public:
    struct Params
    {
        bool on = false, retune = true;
        float speed = 0.5f, tolerance = 0.0f, humanize = 0.0f;   // 0..1
        int shift = 0;
        float formant = 0.0f;       // semitones
        float reference = 440.0f;
        Scale scale = Scale::chromatic;
        ScaleMask mask = 0xfff;
    };

    void prepare (double sampleRate, int maxLatency);
    void reset() noexcept;
    /** Samples of delay of the output, and whether the tracker should favour latency over depth. */
    void setLatency (int samples, bool lowLatency) noexcept;

    /** In place, one or two channels of the same voice (the pitch is read from their middle). `tracking` = run the pitch
        tracker even while Tune is off. */
    void process (float* const* x, int numChannels, int n, const Params&, bool tracking) noexcept;

    /** Marks of the output signal, in samples of the output (add any later latency to place them in a later signal). */
    const MarkTrack& outputMarks() const noexcept { return outMarks; }

    /** Listens to the singer when asked to. */
    KeyFinder keyFinder;

    // for the display (audio thread values, read anywhere)
    std::atomic<float> meterNote { 0.0f };         // the sung pitch as a MIDI note; 0 = none
    std::atomic<float> meterOut { 0.0f };          // after correction
    std::atomic<float> meterCents { 0.0f };        // correction in cents
    std::atomic<int> meterTarget { -1 };           // the scale note
    st::LevelHistory history;                      // inDb = sung note, outDb = corrected note, grDb = cents, detDb = scale note (0 = silence)

private:
    float correct (const Mark& source, double time, const Params&) noexcept;
    void pushHistory (int n) noexcept;

    double fs = 48000.0;
    int latency = 0;
    SampleRing ring;                     // the voice, or the middle of both channels
    std::array<SampleRing, 2> sides;     // stereo only
    PitchTracker tracker;
    MarkTrack marks, outMarks;
    int64_t passed = 0;             // analysis marks already handed to outMarks while Tune is off
    PsolaVoice voice;
    st::dsp::LinearSmoother mix;    // 0 = the delayed input, 1 = resynthesised
    bool wasActive = false;

    // retune state
    NoteChooser chooser;
    int note = -1;
    float correction = 0.0f, slowError = 0.0f;
    double noteAge = 0.0, lastTime = 0.0, pause = 1.0;     // pause: seconds without voice
    bool sounding = false;
    int historyCount = 0, historyPeriod = 192;
    float lastFormant = 0.0f, cachedFormantRatio = 1.0f;
};

} // namespace stvox
