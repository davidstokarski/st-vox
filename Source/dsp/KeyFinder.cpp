#include "KeyFinder.h"

namespace stvox
{

namespace
{
    constexpr float kLeast = 8.0f, kMost = 25.0f;        // seconds of singing it listens for
    constexpr float kEnough = 3.0f;                      // with less it doesn't answer even when asked to
    constexpr float kClear = 0.5f, kSettled = 0.97f;     // certainty to answer at all, and to answer before the time is up
    constexpr float kSure = 0.8f, kNamed = 16.0f;        // how sure of the root it wants to be until so many seconds have been sung
    constexpr int kFewest = 4;                           // different notes: with three, too many keys are as good
    constexpr float kResting = 8.0f;                     // semitones per second: faster is a slide
    constexpr float kLeaving = 0.6f, kLeft = 0.045f;     // so far from the middle of a note, for so long: it is over
    constexpr float kBreak = 0.06f, kPhraseEnd = 0.3f;   // pauses: a longer one ends a note, a phrase

    /** A scale and how melodies use it: the share of each semitone above the root, and how common the scale is. */
    struct Profile { Scale scale; float prior; std::array<float, 12> use; };
    constexpr Profile profiles[KeyFinder::Evidence::kScales] = {
        //                                     1     b2 2      b3     3      4      b5 5      b6     6      b7     7
        { Scale::major,         0.440f, { 0.20f, 0, 0.15f, 0,     0.18f, 0.10f, 0, 0.18f, 0,     0.11f, 0,     0.08f } },
        { Scale::naturalMinor,  0.505f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0, 0.17f, 0.07f, 0,     0.11f, 0     } },
        { Scale::harmonicMinor, 0.014f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0, 0.18f, 0.08f, 0,     0,     0.09f } },
        { Scale::melodicMinor,  0.002f, { 0.21f, 0, 0.13f, 0.18f, 0,     0.13f, 0, 0.18f, 0,     0.08f, 0,     0.09f } },
        { Scale::dorian,        0.020f, { 0.21f, 0, 0.13f, 0.17f, 0,     0.13f, 0, 0.17f, 0,     0.09f, 0.10f, 0     } },
        { Scale::mixolydian,    0.014f, { 0.20f, 0, 0.14f, 0,     0.17f, 0.12f, 0, 0.18f, 0,     0.10f, 0.09f, 0     } },
    };
    constexpr float kNoScale = 5.0f;                     // how common melodies without a scale are taken to be: it has to be convinced
    constexpr float kSpread = 0.25f;                     // semitones: how exactly notes are hit
    constexpr float kSlip = 0.03f;                       // the share of notes that belong nowhere
    constexpr float kTuning = 0.35f;                     // semitones: how far from A = 440 Hz singers are on the whole
    constexpr float kWeight = 2.2f, kFull = 0.3f;        // what a note counts for, once it is held for so many seconds
    constexpr float kEnd = 0.35f, kFirst = 0.6f;         // for the root: a phrase that ends there, the first note

    using Places = std::array<float, KeyFinder::Evidence::kPlaces>;

    /** Everything that depends only on how far a note lies above the root, in twentieths of a semitone. */
    struct Tables
    {
        std::array<Places, KeyFinder::Evidence::kScales + 1> likely {}, before {};      // of a note; of a scale at a place before any note is heard
        Places root {};                                  // how surely a note is the root
        Tables()
        {
            constexpr int fine = KeyFinder::Evidence::kFine, places = KeyFinder::Evidence::kPlaces, scales = KeyFinder::Evidence::kScales;
            const auto hit = [] (int place, int step)
            {
                const int d = (place - step * fine + places + places / 2) % places - places / 2;
                const float x = (float) d / (float) fine / kSpread;
                return std::exp (-0.5f * x * x);
            };
            const float height = 1.0f / (kSpread * std::sqrt (juce::MathConstants<float>::twoPi));
            for (int s = 0; s <= scales; ++s)
                for (int i = 0; i < places; ++i)
                {
                    float sum = 0.0f, all = 0.0f;
                    for (int step = 0; step < 12; ++step)
                    {
                        const float use = s < scales ? profiles[s].use[(size_t) step] : 1.0f;
                        sum += use * hit (i, step);
                        all += use;
                    }
                    likely[(size_t) s][(size_t) i] = std::log ((1.0f - kSlip) * height * sum / all + kSlip / 12.0f);
                    const float off = (float) ((i + fine / 2) % fine - fine / 2) / (float) fine / kTuning;
                    before[(size_t) s][(size_t) i] = std::log (s < scales ? profiles[s].prior : kNoScale) - 0.5f * off * off;
                }
            for (int i = 0; i < places; ++i) root[(size_t) i] = hit (i, 0);
        }
    };
    const Tables& tables() { static const Tables t; return t; }

    int placeOf (float pitch) noexcept
    {
        constexpr int places = KeyFinder::Evidence::kPlaces;
        return ((juce::roundToInt (pitch * (float) KeyFinder::Evidence::kFine) % places) + places) % places;
    }
}

