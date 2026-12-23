#include "KeyFinder.h"
#include <bit>

namespace stvox
{

namespace
{
    constexpr float kLeast = 8.0f, kMost = 25.0f;        // seconds of singing it listens for
    constexpr float kEnough = 3.0f;                      // with less it doesn't answer even when asked to
    constexpr float kClear = 0.4f, kSettled = 0.92f;     // certainty to answer at all, and to answer before the time is up
    constexpr int kFewest = 4;                           // different notes: with three, too many keys are as good
    constexpr float kInside = 0.91f;                     // of the time must be spent on notes of the scale
    constexpr float kResting = 8.0f;                     // semitones per second: faster is a slide
    constexpr float kPhraseEnd = 0.3f;                   // a pause this long ends a phrase

    /** A scale and how melodies use it: the share of each semitone above the root, and how common the scale is. */
    struct Profile { Scale scale; float prior; std::array<float, 12> use; };
    constexpr Profile profiles[] = {
        //                                     1     b2 2      b3     3      4      b5     5      b6     6      b7     7
        { Scale::major,         0.440f, { 0.20f, 0, 0.15f, 0,     0.18f, 0.10f, 0,     0.18f, 0,     0.11f, 0,     0.08f } },
        { Scale::naturalMinor,  0.505f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0,     0.17f, 0.07f, 0,     0.11f, 0     } },
        { Scale::harmonicMinor, 0.014f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0,     0.18f, 0.08f, 0,     0,     0.09f } },
        { Scale::melodicMinor,  0.002f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0,     0.18f, 0,     0.08f, 0,     0.09f } },
        { Scale::dorian,        0.020f, { 0.21f, 0, 0.13f, 0.17f, 0,     0.13f, 0,     0.17f, 0,     0.09f, 0.10f, 0     } },
        { Scale::mixolydian,    0.014f, { 0.20f, 0, 0.14f, 0,     0.17f, 0.12f, 0,     0.18f, 0,     0.10f, 0.09f, 0     } },
        { Scale::blues,         0.005f, { 0.24f, 0, 0,     0.20f, 0,     0.15f, 0.08f, 0.18f, 0,     0,     0.15f, 0     } },
    };
    constexpr float kOutside = 0.006f;                   // share of a note that isn't in the scale: singers slide, melodies borrow
    constexpr float kPassing = 0.03f;                    // so much of any note is put down to slides
    constexpr float kEnd = 0.35f, kFirst = 0.6f;         // for the root: a phrase that ends there, the first note
}

void KeyFinder::Evidence::add (int n, float seconds, bool endsPhrase) noexcept
{
    if (seconds < 0.05f) return;                         // passed through
    const int pc = ((n % 12) + 12) % 12;
    if (first < 0 && seconds > 0.12f) first = pc;
    held[(size_t) pc] += juce::jmin (seconds, 0.9f);     // one long note isn't a melody
    counted[(size_t) pc] += juce::jmin (1.0f, seconds * 5.0f);
    if (endsPhrase) ended[(size_t) pc] += juce::jlimit (0.3f, 1.0f, seconds * 2.0f);
}

/** The share of each pitch class: half by the time it is held, half by how often it comes. */
static std::array<float, 12> sharesOf (const KeyFinder::Evidence& e) noexcept
{
    float held = 1.0e-9f, counted = 1.0e-9f, all = 1.0e-9f;
    for (size_t pc = 0; pc < 12; ++pc) { held += e.held[pc]; counted += e.counted[pc]; }
    std::array<float, 12> share {};
    for (size_t pc = 0; pc < 12; ++pc) all += share[pc] = juce::jmax (0.0f, 0.5f * (e.held[pc] / held + e.counted[pc] / counted) - kPassing);
    for (auto& v : share) v /= all;
    return share;
}

KeyFinder::Judgement KeyFinder::judge (const Evidence& e) noexcept
{
    Judgement out;
    float notes = 0.0f, ends = 0.0f;
    for (size_t pc = 0; pc < 12; ++pc) { notes += e.counted[pc]; ends += e.ended[pc]; }
    if (notes <= 0.0f) return out;
    const auto share = sharesOf (e);
    const float weight = 0.85f * 16.0f * (1.0f - std::exp (-notes / 16.0f));       // notes depend on each other: many of them count for less

    std::array<float, 12 * std::size (profiles)> score {};
    float top = -1.0e9f;
    for (size_t s = 0; s < std::size (profiles); ++s)
        for (size_t r = 0; r < 12; ++r)
        {
            const auto& p = profiles[s];
            float sum = std::log (p.prior) + kEnd * e.ended[r] / (1.0f + 0.2f * ends) + (e.first == (int) r ? kFirst : 0.0f);
            for (size_t i = 0; i < 12; ++i) sum += weight * share[(r + i) % 12] * std::log (juce::jmax (kOutside, p.use[i]));
            score[s * 12 + r] = sum;
            top = juce::jmax (top, sum);
        }
    float total = 0.0f;
    for (auto& s : score) { s = std::exp (s - top); total += s; }

    const auto keyAt = [&] (size_t i) { return Key { (int) (i % 12), profiles[i / 12].scale, score[i] / total }; };
    const auto mask = keyAt ((size_t) (std::max_element (score.begin(), score.end()) - score.begin())).mask();
    float same = 0.0f, in = 0.0f, held = 1.0e-9f;
    int used = 0;
    for (size_t i = 0; i < score.size(); ++i) if (const auto k = keyAt (i); k.mask() == mask) same += k.likelihood;
    for (int pc = 0; pc < 12; ++pc) { used += share[(size_t) pc] > 0.0f; if (contains (mask, pc)) in += e.held[(size_t) pc]; held += e.held[(size_t) pc]; }
    out.certainty = used >= kFewest && in > kInside * held ? same : 0.0f;

    for (auto& answer : out.answers)
    {
        const auto at = (size_t) (std::max_element (score.begin(), score.end()) - score.begin());
        answer = keyAt (at);
        score[at] = 0.0f;
    }
    return out;
}

