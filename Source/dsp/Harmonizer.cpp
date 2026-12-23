#include "Harmonizer.h"

namespace stvox
{

void Harmonizer::prepare (double sampleRate)
{
    fs = sampleRate;
    ring.prepare ((int) (fs * 0.3) + 4096);
    for (auto& s : states) s.psola.prepare (fs);
    for (auto* pair : { &lowCut, &highCut })
        for (auto& f : *pair) f.prepare (2);
    lastLow = lastHigh = -1.0f;
    levelDecay64 = std::exp (-64.0f / (float) (fs * 0.15));
    reset();
}

void Harmonizer::reset() noexcept
{
    ring.reset();
    marks.reset();
    marksRead = 0;
    for (auto& s : states)
    {
        s.psola.reset();
        s.gain = 0.0f;
        s.started = false;
        s.level = 0.0f;
    }
    for (auto* pair : { &lowCut, &highCut })
        for (auto& f : *pair) f.reset();
    leadSounds = false;
    for (int v = 0; v < limits::numVoices; ++v) { meterNote[(size_t) v] = 0.0f; meterLevel[(size_t) v] = 0.0f; midiNote[(size_t) v] = -1; }
}

//==============================================================================
void Harmonizer::noteOn (int n) noexcept
{
    for (int i = 0; i < numHeld; ++i)
        if (held[(size_t) i] == n) return;
    if (numHeld == 0) waitingForNew = true;        // the first key of a new chord replaces what Hold was sustaining
    if (numHeld < (int) held.size()) held[(size_t) numHeld++] = n;
    notesChanged = true;
}

void Harmonizer::noteOff (int n) noexcept
{
    for (int i = 0; i < numHeld; ++i)
        if (held[(size_t) i] == n)
        {
            for (int j = i + 1; j < numHeld; ++j) held[(size_t) j - 1] = held[(size_t) j];
            --numHeld;
            notesChanged = true;
            return;
        }
}

void Harmonizer::allNotesOff() noexcept
{
    numHeld = 0;
    numSung = 0;
    notesChanged = true;
}

void Harmonizer::playbackStopped (const Params& p) noexcept
{
    if (p.hold) { numSung = numHeld = 0; notesChanged = true; }
}

void Harmonizer::assignVoices (const Params& p) noexcept
{
    const int most = p.unison ? limits::numVoices / juce::jmax (1, p.unisonVoices) : limits::numVoices;
    auto add = [&] (int note)
    {
        for (int i = 0; i < numSung; ++i) if (sung[(size_t) i] == note) return;
        if (numSung >= most)
        {
            const int drop = numSung - most + 1;                       // the oldest notes give way
            for (int i = drop; i < numSung; ++i) sung[(size_t) (i - drop)] = sung[(size_t) i];
            numSung -= drop;
        }
        sung[(size_t) numSung++] = note;
    };
    if (! p.hold || waitingForNew) numSung = 0;
    waitingForNew = false;
    for (int i = 0; i < numHeld; ++i) add (held[(size_t) i]);

    // the voices that take part: the ones that are on (all eight if none is)
    bool any = false;
    for (auto& v : p.voices) any = any || v.on;
    int taking[limits::numVoices], count = 0;
    for (int v = 0; v < limits::numVoices; ++v)
        if (p.voices[(size_t) v].on || ! any) taking[count++] = v;

    int quota[limits::numVoices] {};
    for (int i = 0; i < numSung; ++i)
        quota[i] = p.unison ? p.unisonVoices : count / numSung + (i < count % numSung ? 1 : 0);

    std::array<int, limits::numVoices> next;
    next.fill (-1);
    int used[limits::numVoices] {};
    // a voice stays on its note while the note still has room for it
    for (int k = 0; k < count; ++k)
        for (int i = 0; i < numSung; ++i)
            if (states[(size_t) taking[k]].note == sung[(size_t) i] && used[i] < quota[i]) { next[(size_t) taking[k]] = sung[(size_t) i]; ++used[i]; break; }
    int i = 0;
    for (int k = 0; k < count; ++k)
    {
        if (next[(size_t) taking[k]] >= 0) continue;
        for (int tries = 0; tries < numSung; ++tries, i = (i + 1) % numSung)
            if (used[i] < quota[i]) break;
        if (numSung == 0 || used[i] >= quota[i]) break;
        next[(size_t) taking[k]] = sung[(size_t) i];
        ++used[i];
        i = (i + 1) % numSung;
    }

    // voices that share a note are detuned evenly across the spread
    for (int s = 0; s < numSung; ++s)
    {
        int members[limits::numVoices], m = 0;
        for (int v = 0; v < limits::numVoices; ++v) if (next[(size_t) v] == sung[(size_t) s]) members[m++] = v;
        for (int k = 0; k < m; ++k)
            states[(size_t) members[k]].detune = m > 1 ? ((k & 1) ? 1.0f : -1.0f) * (1.0f - (float) (k / 2) / (float) juce::jmax (1, (m + 1) / 2)) : 0.0f;
    }
    for (int v = 0; v < limits::numVoices; ++v)
    {
        auto& s = states[(size_t) v];
        if (s.note < 0 && next[(size_t) v] >= 0) s.started = false;        // sing the first note right away, no glide
        s.note = next[(size_t) v];
        midiNote[(size_t) v] = s.note;
    }
}

void Harmonizer::wander (State& s, int n) noexcept
{
    s.wait -= n;
    if (s.wait <= 0)
    {
        s.wait = (int) (fs * (0.16 + 0.34 * random.nextFloat()));
        s.pitchGoal = random.nextFloat() * 2.0f - 1.0f;
        s.timeGoal = random.nextFloat();
    }
    const float k = (float) n / (float) (fs * 0.14);
    s.pitchNow += juce::jmin (1.0f, k) * (s.pitchGoal - s.pitchNow);
    s.timeNow += juce::jmin (1.0f, k * 0.5f) * (s.timeGoal - s.timeNow);
}

/** Tells the lead's vibrato and drift from its way to another note. */
void Harmonizer::describe (Mark& m) noexcept
{
    const float seconds = m.period / (float) fs;
    auto toward = [seconds] (float& value, float goal, float time) { value += (1.0f - std::exp (-seconds / time)) * (goal - value); };
    if (! leadSounds) { centre = calm = m.note; stillFor = 0.0f; settled = 1.0f; }
    else if (std::abs (m.note - lastNote) > 0.4f) centre = calm = m.note;         // tuned hard: from one note straight to another
    leadSounds = true;
    lastNote = m.note;
    toward (calm, m.note, 0.03f);
    stillFor = std::abs (m.note - calm) < 0.2f ? stillFor + seconds : 0.0f;
    const bool swings = m.vibrato > 0.5f && std::abs (m.note - (float) m.target) < 1.6f, onNote = std::abs (m.note - (float) m.target) < 0.35f;
    const bool there = swings || onNote || stillFor > 0.05f;
    toward (settled, there ? 1.0f : 0.0f, there ? 0.04f : 0.006f);
    // the centre follows quickly on the way to another note, slowly on one
    const float away = std::abs (m.note - centre);
    toward (centre, m.note, swings ? 0.25f : away > 0.45f || ! there ? 0.004f : 0.15f);
    m.sway = settled * juce::jlimit (-1.5f, 1.5f, m.note - centre);
    m.settled = settled;
}

/** The semitones between a voice and a lead that is between two notes: each note of the scale has its own interval, and they
    blend into each other halfway. */
static float intervalBetween (float lead, int interval, Scale scale, ScaleMask mask) noexcept
{
    int below = nearestScaleNote (lead, mask);
    if ((float) below > lead) below = moveInScale (below, -1, mask);
    const int above = moveInScale (below, 1, mask);
    const float a = (float) intervalToSemitones (below, interval, scale, mask), b = (float) intervalToSemitones (above, interval, scale, mask);
    constexpr float kFlat = 0.2f;                      // semitones around a note that belong to it alone
    const float way = juce::jlimit (0.0f, 1.0f, (lead - (float) below - kFlat) / juce::jmax (0.2f, (float) (above - below) - 2.0f * kFlat));
    return a + way * (b - a);
}

bool Harmonizer::isActive (const Params& p) const noexcept
{
    if (! p.on) return false;
    if (p.midi) return true;
    for (auto& v : p.voices) if (v.on) return true;
    return false;
}

void Harmonizer::process (const float* in, int n, const MarkTrack& source, int markDelay, const Params& p, int soloMask, float* outL, float* outR) noexcept
{
    juce::FloatVectorOperations::clear (outL, n);
    juce::FloatVectorOperations::clear (outR, n);
    ring.write (in, n);

    // the lead's marks, moved to where they are in this signal
    for (marksRead = juce::jmax (marksRead, source.oldest()); marksRead < source.size(); ++marksRead)
    {
        Mark m = source[marksRead];
        m.time += markDelay;
        if (m.voiced) describe (m);
        else leadSounds = false;
        marks.add (m);
    }

    int setup = (p.midi ? 1 : 0) | (p.hold ? 2 : 0) | (p.unison ? 4 : 0) | (p.unisonVoices << 4);
    for (int v = 0; v < limits::numVoices; ++v) if (p.voices[(size_t) v].on) setup |= 1 << (12 + v);
    if (setup != lastSetup) { lastSetup = setup; notesChanged = true; }
    if (p.midi && notesChanged) { assignVoices (p); notesChanged = false; }
    if (! p.midi)
        for (int v = 0; v < limits::numVoices; ++v) { states[(size_t) v].note = -1; midiNote[(size_t) v] = -1; }

    bool any = false;
    const double t0 = (double) (ring.end() - n - latency);
    bool noneOn = true;
    for (auto& v : p.voices) noneOn = noneOn && ! v.on;

    for (int v = 0; v < limits::numVoices; ++v)
    {
        auto& s = states[(size_t) v];
        const auto& voice = p.voices[(size_t) v];
        bool sings = p.on && (p.midi ? s.note >= 0 && (voice.on || noneOn) : voice.on);
        if (soloMask != 0 && ((soloMask >> v) & 1) == 0) sings = false;
        const float goal = sings ? voice.gain * p.level : 0.0f;

        if (goal <= 0.0f && s.gain < 1.0e-5f)
        {
            if (s.started) { s.psola.reset(); s.started = false; }
            s.gain = 0.0f;
            s.level = 0.0f;
            meterNote[(size_t) v] = 0.0f;
            meterLevel[(size_t) v] = 0.0f;
            continue;
        }
        any = true;
        wander (s, n);

        VoiceSettings settings;
        settings.formant = p.formants ? std::exp2 (voice.formant / 12.0f) : 1.0f;
        settings.unvoicedGain = 0.65f;
        const float spreadTime = 0.25f + 0.75f * (float) ((v * 5) % 8) / 7.0f;         // every voice has its own lateness
        settings.delay = (double) (p.randomTime * (0.6f * spreadTime + 0.4f * s.timeNow) * 0.030f) * fs;

        const float cents = p.randomPitch * s.pitchNow * 24.0f + (p.midi ? s.detune * p.spread : 0.0f);
        float note = 0.0f;
        float mono[64] {};
        s.psola.render (ring, marks, t0, mono, n, settings, [&] (const Mark& m, double)
        {
            if (! m.voiced) { note = 0.0f; return 1.0f; }
            float line, goal;
            int setting;
            if (p.midi)
            {
                setting = s.note;
                line = (float) s.note;
                goal = line + (p.snap ? 0.0f : m.sway);
            }
            else
            {
                setting = voice.interval * 64 + voice.octave;
                const float own = (float) intervalToSemitones (m.target, voice.interval, p.scale, p.mask), octaves = 12.0f * (float) voice.octave;
                line = (float) m.target + own + octaves;
                if (p.snap) goal = line;
                else
                {
                    const float moving = p.scale == Scale::chromatic || m.settled > 0.999f ? own : intervalBetween (m.note, voice.interval, p.scale, p.mask);
                    goal = m.note + octaves + moving + m.settled * (own - moving);
                }
            }
            // another key, interval or octave: a short glide. The lead's own steps are followed as they are, snapped ones a little rounder
            if (! s.started) { s.started = true; s.glide = 0.0f; }
            else
            {
                if (setting != s.setting) s.glide += s.line - line;
                else if (p.snap && ! p.midi) s.glide += s.line - line;
                s.glide *= std::exp (-m.period / (float) (fs * (p.snap && ! p.midi ? 0.008 : 0.012)));
            }
            s.setting = setting;
            s.line = line;
            note = goal + s.glide;
            return std::exp2 ((note - m.note + cents * 0.01f) / 12.0f);
        });
        if (note > 0.0f) meterNote[(size_t) v] = note;

        // level and position glide across the block
        const float k = juce::jmin (1.0f, (float) n / (float) (fs * (goal > s.gain ? 0.012 : 0.05)));
        const float g1 = s.gain + k * (goal - s.gain);
        const float panGoal = juce::jlimit (-1.0f, 1.0f, voice.pan * p.width);
        const float p1 = s.pan + juce::jmin (1.0f, (float) n / (float) (fs * 0.02)) * (panGoal - s.pan);
        const auto [l0, r0] = st::dsp::equalPowerPan (s.pan);
        float peak = 0.0f;
        if (juce::exactlyEqual (g1, s.gain) && juce::exactlyEqual (p1, s.pan))
        {
            using namespace st::dsp;
            const float g = g1, gL = g * l0, gR = g * r0;
            const Float4 vg = four (g), vL = four (gL), vR = four (gR);
            Float4 vpeak = four (0.0f);
            int i = 0;
            for (; i + 4 <= n; i += 4)
            {
                const Float4 xm = load4 (mono + i);
                vpeak = larger (vpeak, magnitude (xm * vg));
                store4 (outL + i, load4 (outL + i) + xm * vL);
                store4 (outR + i, load4 (outR + i) + xm * vR);
            }
            peak = juce::jmax (juce::jmax (lane (vpeak, 0), lane (vpeak, 1)), juce::jmax (lane (vpeak, 2), lane (vpeak, 3)));
            for (; i < n; ++i)
            {
                const float x = mono[i] * g;
                peak = juce::jmax (peak, std::abs (x));
                outL[i] += mono[i] * gL;
                outR[i] += mono[i] * gR;
            }
        }
        else
        {
            const auto [l1, r1] = st::dsp::equalPowerPan (p1);
            const float invN = 1.0f / (float) n;
            const float dg = (g1 - s.gain) * invN, dl = (l1 - l0) * invN, dr = (r1 - r0) * invN;
            for (int i = 0; i < n; ++i)
            {
                const float step = (float) (i + 1);
                const float x = mono[i] * (s.gain + step * dg);
                peak = juce::jmax (peak, std::abs (x));
                outL[i] += x * (l0 + step * dl);
                outR[i] += x * (r0 + step * dr);
            }
        }
        s.gain = g1;
        s.pan = p1;
        const float decay = n == 64 ? levelDecay64 : std::exp (-(float) n / (float) (fs * 0.15));
        s.level = juce::jmax (peak, s.level * decay);
        meterLevel[(size_t) v] = s.level;
        if (s.level < 1.0e-4f) meterNote[(size_t) v] = 0.0f;
    }

    if (! any) return;
    if (! juce::exactlyEqual (p.lowCut, lastLow))
    {
        lastLow = p.lowCut;
        lowCut[0].setParameters (st::dsp::BiquadType::highPass, fs, lastLow, 0.5412);
        lowCut[1].setParameters (st::dsp::BiquadType::highPass, fs, lastLow, 1.3066);
    }
    if (! juce::exactlyEqual (p.highCut, lastHigh))
    {
        lastHigh = p.highCut;
        const double f = juce::jmin ((double) lastHigh, fs * 0.45);
        highCut[0].setParameters (st::dsp::BiquadType::lowPass, fs, f, 0.5412);
        highCut[1].setParameters (st::dsp::BiquadType::lowPass, fs, f, 1.3066);
    }
    st::dsp::Biquad* chain[4];
    int chainCount = 0;
    if (lastLow > 20.5f)     { chain[chainCount++] = &lowCut[0];  chain[chainCount++] = &lowCut[1]; }
    if (lastHigh < 19900.0f) { chain[chainCount++] = &highCut[0]; chain[chainCount++] = &highCut[1]; }
    if (chainCount > 0)
        st::dsp::Biquad::processCascade (chain, chainCount, outL, outR, n);
}

} // namespace stvox
