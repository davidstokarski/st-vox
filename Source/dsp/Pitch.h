#pragma once
#include <st_shell/st_shell.h>

namespace stvox
{

/*  Pitch analysis and resynthesis shared by the Tune module and the harmonies (pitch-synchronous overlap-add, PSOLA).

      SampleRing     the recent past of a mono signal, addressed by absolute sample index, with 8-point sinc reads.
      PitchTracker   finds the pitch of a voice (normalised square difference on a low-passed copy) and places pitch
                     marks: one per period, always at the same point of the waveform.
      MarkTrack      the marks, in time order. Unvoiced stretches carry marks too (every 5 ms) so that "the nearest
                     mark" always tells what the voice is doing.
      PsolaVoice     rebuilds a voice from two-period grains taken at the marks: the spacing of the grains is the new
                     pitch, the speed they are read at moves the formants. Unvoiced stretches are copied untouched.

    Times are absolute sample positions (double / int64) of the signal the marks were made from. Everything here is
    allocation-free after prepare(). */

class SampleRing
{
public:
    void prepare (int minimumSize);
    void reset() noexcept;
    void write (const float* x, int n) noexcept;

    /** Samples written so far = index of the next sample. */
    int64_t end() const noexcept { return pos; }
    float at (int64_t i) const noexcept { return data[(size_t) (i & mask)]; }
    /** `count` samples from `first` on, every step-th one. */
    void copy (int64_t first, int step, float* to, int count) const noexcept;
    /** Band-limited read at a fractional position (sinc, 8 points). Needs samples up to 4 after t. */
    float read (double t) const noexcept
    {
        const auto i = (int64_t) std::floor (t);
        return readAt (i, kernel ((float) (t - (double) i)));
    }
    float readAt (int64_t i, const float* k) const noexcept
    {
        const auto base = (size_t) ((i - 3) & mask);
        const float* d = data.data() + base;         // the first samples are mirrored after the end: no wrap here
        using namespace st::dsp;
        const Float4 sum = load4 (d) * load4 (k) + load4 (d + 4) * load4 (k + 4);
        return (lane (sum, 0) + lane (sum, 1)) + (lane (sum, 2) + lane (sum, 3));
    }
    const float* rawData() const noexcept { return data.data(); }
    int64_t ringMask() const noexcept { return mask; }
    static const float* kernel (float fraction) noexcept;

private:
    static constexpr int kGuard = 8;
    std::vector<float> data;
    int64_t pos = 0, mask = 0;
};

//==============================================================================
struct Mark
{
    double time = 0.0;        // absolute sample position
    float period = 0.0f;      // samples (unvoiced: the 5 ms grid)
    float left = 0.0f, right = 0.0f;   // distance to the neighbouring marks
    bool voiced = false;
    float note = 0.0f;        // pitch as a (fractional) MIDI note
    float vibrato = 0.0f;     // how surely the pitch is swinging around its note, 0..1
    int target = 0;           // the scale note it belongs to
    // filled in by the harmonies:
    float sway = 0.0f;        // vibrato and drift alone: what the pitch does around its note, without the way to another one
    float settled = 0.0f;     // 1 on a note, 0 on the way to another
};

class MarkTrack
{
public:
    static constexpr int kSize = 512;
    void reset() noexcept { count = 0; }
    void add (Mark) noexcept;
    int64_t size() const noexcept { return count; }
    bool empty() const noexcept { return count == 0; }
    const Mark& operator[] (int64_t i) const noexcept { return marks[(size_t) (i & (kSize - 1))]; }
    const Mark& last() const noexcept { return (*this)[count - 1]; }
    int64_t oldest() const noexcept { return std::max<int64_t> (0, count - kSize + 1); }
    /** Index of the mark nearest to t (-1 when there are none). */
    int64_t nearest (double t) const noexcept;
    /** The first voiced mark in (from, to], or -1. */
    int64_t firstVoiced (double from, double to) const noexcept;

private:
    std::array<Mark, kSize> marks {};
    int64_t count = 0;
};

//==============================================================================
/** Finds the pitch of a voice and marks its pulses.

    Every few milliseconds the newest stretch of the voice is compared with itself at every possible period. The best few
    periods stay in the running as candidates, together with "no voice"; what counts is the cheapest path through all of
    them (Viterbi), so a single doubtful moment - a creak, a breath, a consonant - neither moves the pitch by an octave nor
    interrupts the voice. Marks are placed as late as the output allows: until then a better path can still change its mind. */
class PitchTracker
{
public:
    struct Frame { double time = 0.0; float period = 0.0f, clarity = 0.0f; };   // period 0 = unvoiced