KeyFinder::KeyFinder() { tables(); }                     // made here, not on the audio thread

void KeyFinder::Evidence::add (float pitch, float seconds, bool endsPhrase) noexcept
{
    const auto& t = tables();
    const int place = placeOf (pitch);
    const float weight = kWeight * juce::jmin (1.0f, seconds / kFull);
    const float home = (count == 0 && seconds > 0.12f ? kFirst : 0.0f) + (endsPhrase ? kEnd * juce::jlimit (0.3f, 1.0f, seconds * 2.0f) : 0.0f);
    for (int r = 0; r < kPlaces; ++r)
    {
        const auto above = (size_t) (place >= r ? place - r : place - r + kPlaces);
        for (size_t s = 0; s < score.size(); ++s) score[s][(size_t) r] += weight * t.likely[s][above];
        if (home > 0.0f) for (size_t s = 0; s < kScales; ++s) score[s][(size_t) r] += home * t.root[above];
    }
    if (count < kNotes) notes[(size_t) count++] = (uint8_t) place;
}

KeyFinder::Judgement KeyFinder::judge (const Evidence& e) noexcept
{
    constexpr int fine = Evidence::kFine, places = Evidence::kPlaces, scales = Evidence::kScales;
    Judgement out;
    if (e.count == 0) return out;
    const auto& t = tables();
    float top = -1.0e9f;
    for (size_t s = 0; s < e.score.size(); ++s)
        for (size_t r = 0; r < (size_t) places; ++r) top = juce::jmax (top, e.score[s][r] + t.before[s][r]);

    // every place of a root belongs to the nearest key
    std::array<float, 12 * scales> score {};
    std::array<int, 12 * scales> best {};                // the likeliest place
    std::array<float, 12 * scales> most {};
    float total = 1.0e-9f;
    for (int s = 0; s <= scales; ++s)
        for (int r = 0; r < places; ++r)
        {
            const float p = std::exp (e.score[(size_t) s][(size_t) r] + t.before[(size_t) s][(size_t) r] - top);
            total += p;
            if (s == scales) continue;
            const auto key = (size_t) (s * 12 + (r + fine / 2) / fine % 12);
            score[key] += p;
            if (p > most[key]) { most[key] = p; best[key] = r; }
        }

    const auto keyAt = [&] (size_t i) { return Key { (int) (i % 12), profiles[i / 12].scale, score[i] / total }; };
    const auto first = (size_t) (std::max_element (score.begin(), score.end()) - score.begin());
    const auto mask = keyAt (first).mask();
    float same = 0.0f;
    for (size_t i = 0; i < score.size(); ++i) if (const auto k = keyAt (i); k.mask() == mask) same += k.likelihood;
    unsigned used = 0;                                   // the different notes, counted from that root
    for (int i = 0; i < e.count; ++i) used |= 1u << (((int) e.notes[(size_t) i] - best[first] + places + fine / 2) / fine % 12);
    int different = 0;
    for (; used != 0; used &= used - 1) ++different;
    out.certainty = different >= kFewest ? same : 0.0f;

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
    evidence = {};
    rested = {};
    sung = sinceJudged = silence = 0.0f;
    calm = speed = origin = middle = length = away = lastPitch = lastLength = 0.0f;
    sounding = false;
    read = -1;
    heard = 0.0f;
    publish ({});
}

