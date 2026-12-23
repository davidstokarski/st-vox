#include "Tune.h"

namespace stvox
{

//==============================================================================
// Tune
//==============================================================================
void Tune::prepare (double sampleRate, int maxLatency)
{
    fs = sampleRate;
    for (auto* r : { &ring, &sides[0], &sides[1] }) r->prepare (juce::jmax (maxLatency * 2, (int) (fs * 0.35)) + 4096);
    tracker.prepare (fs);
    voice.prepare (fs);
    mix.prepare (fs, 12.0);
    historyPeriod = juce::jmax (1, juce::roundToInt (fs * 0.008));
    history.setFrameRate (fs / historyPeriod);
    reset();
}

void Tune::reset() noexcept
{
    for (auto* r : { &ring, &sides[0], &sides[1] }) r->reset();
    tracker.reset();
    marks.reset();
    outMarks.reset();
    voice.reset();
    passed = 0;
    chooser.reset();
    keyFinder.restart();
    note = -1;
    correction = slowError = 0.0f;
    noteAge = lastTime = 0.0;
    pause = 1.0;
    sounding = false;
    mix.setCurrentAndTarget (mix.getTarget());
    wasActive = mix.getTarget() > 0.0f;
    meterNote = 0.0f; meterOut = 0.0f; meterCents = 0.0f; meterTarget = -1;
}

void Tune::setLatency (int samples, bool lowLatency) noexcept
{
    latency = samples;
    tracker.setLatency (samples, lowLatency);
}

float Tune::correct (const Mark& m, double time, const Params& p) noexcept
{
    const double dt = juce::jlimit (0.0, 0.05, (time - lastTime) / fs);
    lastTime = time;

    if (! m.voiced)
    {
        sounding = false;
        chooser.rest (dt);
        pause += dt;
        Mark u;
        u.time = time + latency;
        u.period = m.period > 0.0f ? m.period : (float) (fs * 0.005);
        outMarks.add (u);
        return 1.0f;
    }

    const int meant = chooser.choose (m, dt, p.mask, &tracker, fs);
    if (meant != note || ! sounding) noteAge = 0.0;
    note = meant;
    const float error = (float) note - m.note;                      // semitones
    if (! sounding)
    {
        // after a consonant the correction goes on where it was, after a rest it starts anew
        sounding = true;
        correction *= (float) std::exp (-pause / 0.06);
        correction = error > 0.0f ? juce::jlimit (0.0f, error, correction) : juce::jlimit (error, 0.0f, correction);
        slowError = error;
        pause = 0.0;
    }
    noteAge += dt;

    float wanted = 0.0f;
    float time63 = 0.06f;
    if (p.retune)
    {
        const float dead = p.tolerance * 0.5f;
        auto outside = [dead] (float e) { return e > dead ? e - dead : e < -dead ? e + dead : 0.0f; };
        slowError += (float) (1.0 - std::exp (-dt / 0.18)) * (error - slowError);
        // sustained notes: correct their slow average and let the movement around it live
        const float sustain = p.humanize * juce::jlimit (0.0f, 1.0f, (float) (noteAge - 0.12) / 0.25f);
        wanted = outside (error) + sustain * (outside (slowError) - outside (error));
        time63 = 0.4f * std::pow (1.0f - p.speed, 2.2f) + sustain * 0.05f;
    }
    correction += (time63 < 1.0e-4f ? 1.0f : (float) (1.0 - std::exp (-dt / time63))) * (wanted - correction);

    float shift = 0.0f;
    int target = note;
    if (p.shift != 0)
    {
        target = p.scale == Scale::chromatic ? note + p.shift : moveInScale (note, p.shift, p.mask);
        shift = (float) (target - note);
    }
    const float ratio = std::exp2 ((correction + shift) / 12.0f);

    Mark out;
    out.time = time + latency;
    out.period = m.period / ratio;
    out.voiced = true;
    out.note = m.note + correction + shift;
    out.target = target;
    out.vibrato = chooser.getVibrato();
    outMarks.add (out);

    meterNote = m.note;
    meterOut = out.note;
    meterCents = correction * 100.0f;
    meterTarget = target;
    return ratio;
}

void Tune::process (float* const* x, int nc, int n, const Params& p, bool tracking) noexcept
{
    using namespace st::dsp;
    const bool stereo = nc > 1;
    alignas (16) float middle[64];
    const float* midPtr = x[0];
    if (stereo)
    {
        const Float4 half = four (0.5f);
        int i = 0;
        for (; i + 4 <= n; i += 4) store4 (middle + i, half * (load4 (x[0] + i) + load4 (x[1] + i)));
        for (; i < n; ++i) middle[i] = 0.5f * (x[0][i] + x[1][i]);
        for (size_t c = 0; c < 2; ++c) sides[c].write (x[c], n);
        midPtr = middle;
    }
    ring.write (midPtr, n);
    const double t0 = (double) (ring.end() - n - latency);          // input time of the first output sample
    const bool active = p.on && latency > 0;

    if (active || tracking || mix.getCurrent() > 0.0f)
    {
        tracker.setReference (p.reference);
        tracker.process (midPtr, n, marks);
        keyFinder.follow (marks, fs);
    }

    if (active && ! wasActive) { voice.reset(); sounding = false; passed = marks.size(); }
    if (! active && wasActive) passed = marks.size();
    wasActive = active;
    mix.setTarget (active ? 1.0f : 0.0f);

    const bool steadyWet = active && ! mix.isSmoothing() && juce::exactlyEqual (mix.getCurrent(), 1.0f);
    if (! steadyWet)
    {
        // the delayed input (contiguous chunked copy from SampleRing)
        for (int c = 0; c < nc; ++c)
        {
            const auto& from = stereo ? sides[(size_t) c] : ring;
            const float* raw = from.rawData();
            const int64_t mask = from.ringMask();
            const int64_t size = mask + 1;
            int64_t r = (from.end() - n - latency) & mask;
            const int first = juce::jmin (n, (int) (size - r));
            std::copy_n (raw + r, first, x[c]);
            if (first < n) std::copy_n (raw, n - first, x[c] + first);
        }
    }

    if (active || mix.getCurrent() > 0.0f)
    {
        if (! juce::exactlyEqual (p.formant, lastFormant))
        {
            lastFormant = p.formant;
            cachedFormantRatio = std::exp2 (p.formant / 12.0f);
        }
        VoiceSettings s;
        s.formant = cachedFormantRatio;
        auto ratio = [&] (const Mark& m, double time) { return active ? correct (m, time, p) : 1.0f; };
        if (steadyWet)
        {
            for (int c = 0; c < nc; ++c) std::fill_n (x[c], n, 0.0f);
            if (stereo) voice.render (ring, sides, marks, t0, x, n, s, ratio);
            else voice.render (ring, marks, t0, x[0], n, s, ratio);
        }
        else
        {
            alignas (16) float wetL[64] {}, wetR[64] {};
            float* const wet[2] { wetL, wetR };
            if (stereo) voice.render (ring, sides, marks, t0, wet, n, s, ratio);
            else voice.render (ring, marks, t0, wetL, n, s, ratio);
            for (int i = 0; i < n; ++i)
            {
                const float m = mix.getNext();
                for (int c = 0; c < nc; ++c) x[c][i] += m * (wet[c][i] - x[c][i]);
            }
        }
    }
    if (! active)
    {
        // pass the marks of the input on, with the scale notes the harmonies need
        for (; passed < marks.size(); ++passed)
        {
            if (passed < marks.oldest()) continue;
            Mark m = marks[passed];
            m.time += latency;
            if (m.voiced)
            {
                note = chooser.choose (marks[passed], m.period / fs, p.mask, &tracker, fs);
                m.target = note;
                m.vibrato = chooser.getVibrato();
                meterNote = m.note;
                meterOut = m.note;
                meterTarget = note;
            }
            else chooser.rest (m.period / fs);
            sounding = m.voiced;
            outMarks.add (m);
        }
        meterCents = 0.0f;
    }
    if (! (active || tracking)) sounding = false;
    if (! sounding) { meterNote = 0.0f; meterOut = 0.0f; meterCents = 0.0f; meterTarget = -1; }
    pushHistory (n);
}

void Tune::pushHistory (int n) noexcept
{
    historyCount += n;
    if (historyCount < historyPeriod) return;
    historyCount -= historyPeriod;
    history.push ({ meterNote.load(), meterOut.load(), meterCents.load(), (float) juce::jmax (0, meterTarget.load()) });
}

} // namespace stvox
