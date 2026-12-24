#include "Params.h"
#include "dsp/Shape.h"

namespace stvox
{

using namespace st::params;

//==============================================================================
namespace eqband
{
    juce::String name (int band)
    {
        static const char* names[] = { "Low Cut", "Low Shelf", "Bell 1", "Bell 2", "Bell 3", "Bell 4", "High Shelf", "High Cut" };
        return names[juce::jlimit (0, (int) count - 1, band)];
    }

    st::dsp::EqShape shape (int band) noexcept
    {
        switch (band)
        {
            case lowCut:    return st::dsp::EqShape::lowCut;
            case lowShelf:  return st::dsp::EqShape::lowShelf;
            case highShelf: return st::dsp::EqShape::highShelf;
            case highCut:   return st::dsp::EqShape::highCut;
            default:        return st::dsp::EqShape::bell;
        }
    }

    int orderForSlope (int slopeIndex) noexcept
    {
        static constexpr int orders[] = { 1, 2, 4, 8 };
        return orders[juce::jlimit (0, 3, slopeIndex)];
    }
}

//==============================================================================
const char* moduleName (ModuleId m)
{
    static const char* names[] = { "Tune", "Gate", "Shape", "De-Esser", "EQ", "Compressor", "Saturation" };
    return names[juce::jlimit (0, (int) ModuleId::count - 1, (int) m)];
}

ModuleOrder ModuleOrder::fromNumber (int number) noexcept
{
    ModuleOrder o;
    auto left = o.modules;
    int n = juce::jlimit (0, variants - 1, number), weight = variants;
    for (int place = 0; place < movable; ++place)
    {
        weight /= movable - place;
        const int pick = n / weight;
        n %= weight;
        o.modules[(size_t) place] = left[(size_t) pick];
        for (int i = pick; i + 1 < movable - place; ++i) left[(size_t) i] = left[(size_t) i + 1];
    }
    return o;
}

int ModuleOrder::toNumber() const noexcept
{
    int n = 0, weight = variants;
    for (int place = 0; place < movable; ++place)
    {
        weight /= movable - place;
        int smaller = 0;
        for (int i = place + 1; i < movable; ++i) if (modules[(size_t) i] < modules[(size_t) place]) ++smaller;
        n += smaller * weight;
    }
    return n;
}

int ModuleOrder::placeOf (ModuleId m) const noexcept
{
    for (int i = 0; i < movable; ++i) if (modules[(size_t) i] == m) return i;
    return -1;
}

void ModuleOrder::move (ModuleId m, int place) noexcept
{
    int at = placeOf (m);
    if (at < 0) return;
    place = juce::jlimit (0, movable - 1, place);
    for (; at < place; ++at) std::swap (modules[(size_t) at], modules[(size_t) at + 1]);
    for (; at > place; --at) std::swap (modules[(size_t) at], modules[(size_t) at - 1]);
}

juce::String ModuleOrder::toText() const
{
    juce::StringArray names;
    for (auto m : modules) names.add (moduleName (m));
    return names.joinIntoString (", ");
}

const std::vector<NoteValue>& getNoteValues()
{
    static const std::vector<NoteValue> values {
        { "1/32", 0.125f }, { "1/16T", 1.0f / 6.0f }, { "1/16", 0.25f }, { "1/16D", 0.375f }, { "1/8T", 1.0f / 3.0f }, { "1/8", 0.5f },
        { "1/8D", 0.75f }, { "1/4T", 2.0f / 3.0f }, { "1/4", 1.0f }, { "1/4D", 1.5f }, { "1/2T", 4.0f / 3.0f }, { "1/2", 2.0f },
        { "1/2D", 3.0f }, { "1 bar", 4.0f }, { "2 bars", 8.0f }, { "4 bars", 16.0f } };
    return values;
}

juce::StringArray getNoteValueNames()
{
    juce::StringArray names;
    for (auto& v : getNoteValues()) names.add (v.name);
    return names;
}

juce::StringArray getTargetNames()
{
    juce::StringArray names;
    for (int i = 0; i < ShapeTargets::count(); ++i) names.add (ShapeTargets::name (i));
    return names;
}

juce::String compAmountId (CompType t)
{
    return t == CompType::opto ? ids::optoAmount : t == CompType::fet ? ids::fetAmount : ids::multiAmount;
}

juce::String compOutputId (CompType t)
{
    return t == CompType::opto ? ids::optoOutput : t == CompType::fet ? ids::fetOutput : ids::multiOutput;
}

//==============================================================================
const char* lockName (Lock l)
{
    switch (l)
    {
        case Lock::input:      return "Input gain";
        case Lock::inputMode:  return "Mono / Stereo";
        case Lock::monitoring: return "Tracking / Mixing";
        case Lock::key:        return "Key and reference pitch";
        case Lock::limiter:    return "Limiter";
        case Lock::output:     return "Output gain";
        case Lock::harmonies:  return "Harmonies";
        case Lock::count:
        default:               return "";
    }
}

juce::StringArray lockParameters (Lock l)
{
    switch (l)
    {
        case Lock::input:      return { ids::inputGain };
        case Lock::inputMode:  return { ids::inputMode };
        case Lock::monitoring: return { ids::monitoring };
        case Lock::key:
        {
            juce::StringArray a { ids::refPitch, ids::root, ids::scale };
            for (int i = 0; i < 12; ++i) a.add (ids::customNote (i));
            return a;
        }
        case Lock::limiter:    return { ids::limiterOn, ids::limiter };
        case Lock::output:     return { ids::outputGain };
        case Lock::harmonies:
        {
            juce::StringArray a { ids::harmoniesOn, ids::mainMute, ids::mainLevel, ids::harmLevel, ids::harmWidth, ids::harmRndPitch, ids::harmRndTime,
                                  ids::harmLowCut, ids::harmHighCut, ids::harmSnap, ids::midiOn, ids::midiHold, ids::midiUnison, ids::midiVoices, ids::midiSpread };
            for (int v = 0; v < limits::numVoices; ++v)
                for (auto* s : { "on", "interval", "octave", "level", "pan", "formant" })
                    a.add (ids::voice (v, s));
            for (int p = 0; p < limits::numPairs; ++p)
                a.add (ids::pairLink (p));
            return a;
        }
        case Lock::count:
        default: return {};
    }
}

juce::StringArray getSessionParameters() { return { ids::essListen, ids::bypass }; }

//==============================================================================
namespace
{
    using Range = juce::NormalisableRange<float>;