/** The note that was sung is over: its pitch is the one it was below for half of the time. */
void KeyFinder::endNote() noexcept
{
    if (length >= 0.05f)                                 // or it was passed through
    {
        if (lastLength > 0.0f) evidence.add (lastPitch, lastLength, false);
        float sum = 0.0f;
        size_t i = 0;
        while (i + 1 < rested.size() && (sum += rested[i]) < 0.5f * length) ++i;
        lastPitch = origin + (float) i / 20.0f - 2.0f;
        lastLength = length;
    }
    rested = {};
    length = away = 0.0f;
}

void KeyFinder::endPhrase() noexcept
{
    endNote();
    if (lastLength <= 0.0f) return;
    evidence.add (lastPitch, lastLength, true);
    lastLength = 0.0f;
    publish (judge (evidence));
}

/** With the notes that are still waiting to be told whether they end a phrase: somebody may ask for the answer at any time. */
KeyFinder::Judgement KeyFinder::judgeSoFar() const noexcept
{
    if (lastLength <= 0.0f) return judge (evidence);
    auto all = evidence;
    all.add (lastPitch, lastLength, false);
    return judge (all);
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
    if (read < 0) read = marks.size();

    for (; read < marks.size(); ++read)
    {
        if (read < marks.oldest()) continue;
        const Mark m = marks[read];
        const auto seconds = (float) (m.period / sampleRate);
        if (! m.voiced)
        {
            silence += seconds;
            sounding = false;
            if (silence >= kBreak) endNote();
            if (silence >= kPhraseEnd) endPhrase();
            continue;
        }
        silence = 0.0f;

        // does the voice rest on a note, or is it on its way?
        if (! sounding) { calm = m.note; speed = 0.0f; sounding = true; }
        const float before = calm, follow = 1.0f - std::exp (-seconds / 0.012f);
        calm += follow * (m.note - calm);
        speed += follow * ((calm - before) / seconds - speed);
        if (length > 0.0f)
        {
            away = std::abs (calm - middle) > kLeaving ? away + seconds : juce::jmax (0.0f, away - seconds);
            if (away > kLeft) endNote();
        }
        if (std::abs (speed) < kResting && away <= 0.0f)
        {
            if (length <= 0.0f) origin = middle = calm;
            length += seconds;
            middle += (calm - middle) * seconds / juce::jmin (length, 0.3f);
            rested[(size_t) juce::jlimit (0, (int) rested.size() - 1, juce::roundToInt ((calm - origin + 2.0f) * 20.0f))] += seconds;
        }

        sung += seconds;
        sinceJudged += seconds;
        if (sinceJudged < 0.25f) continue;

        sinceJudged = 0.0f;
        const auto j = judgeSoFar();
        publish (j);
        // clear which notes, and for a while also which of the keys that share them
        const bool settled = j.certainty > kSettled && (sung > kNamed || j.answers[0].likelihood > kSure);
        heard = juce::jmax (heard.load(), juce::jmin (0.99f, sung / kMost), settled ? juce::jmin (0.99f, sung / kLeast) : 0.0f);
        if (sung >= kMost || (settled && sung >= kLeast))
        {
            endPhrase();
            conclude();
            return;
        }
    }
}

} // namespace stvox