juce::String KeyFinder::Key::text() const
{
    if (! isValid()) return {};
    const auto name = scale == Scale::naturalMinor ? juce::String ("Minor") : getScaleNames()[(int) scale].replace ("Harmonic", "Harm.").replace ("Melodic", "Mel.");
    return getRootNames()[root] + " " + name;
}

//==============================================================================
KeyFinder::Answers KeyFinder::getAnswers() const noexcept
{
    Answers a;
    for (size_t i = 0; i < a.size(); ++i)
        if (const int v = answers[i].load(); v >= 0) a[i] = { v % 16, (Scale) (v / 16 % 64), (float) (v / 1024) * 0.001f };
    return a;
}

void KeyFinder::publish (const Judgement& j) noexcept
{
    for (size_t i = 0; i < answers.size(); ++i)
    {
        const auto& k = j.answers[i];
        answers[i].store (k.isValid() ? k.root + 16 * (int) k.scale + 1024 * juce::roundToInt (1000.0f * k.likelihood) : -1);
    }
    clear = sung >= kEnough && j.certainty > kClear;
}

/** From either thread: only the first one to get here counts. */
void KeyFinder::conclude() noexcept
{
    if (! listening.exchange (false)) return;
    heard = 0.0f;
    outcome = (int) (clear ? Outcome::found : Outcome::unclear);
}

void KeyFinder::finish() noexcept
{
    if (beginning.exchange (false))                      // no audio has come since the start
    {
        listening = false;
        outcome = (int) Outcome::unclear;
    }
    else conclude();
}

void KeyFinder::forget() noexcept
{
    chooser.reset();
    evidence = {};
    sung = sinceJudged = silence = length = 0.0f;
    note = -1;
    cosine = sine = detune = calm = speed = 0.0f;
    read = -1;
    heard = 0.0f;
    publish ({});
}

void KeyFinder::endNote (bool endsPhrase) noexcept
{
    if (note >= 0) evidence.add (note, length, endsPhrase);
    note = -1;
    length = 0.0f;
}

void KeyFinder::follow (const MarkTrack& marks, double sampleRate) noexcept
{
    if (beginning.load (std::memory_order_relaxed))
    {
        forget();
        listening = true;
        beginning = false;
    }
    if (! listening) return;
    if (read < 0) { read = marks.size(); chooser.reset(); }

    for (; read < marks.size(); ++read)
    {
        if (read < marks.oldest()) continue;
        Mark m = marks[read];
        const auto seconds = (float) (m.period / sampleRate);
        if (! m.voiced)
        {
            chooser.rest (seconds);
            silence += seconds;
            if (note >= 0 && silence >= kPhraseEnd) endNote (true);
            calm = 0.0f;
            continue;
        }
        silence = 0.0f;

        // does the voice rest on a note, or is it on its way? (in semitones per second, without the trembling from pulse to pulse)
        if (calm <= 0.0f) { calm = m.note; speed = 0.0f; }
        const float before = calm, follow = 1.0f - std::exp (-seconds / 0.012f);
        calm += follow * (m.note - calm);
        speed += follow * ((calm - before) / seconds - speed);
        const bool rests = std::abs (speed) < kResting;

        // sharp or flat on the whole?
        if (rests)
        {
            const float fade = 1.0f - seconds / 6.0f;
            cosine = cosine * fade + seconds * std::cos (juce::MathConstants<float>::twoPi * m.note);
            sine = sine * fade + seconds * std::sin (juce::MathConstants<float>::twoPi * m.note);
            const float sure = std::sqrt (cosine * cosine + sine * sine);
            detune = sure > 0.0f ? std::atan2 (sine, cosine) / juce::MathConstants<float>::twoPi * juce::jmin (1.0f, sure) : 0.0f;
        }

        m.note -= detune;
        const int meant = chooser.choose (m, seconds, kChromaticMask, nullptr, sampleRate);
        if (meant != note) { endNote (false); note = meant; }
        if (rests || chooser.getVibrato() > 0.4f) length += seconds;
        sung += seconds;
        sinceJudged += seconds;
        if (sinceJudged < 0.25f) continue;

        sinceJudged = 0.0f;
        const auto j = judge (evidence);
        publish (j);
        const bool settled = j.certainty > kSettled;
        heard = juce::jmax (heard.load(), juce::jmin (0.99f, sung / kMost), settled ? juce::jmin (0.99f, sung / kLeast) : 0.0f);
        if (sung >= kMost || (settled && sung >= kLeast))
        {
            endNote (true);
            publish (judge (evidence));
            conclude();
            return;
        }
    }
}

} // namespace stvox