    void prepare (double sampleRate);
    void reset() noexcept;
    /** latency: how many samples after its input the output is made. Low latency: a shorter window (the lowest note rises
        from 65 to 75 Hz) and marks placed as early as possible. */
    void setLatency (int samples, bool low) noexcept;
    void setReference (float hz) noexcept { reference = hz; }

    /** Analyses n new samples (n <= 64) and appends the marks they complete to the track. */
    void process (const float* x, int n, MarkTrack&) noexcept;

    const Frame& latest() const noexcept { return frames[(size_t) ((frameCount - 1) & (kFrames - 1))]; }
    /** The tracker's estimate around a time (interpolated between frames of the same note). */
    Frame at (double time) const noexcept;
    /** What is already known beyond a time: calls each (const Frame&) for the later frames, oldest first. */
    template <typename Fn>
    void beyond (double time, Fn&& each) const noexcept
    {
        int64_t i = frameCount;
        while (i > std::max<int64_t> (0, frameCount - 16) && frames[(size_t) ((i - 1) & (kFrames - 1))].time > time) --i;
        for (; i < frameCount; ++i) each (frames[(size_t) (i & (kFrames - 1))]);
    }
    float noteOf (float period) const noexcept { return 69.0f + 12.0f * std::log2 ((float) fs / period / reference); }

private:
    static constexpr int kFrames = 128, kCandidates = 8, kPath = 16;
    /** A period the voice may have in one frame; the first one of every frame is "no voice" (period 0). */
    struct Candidate { double time = 0.0; float period = 0.0f, clarity = 0.0f, total = 0.0f; int from = 0; bool refined = false; };
    struct Column { std::array<Candidate, kCandidates> options {}; int count = 1, chosen = -1; };

    void analyse() noexcept;
    void correlateAll() noexcept;
    void refine (Candidate&) const noexcept;
    void placeMarks (MarkTrack&) noexcept;
    float correlate (int64_t a, int64_t b, int half, int step) const noexcept;

    double fs = 48000.0;
    bool lowLatency = false;
    int latency = 0;
    float reference = 440.0f;
    st::dsp::Biquad lowPass1, lowPass2, highPass;
    st::dsp::OnePole tilt;
    SampleRing low;                // low-passed copy of the input: the marks are placed on it
    SampleRing dark;               // the same with the fundamental brought forward: the pitch is read from it
    int decimation = 4, hop = 128, sinceHop = 0;
    int minLag = 10, maxLag = 190, window = 240;   // decimated samples
    std::vector<float> work, nsdf;
    std::vector<double> prefix;
    std::array<Frame, kFrames> frames {};
    std::array<Column, kPath> path {};
    int64_t frameCount = 0;
    float loudest = -100.0f;       // dB, falling slowly: what lies far below it is not the singer
    float habit = 0.0f;            // the period around which the voice has been singing (0 = not known yet)
    float anchor = 0.0f;           // how strong the voice was when the marks' place in the waveform was chosen
    double grid = 240.0;           // unvoiced mark spacing
};

//==============================================================================
/** How a voice sounds, set once per block. */
struct VoiceSettings
{
    float formant = 1.0f;     // formant ratio (0.5..2)
    float gain = 1.0f;
    float unvoicedGain = 1.0f;   // extra gain of consonants and breaths
    double delay = 0.0;       // the voice follows the original this many samples later
};

class PsolaVoice
{
public:
    void prepare (double sampleRate) noexcept { fs = sampleRate; reset(); }
    void reset() noexcept;

    /** Adds the n samples from absolute time t0 on to `out`. nextRatio (const Mark& source, double time) is called exactly
        once for each new grain and returns its pitch ratio (ignored for unvoiced marks). */
    template <typename Fn>
    void render (const SampleRing& ring, const MarkTrack& track, double t0, float* out, int n, const VoiceSettings& settings, Fn&& nextRatio) noexcept
    {
        schedule (ring, track, t0, n, settings, nextRatio);
        mix (ring, t0, out, n);
    }
    /** The same for a stereo voice: the grains are planned once, on `ring` (the middle), and cut out of each side at the same
        places, so the image stays where it is. */
    template <typename Fn>
    void render (const SampleRing& ring, const std::array<SampleRing, 2>& sides, const MarkTrack& track, double t0, float* const* out, int n, const VoiceSettings& settings, Fn&& nextRatio) noexcept
    {
        schedule (ring, track, t0, n, settings, nextRatio);
        mixStereo (sides[0], sides[1], t0, out[0], out[1], n);
    }
    bool isIdle() const noexcept { return numGrains == 0; }

private:
    struct Grain { double time = 0.0, source = 0.0; float rate = 1.0f, left = 1.0f, right = 1.0f, gain = 1.0f; };
    static constexpr int kMaxGrains = 24;