    float number (const juce::String& s, LoneComma lone = LoneComma::decimal) { return plainNumbers (s, lone).retainCharacters ("-+.0123456789").getFloatValue(); }

    /** A level whose lowest value means silence. */
    juce::AudioParameterFloatAttributes levelDb()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= limits::levelOff + 0.05f ? juce::String ("-inf dB") : formatDb (v, 1); })
            .withValueFromStringFunction ([] (const juce::String& s) { return juce::jmax (limits::levelOff, parseDb (s)); })
            .withLabel ("dB");
    }

    /** A gate threshold: its lowest value means "never closes". */
    juce::AudioParameterFloatAttributes gateDb()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= limits::gateOff + 0.05f ? juce::String ("Off") : formatDb (v, 1); })
            .withValueFromStringFunction ([] (const juce::String& s)
            {
                if (s.containsIgnoreCase ("off")) return limits::gateOff;
                const float v = parseDb (s);
                return s.trim().startsWithChar ('+') ? v : -std::abs (v);
            })
            .withLabel ("dB");
    }

    juce::AudioParameterFloatAttributes whole (const juce::String& unit, bool plus = true, int decimals = 0)
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([unit, plus, decimals] (float v, int)
            {
                auto text = decimals > 0 ? juce::String (v, decimals) : juce::String (juce::roundToInt (v));
                if (text.getFloatValue() == 0.0f) text = text.trimCharactersAtStart ("-");      // never "-0.0"
                return (plus && text.getFloatValue() > 0.0f ? "+" : "") + text + (unit.isNotEmpty() ? " " + unit : juce::String());
            })
            .withValueFromStringFunction ([] (const juce::String& s) { return number (s); })
            .withLabel (unit);
    }

    juce::AudioParameterFloatAttributes panText()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int)
            {
                const int p = juce::roundToInt (v);
                return p == 0 ? juce::String ("C") : juce::String (std::abs (p)) + (p < 0 ? "L" : "R");
            })
            .withValueFromStringFunction ([] (const juce::String& s)
            {
                const auto t = s.trim().toLowerCase();
                if (t.startsWithChar ('c')) return 0.0f;
                const float v = number (t);
                return t.endsWithChar ('l') ? -std::abs (v) : v;
            });
    }

    juce::AudioParameterFloatAttributes seconds()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 10.0f ? 2 : 1) + " s"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.trim().endsWithIgnoreCase ("ms") ? number (s, LoneComma::group) * 0.001f : number (s); })
            .withLabel ("s");
    }

    juce::AudioParameterFloatAttributes refHz()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " Hz"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return number (s); })
            .withLabel ("Hz");
    }

    juce::AudioParameterFloatAttributes lowCutHz()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v <= 20.5f ? juce::String ("Off") : formatHz (v); })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("off") ? 20.0f : parseHz (s); })
            .withLabel ("Hz");
    }

    juce::AudioParameterFloatAttributes highCutHz()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v >= 19900.0f ? juce::String ("Off") : formatHz (v); })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("off") ? 20000.0f : parseHz (s); })
            .withLabel ("Hz");
    }

    /** Tune's attack: at 0 % notes are left where they are sung. */
    juce::AudioParameterFloatAttributes percentOrOff()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v < 0.05f ? juce::String ("Off") : juce::String (juce::roundToInt (v)) + "%"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("off") ? 0.0f : number (s); })
            .withLabel ("%");
    }

    /** How far a closed gate turns the voice down. */
    juce::AudioParameterFloatAttributes depthDb()
    {
        return juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return v >= limits::gateFull - 0.05f ? juce::String ("Full") : "-" + juce::String (v, 1) + " dB"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.containsIgnoreCase ("full") ? limits::gateFull : std::abs (number (s)); })
            .withLabel ("dB");
    }

    using Group = juce::AudioProcessorParameterGroup;
    std::unique_ptr<Group> group (const char* id, const char* name) { return std::make_unique<Group> (id, name, " | "); }

    std::unique_ptr<juce::AudioParameterFloat> percent (const juce::String& id, const juce::String& name, float def, bool bipolar = false)
    {
        return makeFloat (id, name, linear (bipolar ? -100.0f : 0.0f, 100.0f, 0.1f), def, percentAttributes (bipolar));
    }

    std::unique_ptr<juce::AudioParameterFloat> gain (const juce::String& id, const juce::String& name, float range, float def = 0.0f)
    {
        return makeFloat (id, name, linear (-range, range, 0.01f), def, dbAttributes (1));
    }

    Range levelRange() { return Range (limits::levelOff, 6.0f, 0.01f, 2.6f); }
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    {
        auto g = group ("global", "Global");
        g->addChild (gain (ids::inputGain, "Input Gain", 24.0f));
        g->addChild (makeChoice (ids::inputMode, "Input Mode", { "Mono", "Stereo" }, 0));
        g->addChild (makeChoice (ids::monitoring, "Monitoring", { "Tracking", "Mixing" }, 1));
        g->addChild (makeFloat (ids::refPitch, "Reference Pitch", linear (limits::refPitchMin, limits::refPitchMax, 0.1f), 440.0f, refHz()));
        g->addChild (makeChoice (ids::root, "Root", getRootNames(), 0));
        g->addChild (makeChoice (ids::scale, "Scale", getScaleNames(), 0));
        for (int i = 0; i < 12; ++i)
            g->addChild (makeBool (ids::customNote (i), "Custom Scale " + getRootNames()[i], true));
        g->addChild (makeBool (ids::limiterOn, "Limiter", true));
        g->addChild (makeFloat (ids::limiter, "Limiter Ceiling", linear (-12.0f, 0.0f, 0.01f), 0.0f, dbAttributes (1)));
        g->addChild (gain (ids::outputGain, "Output Gain", 24.0f));
        g->addChild (makeBool (ids::bypass, "Bypass", false));
        g->addChild (makeBool (ids::correctionOn, "Correction", true));
        g->addChild (makeBool (ids::harmoniesOn, "Harmonies", true));
        g->addChild (makeBool (ids::effectsOn, "Effects", true));
        g->addChild (makeFloat (ids::moduleOrder, "Module Order", linear (0.0f, (float) (ModuleOrder::variants - 1), 1.0f), 0.0f,
                                juce::AudioParameterFloatAttributes()
                                    .withStringFromValueFunction ([] (float v, int) { return ModuleOrder::fromNumber (juce::roundToInt (v)).toText(); })
                                    .withValueFromStringFunction ([] (const juce::String& t) { return number (t); })
                                    .withAutomatable (false)));
        layout.add (std::move (g));
    }
    {
        auto g = group ("tune", "Tune");
        g->addChild (makeBool (ids::tuneOn, "Tune", false));
        g->addChild (makeFloat (ids::tuneSpeed, "Tune Attack", linear (0.0f, 100.0f, 0.1f), 50.0f, percentOrOff()));
        g->addChild (percent (ids::tuneTolerance, "Tune Tolerance", 0.0f));
        g->addChild (percent (ids::tuneHumanize, "Tune Humanize", 0.0f));
        g->addChild (makeFloat (ids::tuneShift, "Tune Shift", linear (-12.0f, 12.0f, 1.0f), 0.0f, whole ("")));
        g->addChild (makeFloat (ids::tuneFormant, "Tune Formant", linear (-12.0f, 12.0f, 0.01f), 0.0f, whole ("st", true, 1)));
        layout.add (std::move (g));
    }
    {
        auto g = group ("gate", "Gate");
        g->addChild (makeBool (ids::gateOn, "Gate", true));
        g->addChild (makeFloat (ids::gateOpen, "Gate Open", linear (limits::gateOff, 0.0f, 0.1f), limits::gateOff, gateDb()));
        g->addChild (makeFloat (ids::gateClose, "Gate Close", linear (limits::gateOff, 0.0f, 0.1f), limits::gateOff, gateDb()));
        g->addChild (makeFloat (ids::gateHold, "Gate Hold", skewed (0.0f, 1000.0f, 120.0f), 60.0f, msAttributes()));
        g->addChild (makeFloat (ids::gateDepth, "Gate Depth", linear (3.0f, limits::gateFull, 0.1f), limits::gateFull, depthDb()));
        g->addChild (makeFloat (ids::gateRelease, "Gate Release", skewed (5.0f, 1000.0f, 120.0f), 45.0f, msAttributes()));
        layout.add (std::move (g));
    }
    {
        auto g = group ("shape", "Shape");
        g->addChild (makeBool (ids::shapeOn, "Shape", true));
        g->addChild (percent (ids::shapeAmount, "Shape Amount", 100.0f));
        g->addChild (makeChoice (ids::shapeTarget, "Shape Target", getTargetNames(), 0));
        g->addChild (gain (ids::shapeTilt, "Shape Tilt", 6.0f));
        g->addChild (percent (ids::shapeDynamic, "Shape Dynamics", 0.0f));
        layout.add (std::move (g));
    }
    {
        auto g = group ("deesser", "De-Esser");
        g->addChild (makeBool (ids::essOn, "De-Esser", true));
        g->addChild (percent (ids::essAmount, "De-Esser Amount", 0.0f));
        g->addChild (makeChoice (ids::essIntensity, "De-Esser Intensity", { "Soft", "Medium", "Hard" }, 1));
        g->addChild (makeFloat (ids::essLow, "De-Esser Low Cut", logarithmic (1000.0f, 12000.0f), 5000.0f, hzAttributes()));
        g->addChild (makeFloat (ids::essHigh, "De-Esser High Cut", logarithmic (3000.0f, 20000.0f), 11000.0f, hzAttributes()));
        g->addChild (makeBool (ids::essLink, "De-Esser Link Cuts", false));
        g->addChild (makeBool (ids::essListen, "De-Esser Listen", false));
        layout.add (std::move (g));
    }
    {
        auto g = group ("eq", "EQ");
        g->addChild (makeBool (ids::eqOn, "EQ", true));
        g->addChild (makeFloat (ids::eqScale, "EQ Gain Scale", linear (0.0f, 200.0f, 0.1f), 100.0f, percentAttributes (false)));
        g->addChild (gain (ids::eqOutput, "EQ Output", 12.0f));
        static constexpr float freqs[] = { 80.0f, 160.0f, 320.0f, 900.0f, 2500.0f, 5500.0f, 10000.0f, 16000.0f };
        static constexpr float qs[]    = { 0.71f, 0.71f, 1.0f, 1.0f, 1.0f, 1.0f, 0.71f, 0.71f };
        for (int b = 0; b < eqband::count; ++b)
        {
            const auto n = "EQ " + eqband::name (b) + " ";
            g->addChild (makeBool (ids::eq (b, "on"), n + "On", ! eqband::isCut (b)));
            g->addChild (makeFloat (ids::eq (b, "freq"), n + "Frequency", logarithmic (20.0f, 20000.0f), freqs[b], hzAttributes()));
            g->addChild (makeFloat (ids::eq (b, "gain"), n + "Gain", linear (-24.0f, 24.0f, 0.01f), 0.0f, dbAttributes (1)));
            g->addChild (makeFloat (ids::eq (b, "q"), n + "Q", logarithmic (0.1f, 10.0f), qs[b], whole ("", false, 2)));
            if (eqband::isCut (b))
                g->addChild (makeChoice (ids::eq (b, "slope"), n + "Slope", { "6", "12", "24", "48" }, 1));
        }
        layout.add (std::move (g));
    }
    {
        auto g = group ("compressor", "Compressor");
        g->addChild (makeBool (ids::compOn, "Compressor", true));
        g->addChild (makeChoice (ids::compType, "Compressor Type", { "Opto", "FET", "Multi" }, 0));
        g->addChild (percent (ids::compAttack, "Compressor Attack", 50.0f));
        g->addChild (percent (ids::compRelease, "Compressor Release", 50.0f));
        g->addChild (makeFloat (ids::compListenCut, "Compressor Detector Low Cut", logarithmic (20.0f, 500.0f), 110.0f, lowCutHz()));
        g->addChild (percent (ids::compTube, "Compressor Tube", 0.0f));
        g->addChild (percent (ids::compMix, "Compressor Mix", 100.0f));
        g->addChild (percent (ids::optoAmount, "Opto Compression", 0.0f));
        g->addChild (makeChoice (ids::optoMode, "Opto Mode", { "Comp", "Limit" }, 0));
        g->addChild (gain (ids::optoOutput, "Opto Output", 12.0f));
        g->addChild (percent (ids::fetAmount, "FET Compression", 0.0f));
        g->addChild (makeChoice (ids::fetRatio, "FET Ratio", { "4:1", "6:1", "10:1" }, 0));
        g->addChild (gain (ids::fetOutput, "FET Output", 12.0f));
        g->addChild (percent (ids::multiAmount, "Multi Compression", 0.0f));
        g->addChild (makeChoice (ids::multiPreset, "Multi Mode", { "Dense", "Balanced", "Mid Focus" }, 1));
        g->addChild (gain (ids::multiOutput, "Multi Output", 12.0f));
        layout.add (std::move (g));
    }
    {
        auto g = group ("saturation", "Saturation");
        g->addChild (makeBool (ids::satOn, "Saturation", true));
        g->addChild (makeChoice (ids::satType, "Saturation Type", { "Tape", "Tube", "Digital" }, 0));
        g->addChild (percent (ids::satMix, "Saturation Mix", 0.0f));
        g->addChild (percent (ids::satDrive, "Saturation Drive", 40.0f));
        g->addChild (makeFloat (ids::satLowCut, "Saturation Low Cut", logarithmic (20.0f, 2000.0f), 20.0f, lowCutHz()));
        g->addChild (gain (ids::satOutput, "Saturation Output", 12.0f));
        layout.add (std::move (g));
    }
    {
        auto g = group ("harmonies", "Harmonies");
        g->addChild (makeBool (ids::mainMute, "Main Vocal Mute", false));
        g->addChild (makeFloat (ids::mainLevel, "Main Vocal Level", levelRange(), 0.0f, levelDb()));
        g->addChild (makeFloat (ids::harmLevel, "Harmonies Level", levelRange(), 0.0f, levelDb()));
        g->addChild (percent (ids::harmWidth, "Harmonies Width", 100.0f));
        g->addChild (percent (ids::harmRndPitch, "Harmonies Random Pitch", 25.0f));
        g->addChild (percent (ids::harmRndTime, "Harmonies Random Time", 25.0f));
        g->addChild (makeFloat (ids::harmLowCut, "Harmonies Low Cut", logarithmic (20.0f, 1000.0f), 120.0f, lowCutHz()));
        g->addChild (makeFloat (ids::harmHighCut, "Harmonies High Cut", logarithmic (1000.0f, 20000.0f), 20000.0f, highCutHz()));
        g->addChild (makeBool (ids::harmSnap, "Harmonies Scale Snap", false));
        g->addChild (makeBool (ids::midiOn, "Harmonies MIDI", false));
        g->addChild (makeBool (ids::midiHold, "Harmonies MIDI Hold", false));
        g->addChild (makeBool (ids::midiUnison, "Harmonies MIDI Unison", false));
        g->addChild (makeChoice (ids::midiVoices, "Harmonies MIDI Voices per Note", { "2", "4", "8" }, 0));
        g->addChild (makeFloat (ids::midiSpread, "Harmonies MIDI Spread", linear (0.0f, 50.0f, 0.1f), 12.0f, whole ("ct", false)));

        // Intervals count scale steps in a scale and semitones in Chromatic: these defaults are consonant either way.
        static constexpr int   interval[] = { 4, 7, -5, 0 };
        static constexpr int   octave[]   = { 0, 0, 0, -1 };
        static constexpr float pan[]      = { 45.0f, 75.0f, 100.0f, 25.0f };
        for (int p = 0; p < limits::numPairs; ++p)
            g->addChild (makeBool (ids::pairLink (p), "Harmony Pair " + juce::String (p + 1) + " Link", true));
        for (int v = 0; v < limits::numVoices; ++v)
        {
            const int p = v / 2;
            const bool right = (v & 1) != 0;
            const auto n = "Harmony " + juce::String (p + 1) + (right ? "R " : "L ");
            g->addChild (makeBool (ids::voice (v, "on"), n + "On", false));
            g->addChild (makeFloat (ids::voice (v, "interval"), n + "Interval", linear (-12.0f, 12.0f, 1.0f), (float) interval[p], whole ("")));
            g->addChild (makeFloat (ids::voice (v, "octave"), n + "Octave", linear (-1.0f, 1.0f, 1.0f), (float) octave[p], whole ("oct")));
            g->addChild (makeFloat (ids::voice (v, "level"), n + "Level", levelRange(), -9.0f, levelDb()));
            g->addChild (makeFloat (ids::voice (v, "pan"), n + "Pan", linear (-100.0f, 100.0f, 1.0f), right ? pan[p] : -pan[p], panText()));
            g->addChild (makeFloat (ids::voice (v, "formant"), n + "Formant", linear (-12.0f, 12.0f, 0.01f), 0.0f, whole ("st", true, 1)));
        }
        layout.add (std::move (g));
    }
    {
        auto g = group ("delay", "Delay");
        const auto notes = getNoteValueNames();
        const auto timeRange = skewed (1.0f, 2000.0f, 350.0f);
        g->addChild (makeBool (ids::delayOn, "Delay", false));
        g->addChild (makeChoice (ids::delayType, "Delay Type", { "Analog", "Multitap", "Tape", "Dual" }, 0));
        g->addChild (makeBool (ids::delaySync, "Delay Sync", true));
        g->addChild (makeFloat (ids::delayTime, "Delay Time", timeRange, 350.0f, msAttributes()));
        g->addChild (makeChoice (ids::delayNote, "Delay Note", notes, notes.indexOf ("1/4")));
        g->addChild (makeBool (ids::delaySyncR, "Delay Sync Right", true));
        g->addChild (makeFloat (ids::delayTimeR, "Delay Time Right", timeRange, 260.0f, msAttributes()));
        g->addChild (makeChoice (ids::delayNoteR, "Delay Note Right", notes, notes.indexOf ("1/8D")));
        g->addChild (percent (ids::delayFeedback, "Delay Feedback", 30.0f));
        g->addChild (percent (ids::delayMod, "Delay Modulation", 15.0f));
        g->addChild (percent (ids::delayDrive, "Delay Drive", 20.0f));
        g->addChild (percent (ids::delayWidth, "Delay Width", 60.0f));
        g->addChild (makeBool (ids::delayPingPong, "Delay Ping-Pong", false));
        g->addChild (makeFloat (ids::delayTaps, "Delay Taps", linear (1.0f, 6.0f, 1.0f), 4.0f, whole ("", false)));
        g->addChild (percent (ids::delayDiffusion, "Delay Diffusion", 0.0f));
        g->addChild (makeFloat (ids::delayLowCut, "Delay Low Cut", logarithmic (20.0f, 2000.0f), 180.0f, lowCutHz()));
        g->addChild (makeFloat (ids::delayHighCut, "Delay High Cut", logarithmic (1000.0f, 20000.0f), 6000.0f, highCutHz()));
        g->addChild (percent (ids::delayMain, "Delay Main Vocal Mix", 25.0f));
        g->addChild (percent (ids::delayHarm, "Delay Harmonies Mix", 25.0f));
        g->addChild (percent (ids::delayDuck, "Delay Duck", 0.0f));
        g->addChild (percent (ids::delayToReverb, "Delay to Reverb", 0.0f));
        layout.add (std::move (g));
    }
    {
        auto g = group ("reverb", "Reverb");
        g->addChild (makeBool (ids::reverbOn, "Reverb", false));
        g->addChild (makeChoice (ids::reverbType, "Reverb Type", { "Hall", "Plate", "Ambience" }, 1));
        g->addChild (makeFloat (ids::reverbPreDelay, "Reverb Pre-Delay", skewed (0.0f, 250.0f, 40.0f), 25.0f, msAttributes()));
        g->addChild (makeFloat (ids::reverbDecay, "Reverb Decay", logarithmic (0.1f, 20.0f), 1.8f, seconds()));
        g->addChild (percent (ids::reverbSize, "Reverb Size", 50.0f));
        g->addChild (percent (ids::reverbWidth, "Reverb Width", 100.0f));
        g->addChild (makeFloat (ids::reverbLowCut, "Reverb Low Cut", logarithmic (20.0f, 2000.0f), 200.0f, lowCutHz()));
        g->addChild (makeFloat (ids::reverbHighCut, "Reverb High Cut", logarithmic (1000.0f, 20000.0f), 10000.0f, highCutHz()));
        g->addChild (percent (ids::reverbMain, "Reverb Main Vocal Mix", 25.0f));
        g->addChild (percent (ids::reverbHarm, "Reverb Harmonies Mix", 40.0f));
        g->addChild (percent (ids::reverbDuck, "Reverb Duck", 0.0f));
        layout.add (std::move (g));
    }
    {
        auto g = group ("modulation", "Modulation");
        const auto notes = getNoteValueNames();
        g->addChild (makeBool (ids::modOn, "Modulation", false));
        g->addChild (makeChoice (ids::modType, "Modulation Type", { "Chorus", "Flanger", "Phaser" }, 0));
        g->addChild (makeBool (ids::modSync, "Modulation Sync", false));
        g->addChild (makeFloat (ids::modRate, "Modulation Rate", logarithmic (0.02f, 10.0f), 0.6f, whole ("Hz", false, 2)));
        g->addChild (makeChoice (ids::modNote, "Modulation Note", notes, notes.indexOf ("1 bar")));
        g->addChild (percent (ids::modDepth, "Modulation Depth", 50.0f));
        g->addChild (percent (ids::modWidth, "Modulation Width", 100.0f));
        g->addChild (percent (ids::modManual, "Modulation Manual", 50.0f));
        g->addChild (percent (ids::modMain, "Modulation Main Vocal Mix", 30.0f));
        g->addChild (percent (ids::modHarm, "Modulation Harmonies Mix", 50.0f));
        g->addChild (percent (ids::modToReverb, "Modulation to Reverb", 0.0f));
        g->addChild (makeFloat (ids::modLowCut, "Modulation Low Cut", logarithmic (20.0f, 2000.0f), 120.0f, lowCutHz()));
        g->addChild (makeFloat (ids::modHighCut, "Modulation High Cut", logarithmic (1000.0f, 20000.0f), 20000.0f, highCutHz()));
        layout.add (std::move (g));
    }
    {
        auto g = group ("doubler", "Doubler");
        g->addChild (makeBool (ids::doublerOn, "Doubler", false));
        g->addChild (percent (ids::doublerSpread, "Doubler Spread", 60.0f));
        g->addChild (makeFloat (ids::doublerDetune, "Doubler Detune", linear (0.0f, 50.0f, 0.1f), 12.0f, whole ("ct", false)));
        g->addChild (makeFloat (ids::doublerTiming, "Doubler Timing", linear (5.0f, 60.0f, 0.1f), 18.0f, msAttributes()));
        g->addChild (percent (ids::doublerTimbre, "Doubler Timbre", 35.0f));
        g->addChild (makeFloat (ids::doublerLowCut, "Doubler Low Cut", logarithmic (20.0f, 2000.0f), 120.0f, lowCutHz()));
        g->addChild (makeFloat (ids::doublerHighCut, "Doubler High Cut", logarithmic (1000.0f, 20000.0f), 12000.0f, highCutHz()));
        g->addChild (percent (ids::doublerToReverb, "Doubler to Reverb", 0.0f));
        g->addChild (makeFloat (ids::doublerLevel, "Doubler Level", levelRange(), -12.0f, levelDb()));
        layout.add (std::move (g));
    }
    return layout;
}

} // namespace stvox