    template <typename Fn>
    void schedule (const SampleRing& ring, const MarkTrack& track, double t0, int n, const VoiceSettings& settings, Fn&& nextRatio) noexcept
    {
        const double t1 = t0 + n;
        const double grid = fs * 0.005;
        if (! running || next < t0 - fs * 0.1 || next > t1 + fs * 0.2)
        {
            running = true;
            next = t0 + grid;
            previous = t0;
            previousVoiced = false;
        }
        const float rate = std::clamp (settings.formant, 0.5f, 2.0f);

        for (int guard = 0; guard < 64; ++guard)
        {
            // where the grain at `next` comes from: the mark nearest to its time
            double time = next;
            if (follow && followed >= track.oldest() && followed < track.size())
            {
                // the distance to the next mark may only have become known after the last grain was placed
                const float exact = std::max (8.0f, track[followed].right);
                time = previous + exact;
                if (numGrains > 0 && juce::exactlyEqual (grains[(size_t) (numGrains - 1)].time, previous) && previous >= t0)
                    grains[(size_t) (numGrains - 1)].right = exact / grains[(size_t) (numGrains - 1)].rate;
            }
            int64_t index = track.nearest (time - settings.delay);
            Mark m = index >= 0 ? track[index] : Mark {};
            if (! previousVoiced)
            {
                // a voiced stretch that starts within this step: begin exactly on its first mark
                const auto v = track.firstVoiced (previous - settings.delay + grid * 0.2, time - settings.delay + grid * 0.5);
                if (v >= 0) { index = v; m = track[v]; time = m.time + settings.delay; }
            }

            Grain g;
            const float step = std::max (8.0f, (float) (time - previous));
            g.left = m.voiced && previousVoiced ? std::max (8.0f, m.left) / rate : step;
            if (time - g.left >= t1) break;       // not due yet

            double spacing = grid;
            g.time = time;
            g.rate = rate;
            g.gain = settings.gain;
            if (m.voiced)
            {
                const float ratio = std::clamp (nextRatio (m, time), 0.25f, 4.0f);
                // an unchanged pitch follows the marks themselves, so the original comes out again
                follow = std::abs (ratio - 1.0f) < 0.0008f;
                spacing = std::max (8.0, (double) (follow ? m.right : m.period) / ratio);
                g.source = m.time;
                g.right = std::max (8.0f, m.right) / rate;
                // same power at any pitch and formant: for a flat spectrum first, then for this very sound
                g.gain *= std::sqrt ((float) spacing / (0.5f * (std::max (8.0f, m.left) + std::max (8.0f, m.right)) / rate));
                const bool untouched = follow && juce::exactlyEqual (rate, 1.0f);
                const float wanted = untouched ? 1.0f : loudness (ring, m, spacing * rate);
                balance = previousVoiced && ! untouched ? balance + 0.25f * (wanted - balance) : wanted;
                g.gain *= balance;
            }
            else
            {
                nextRatio (m, time);
                follow = false;
                g.gain *= settings.unvoicedGain;
                g.source = time - settings.delay;
                g.right = (float) grid;
            }

            // into, out of and between unvoiced grains the fades meet exactly
            if (! (m.voiced && previousVoiced) && numGrains > 0 && juce::exactlyEqual (grains[(size_t) (numGrains - 1)].time, previous) && previous >= t0)
                grains[(size_t) (numGrains - 1)].right = step;
            if (time - g.left < t0) g.left = std::max (8.0f, (float) (time - t0));

            if (numGrains == kMaxGrains) remove (0);
            grains[(size_t) numGrains++] = g;

            previous = time;
            previousVoiced = m.voiced;
            followed = index;
            next = time + spacing;
        }
    }

    /** How much louder the grains of a mark must be, `spacing` samples of the source apart, to sound as loud as the source.
        An "ee" has next to nothing to offer an octave higher, an "ah" has plenty. */
    float loudness (const SampleRing&, const Mark&, double spacing) const noexcept;
    void mix (const SampleRing&, double t0, float* out, int n) noexcept;
    void mixStereo (const SampleRing& leftRing, const SampleRing& rightRing, double t0, float* outL, float* outR, int n) noexcept;
    void remove (int index) noexcept;       // keeps the order: the last grain is the newest

    double fs = 48000.0, next = 0.0, previous = 0.0;
    bool running = false, previousVoiced = false, follow = false;
    int64_t followed = -1;            // the mark of the last grain
    float balance = 1.0f;
    std::array<Grain, kMaxGrains> grains {};
    int numGrains = 0;
};

} // namespace stvox
