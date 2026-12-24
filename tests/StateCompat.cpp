// Sessions, presets and automation of 0.1.0 must come back unchanged: loads what the real 0.1.0 binary saved (tests/fixtures,
// see the README there) and compares every parameter, the editor's state, the Shape analysis, the latency and the sound.
// What this build saves must look the same as what 0.1.0 saved. Sessions that follow the pitch only have to be as loud (see followsPitch()).
//   StVoxPluginTests --state-compat [parts]     parts (they can run at the same time): values states window sound sound-window released
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "StateFixtures.h"
#include <st_shell/testing/st_test_app.h>
#include "StateCompatShared.h"
#if JUCE_MAC
 #include <AudioToolbox/AudioToolbox.h>
 #include <dlfcn.h>
 #pragma clang diagnostic ignored "-Wnullable-to-nonnull-conversion"   // AudioToolbox C API in tests
#endif

int runStateCompat (const juce::StringArray& parts);

using namespace stvox;

namespace
{
// The references come from the released arm64 binary. An optimised arm64 Mac build runs the same arithmetic, so there
// everything but the sound is compared exactly. Other CPUs round differently (libm, fused multiply-add).
// (-DSTVOX_OTHER_ARITHMETIC tries the tolerances with a build that doesn't fuse: -ffp-contract=off.)
#if JUCE_MAC && JUCE_ARM && ! JUCE_DEBUG && ! defined (STVOX_OTHER_ARITHMETIC)
constexpr bool sameArithmetic = true;
#else
constexpr bool sameArithmetic = false;
#endif

// Normalised values of a session loaded into a new instance. The table has 9 decimals: 6e-10 is its rounding, i.e. the same float.
// Elsewhere the logarithmic range may differ in the last bits: 1e-6 is a few of those, far below any parameter's smallest step.
constexpr double kValueTolerance = sameArithmetic ? 6.0e-10 : 1.0e-6;
// After a second trip (loaded over another session, saved and loaded again, presets): sessions hold plain values, and plain ->
// normalised -> plain can move the last bit or two (6e-8 each). The released version does the same; testOldBinary compares
// that bit for bit.
constexpr double kReloadTolerance = sameArithmetic ? 2.0e-7 : 1.0e-6;
// Plain values after another trip through the normalised float (24 bits), relative to the value (or to the range, around 0).
constexpr double kPlainTolerance = 2.0e-6;
// Sound: the kept samples (5 pieces of 1 ms per render) against the level of the piece, and the level of
// each of 64 stretches in dB. Rounding moves a splice between two pitch periods now and then. Measured with an arm64 build that
// doesn't fuse, and again with 1e-6 of noise on top of the voice: at most -38.9 dB (Sung by Nobody; nearly all below -70 dB) and 0.05 dB.
// The engine has become faster since the references were made and rounds differently, so this counts on every CPU.
constexpr double kSoundToleranceDb = -30.0, kLevelTolerance = 0.25;
// Tape, Tube and the compressor's tube colour were rebuilt on analog models after 0.1.1 and are meant to sound different. Sessions
// that use them keep their level, in every stretch above -50 dB; all others the samples themselves, as ever.
constexpr double kColouredLevelTolerance = 1.25;
constexpr double kQuietest = 1.0e-7;   // nothing below -140 dBFS counts

const char* const released = "0.1.0";
constexpr int numParameters = 229, numStates = 106, numPresets = 39;

int checks = 0, failures = 0, comparisons = 0;
void check (bool ok, const juce::String& what)
{
    ++checks;
    if (! ok) { ++failures; std::cout << "FAIL: " << what << "\n"; }
}

/** Many comparisons of one kind as one check: reports how many failed and the first few. */
struct Tally
{
    juce::String what;
    int count = 0, bad = 0;
    juce::StringArray examples;
    double worst = 0.0;

    explicit Tally (const juce::String& w) : what (w) {}
    ~Tally()
    {
        comparisons += count;
        check (bad == 0 && count > 0, what + ": " + juce::String (bad) + " of " + juce::String (count) + " wrong. " + examples.joinIntoString ("; "));
    }
    void add (bool ok, const juce::String& example)
    {
        ++count;
        if (! ok) { ++bad; if (examples.size() < 6) examples.add (example); }
    }
    void isNear (double got, double expected, double tolerance, const juce::String& name)
    {
        const double d = std::abs (got - expected);
        worst = juce::jmax (worst, d);
        add (d <= tolerance, name + " = " + juce::String (got, 9) + ", was " + juce::String (expected, 9));
    }
};

/** A fixture file (embedded, so the tool runs anywhere). */
juce::MemoryBlock embedded (const juce::String& fileName)
{
    juce::MemoryBlock mb;
    for (int i = 0; i < StateFixtures::namedResourceListSize; ++i)
        if (fileName == StateFixtures::originalFilenames[i])
        {
            int size = 0;
            const char* data = StateFixtures::getNamedResource (StateFixtures::namedResourceList[i], size);
            mb.append (data, (size_t) size);
        }
    check (! mb.isEmpty(), "fixture " + fileName + " is there");
    return mb;
}

/** A fixture, unpacked. */
juce::MemoryBlock unpack (const juce::String& fileName)
{
    const auto packed = embedded (fileName);
    juce::MemoryInputStream in (packed, false);
    juce::GZIPDecompressorInputStream z (&in, false, juce::GZIPDecompressorInputStream::gzipFormat);
    juce::MemoryBlock mb;
    z.readIntoMemoryBlock (mb);
    return mb;
}
juce::MemoryBlock table (const juce::String& fileName) { return unpack ("released-" + fileName + ".gz"); }

/** A file saved by a released version: "<state>.vst3" / "<state>.au" (what the host stores) or "user.stpreset". */
const juce::MemoryBlock& saved (const juce::String& fileName)
{
    static const auto files = []
    {
        std::map<juce::String, juce::MemoryBlock> all;
        const auto tar = unpack (juce::String ("sessions-") + released + ".tar.gz");
        const auto* d = static_cast<const char*> (tar.getData());
        for (size_t at = 0; at + 512 <= tar.getSize() && d[at] != 0;)
        {
            const auto size = (size_t) std::strtoull (juce::String (d + at + 124, 11).toRawUTF8(), nullptr, 8);
            if (at + 512 + size > tar.getSize()) break;
            all[juce::String (d + at)].append (d + at + 512, size);
            at += 512 + (size + 511) / 512 * 512;
        }
        return all;
    }();
    static const juce::MemoryBlock none;
    const auto it = files.find (fileName);
    check (it != files.end() && ! it->second.isEmpty(), "fixture " + fileName + " is there");
    return it == files.end() ? none : it->second;
}
const juce::MemoryBlock& session (const juce::String& state) { return saved (state + ".vst3"); }

juce::StringArray csvRow (const juce::String& line)
{
    juce::StringArray a;
    juce::String cell;
    bool quoted = false;
    for (auto t = line.getCharPointer(); ! t.isEmpty();)
    {
        const auto c = t.getAndAdvance();
        if (c == '"' && quoted && *t == '"') { cell << '"'; ++t; }
        else if (c == '"') quoted = ! quoted;
        else if (c == ',' && ! quoted) { a.add (cell); cell.clear(); }
        else cell << juce::String::charToString (c);
    }
    a.add (cell);
    return a;
}
juce::StringArray csvLines (const juce::String& file)
{
    auto lines = juce::StringArray::fromLines (table (file).toString());
    lines.removeEmptyStrings();
    return lines;
}

/** What the released plug-in told its host. */
struct Released
{
    struct Param
    {
        juce::String id, name, label, choices;
        juce::uint32 hostId = 0;
        double def = 0.0;
        int steps = 0;
        bool automatable = true;
        std::map<int, juce::String> text;                        // percent of the range -> host text
        std::vector<std::pair<juce::String, double>> typed;      // text typed in -> value
        std::map<juce::String, double> values;                   // state -> normalised value the old plug-in had after loading it
    };
    struct Render { int latency = 0; juce::uint32 input = 0; std::vector<juce::uint32> hashes; std::vector<float> levels; };

    std::vector<Param> params;                       // in host order (without the VST3 wrapper's own bypass)
    juce::StringArray states;
    std::map<juce::String, Render> renders;
    std::map<juce::String, int> latency;             // per state, at 48 kHz
    std::vector<juce::uint32> auList;
    int auSize = 0;                                  // the AU's binary: how testOldBinary recognises it
    juce::uint32 auHash = 0;

    Released()
    {
        const auto lines = csvLines ("params.csv");
        const auto head = csvRow (lines[0]);
        for (int i = head.indexOf ("default", false, head.indexOf ("automatable")); i < head.indexOf ("choices"); ++i) states.add (head[i]);
        for (int l = 1; l < lines.size(); ++l)
        {
            const auto c = csvRow (lines[l]);
            check (c.size() == head.size(), "row " + juce::String (l) + " of the parameter table");
            if (c.size() != head.size()) continue;
            auto at = [&] (const juce::String& column) { return c[head.indexOf (column)]; };
            Param p;
            p.id = at ("param_id");
            p.name = at ("name");
            p.label = at ("label");
            p.choices = at ("choices");
            p.hostId = (juce::uint32) at ("vst3_id").getLargeIntValue();
            p.def = at ("default").getDoubleValue();
            p.steps = at ("steps").getIntValue();
            p.automatable = at ("automatable") == "1";
            for (int i = 0; i < head.size(); ++i)
                if (head[i].startsWith ("text_")) p.text[head[i].substring (5).getIntValue()] = c[i];
            // ("default" is there twice: the default column, then the state of that name)
            const int first = head.indexOf ("choices") - states.size();
            for (int i = 0; i < states.size(); ++i) p.values[states[i]] = c[first + i].getDoubleValue();
            params.push_back (p);
        }
        std::map<juce::String, Param*> byId;
        for (auto& p : params) byId[p.id] = &p;
        for (auto& line : csvLines ("typed.csv"))
        {
            const auto c = csvRow (line);
            if (const auto it = byId.find (c[0]); it != byId.end()) it->second->typed.push_back ({ c[1], c[2].getDoubleValue() });
        }
        for (auto& line : csvLines ("host.csv"))
        {
            const auto c = csvRow (line);
            if (c[0].startsWith ("latency_")) latency[c[0].substring (8)] = c[1].getIntValue();
            if (c[0] == "binary_au") { auSize = c[1].getIntValue(); auHash = (juce::uint32) c[2].getHexValue32(); }
            if (c[0] == "au_parameter_list") for (int i = 1; i < c.size(); ++i) auList.push_back ((juce::uint32) c[i].getLargeIntValue());
            if (c[0] == "render")
            {
                auto& r = renders[c[1]];
                r.latency = c[2].getIntValue();
                r.input = (juce::uint32) c[3].getHexValue32();
                for (int i = 4; i < c.size(); ++i) r.hashes.push_back ((juce::uint32) c[i].getHexValue32());
            }
            if (c[0] == "levels") for (int i = 2; i < c.size(); ++i) renders[c[1]].levels.push_back (c[i].getFloatValue());
        }
        check ((int) params.size() == numParameters && (int) auList.size() == numParameters, "the released table has all parameters");
        check (states.size() == numStates && (int) latency.size() == numStates, "the released table has all states: " + juce::String (states.size()));
        check (renders.size() == compat::renderSpecs().size(), "all reference renders are there");
        for (auto& p : params) check (p.typed.size() == p.text.size() + compat::typedTexts().size(), p.id + ": all typed texts are there");
    }
};

juce::RangedAudioParameter* ranged (juce::AudioProcessorParameter* p) { return dynamic_cast<juce::RangedAudioParameter*> (p); }
int stepsOf (const juce::AudioProcessorParameter& p) { return p.isDiscrete() ? p.getNumSteps() : 0; }   // what hosts are told

/** Host-side ID of a parameter, as the JUCE VST3 and AU wrappers make it. */
juce::uint32 hostIdOf (const juce::String& paramId) { return (juce::uint32) paramId.hashCode() & 0x7fffffffu; }

void load (StVoxProcessor& p, const juce::MemoryBlock& mb) { p.setStateInformation (mb.getData(), (int) mb.getSize()); }

juce::MemoryBlock save (StVoxProcessor& p)
{
    juce::MemoryBlock mb;
    p.getStateInformation (mb);
    return mb;
}

/** What is in a saved state. */
struct Saved
{
    std::map<juce::String, double> plain;                  // parameters
    std::map<juce::String, juce::String> ui;               // the window's settings, the locks, the Shape analysis
    juce::String presetName, presetIndex, version, stateXml;
    std::unique_ptr<juce::XmlElement> xml;

    explicit Saved (const juce::MemoryBlock& mb) : xml (juce::AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()))
    {
        if (xml == nullptr) return;
        version = xml->getStringAttribute ("version");
        if (auto* s = xml->getChildByName ("STATE"))
        {
            stateXml = s->toString();
            presetName = s->getStringAttribute ("stPresetName");
            presetIndex = s->getStringAttribute ("stPresetIndex");
            // a parameter that wasn't in the session before has no value there (at its default)
            for (auto* e : s->getChildWithTagNameIterator ("PARAM")) if (e->hasAttribute ("value")) plain[e->getStringAttribute ("id")] = e->getDoubleAttribute ("value");
        }
        if (auto* u = xml->getChildByName ("UI"))
            for (int i = 0; i < u->getNumAttributes(); ++i) ui[u->getAttributeName (i)] = u->getAttributeValue (i);
    }
    double scale() const { const auto it = ui.find ("scale"); return it == ui.end() ? 1.0 : it->second.getDoubleValue(); }
};

/** A setting of the editor is what it was. Numbers may be written another way ("1", "1.0"); the window snaps to whole points. */
bool sameSetting (const juce::String& name, const juce::String& now, const juce::String& was)
{
    if (name == "shapeProfile" || now == was) return now == was;
    return now.containsOnly ("0123456789.-") && now.isNotEmpty() && std::abs (now.getDoubleValue() - was.getDoubleValue()) < (name == "scale" ? 1.0e-3 : 1.0e-6);
}

/** The editor's settings and the Shape analysis are as in the old session, under the same names. */
void expectUi (const juce::ValueTree& ui, const Saved& old, const juce::String& what, bool editorWasOpen = false)
{
    Tally t (what + ": editor state");
    for (auto& [name, value] : old.ui)
        t.add (ui.hasProperty (name) && sameSetting (name, ui.getProperty (name).toString(), value), name + " = " + ui.getProperty (name).toString() + ", was " + value);
    if (old.ui.empty()) t.add (editorWasOpen || ui.getNumProperties() == 0, "the old session has no editor state");
}

void expectValues (StVoxProcessor& p, const Released& rel, const juce::String& state, const juce::String& what,
                   double tolerance = kReloadTolerance, const juce::StringArray& except = {})
{
    Tally t (what);
    for (auto& r : rel.params)
    {
        if (except.contains (r.id)) continue;
        if (auto* q = p.apvts.getParameter (r.id)) t.isNear (q->getValue(), r.values.at (state), tolerance, r.id);
        else t.add (false, r.id + " is gone");
    }
}

double plainTolerance (double value, const juce::RangedAudioParameter& q)
{
    const auto& range = q.getNormalisableRange();
    const bool aroundZero = range.start <= 0.0f;
    return kPlainTolerance * juce::jmax (std::abs (value), aroundZero ? (double) (range.end - range.start) : 0.0);
}

/** A parameter of a spare instance, for its range. */
juce::RangedAudioParameter* paramOf (const juce::String& id)
{
    static StVoxProcessor spare;
    return spare.apvts.getParameter (id);
}

/** The same XML: elements, attributes and their order, and what is in them. Only the plug-in's version may differ; numbers may
    be off by the last bit of a second trip. The editor's settings may come in another order. */
void expectFormat (const juce::MemoryBlock& nowBlob, const juce::MemoryBlock& oldBlob, const juce::String& what)
{
    const Saved now (nowBlob), old (oldBlob);
    Tally t (what + ": saved in the released format");
    const std::function<void (const juce::XmlElement&, const juce::XmlElement&)> compare = [&] (const juce::XmlElement& a, const juce::XmlElement& b)
    {
        const auto name = b.getTagName() + (b.hasAttribute ("id") ? " " + b.getStringAttribute ("id") : juce::String());
        t.add (a.getTagName() == b.getTagName(), "<" + a.getTagName() + ">, was <" + name + ">");
        t.add (a.getNumAttributes() == b.getNumAttributes(), name + " has " + juce::String (a.getNumAttributes()) + " attributes, had " + juce::String (b.getNumAttributes()));
        const bool ui = b.hasTagName ("UI");
        for (int i = 0; i < juce::jmin (a.getNumAttributes(), b.getNumAttributes()); ++i)
        {
            const auto key = b.getAttributeName (i), x = ui ? a.getStringAttribute (key, "nothing") : a.getAttributeValue (i), y = b.getAttributeValue (i);
            if (ui) { t.add (sameSetting (key, x, y), name + ": " + key + " = " + x + ", was " + y); continue; }
            t.add (a.getAttributeName (i) == key, name + ": " + a.getAttributeName (i) + ", was " + key);
            if (key == "version" || x == y) continue;
            auto* q = key == "value" ? paramOf (b.getStringAttribute ("id")) : nullptr;
            t.add (key == "value" && std::abs (x.getDoubleValue() - y.getDoubleValue()) <= (q != nullptr ? plainTolerance (y.getDoubleValue(), *q) : 0.0), name + ": " + key + " = " + x + ", was " + y);
        }
        t.add (a.getNumChildElements() == b.getNumChildElements(), name + " has " + juce::String (a.getNumChildElements()) + " children, had " + juce::String (b.getNumChildElements()));
        for (int i = 0; i < juce::jmin (a.getNumChildElements(), b.getNumChildElements()); ++i) compare (*a.getChildElement (i), *b.getChildElement (i));
    };
    if (now.xml == nullptr || old.xml == nullptr) t.add (false, "not readable");
    else compare (*now.xml, *old.xml);
}

/** A saved state with something changed in its XML. */
juce::MemoryBlock edited (const juce::MemoryBlock& source, const std::function<void (juce::XmlElement&)>& edit)
{
    auto xml = juce::AudioProcessor::getXmlFromBinary (source.getData(), (int) source.getSize());
    juce::MemoryBlock mb;
    if (xml != nullptr) { edit (*xml); juce::AudioProcessor::copyXmlToBinary (*xml, mb); }
    return mb;
}
juce::MemoryBlock withUi (const juce::MemoryBlock& source, const std::vector<std::pair<juce::String, juce::String>>& settings)
{
    return edited (source, [&] (juce::XmlElement& x) { if (auto* ui = x.getChildByName ("UI")) for (auto& [name, value] : settings) ui->setAttribute (name, value); });
}

juce::Image draw (juce::AudioProcessorEditor& ed)
{
    juce::Image img (juce::Image::ARGB, juce::jlimit (1, 4000, ed.getWidth()), juce::jlimit (1, 4000, ed.getHeight()), true);
    juce::Graphics g (img);
    ed.paintEntireComponent (g, true);
    return img;
}

void prepare (StVoxProcessor& p, double rate = 48000.0, int block = 512, int ins = 2, int outs = 2)
{
    juce::AudioProcessor::BusesLayout layout;
    layout.inputBuses.add (juce::AudioChannelSet::canonicalChannelSet (ins));
    layout.outputBuses.add (juce::AudioChannelSet::canonicalChannelSet (outs));
    check (p.setBusesLayout (layout) && p.getTotalNumInputChannels() == ins && p.getTotalNumOutputChannels() == outs, "channels " + juce::String (ins) + " to " + juce::String (outs));
    p.setRateAndBufferSizeDetails (rate, block);
    p.prepareToPlay (rate, block);
}

void silence (StVoxProcessor& p, int blocks)
{
    juce::AudioBuffer<float> buf (2, 512);
    juce::MidiBuffer midi;
    for (int i = 0; i < blocks; ++i) { buf.clear(); p.processBlock (buf, midi); }
}

const char* const earlyPrefix = "early_";   // sessions of the first build that called itself 0.1.0 (see fixtures/README.md)

//==============================================================================
/** As the host sent it: the nearest float, 10 % of a choice is an exact tie. */
float atPercent (int percent) { return (float) (percent / 100.0); }

/** What hosts key automation on: IDs, order, names, steps, defaults, texts. */
void testParameters (const Released& rel)
{
    std::cout << "  parameters\n";
    check (JucePlugin_ManufacturerCode == 0x53744175 && JucePlugin_PluginCode == 0x53747678 && JucePlugin_IsSynth == 0 && JucePlugin_WantsMidiInput == 1,
           "plug-in identity ('Stvx' 'StAu', an effect that takes MIDI): hosts find the plug-in of an old session by it");
    check (juce::String (JucePlugin_Name) == "ST Vox" && juce::String (JucePlugin_Manufacturer) == "Stokarski Studios", "plug-in and company name (also the preset folder)");

    StVoxProcessor p;
    check (p.acceptsMidi() && ! p.producesMidi() && ! p.isMidiEffect(), "MIDI goes in, none comes out");
    check (p.getBusCount (true) == 1 && p.getBusCount (false) == 1, "one input and one output");
    check (p.getBypassParameter() == nullptr, "Bypass stays an ordinary parameter for the host");
    const auto& params = p.getParameters();
    check (params.size() == (int) rel.params.size(), juce::String (rel.params.size()) + " parameters, now " + juce::String (params.size()));
    Tally order ("same parameters at the same index"), names ("parameter names"), steps ("number of steps"), defaults ("defaults"),
          text ("text at fixed points of the range"), typed ("text typed in"), choices ("choices"), hostIds ("host IDs (VST3 / AU automation)"),
          labels ("units"), automatable ("automatable");
    for (size_t i = 0; i < rel.params.size(); ++i)
    {
        const auto& r = rel.params[i];
        auto* q = (int) i < params.size() ? ranged (params[(int) i]) : nullptr;
        order.add (q != nullptr && q->paramID == r.id, r.id + " -> " + (q != nullptr ? q->paramID : juce::String ("nothing")));
        q = p.apvts.getParameter (r.id);   // the rest by ID, so that one moved parameter isn't many errors
        hostIds.add (q != nullptr && hostIdOf (q->paramID) == r.hostId, r.id);
        if (q == nullptr) continue;
        names.add (q->getName (200) == r.name, r.id + " \"" + q->getName (200) + "\", was \"" + r.name + "\"");
        labels.add (q->getLabel() == r.label, r.id);
        automatable.add (q->isAutomatable() == r.automatable, r.id);
        steps.add (stepsOf (*q) == r.steps, r.id + " has " + juce::String (stepsOf (*q)) + ", had " + juce::String (r.steps));
        defaults.isNear (q->getDefaultValue(), r.def, kValueTolerance, r.id);
        for (auto& [percent, t] : r.text)
            text.add (q->getText (atPercent (percent), 200) == t, r.id + " at " + juce::String (percent) + "%: " + q->getText (atPercent (percent), 200) + ", was " + t);
        for (auto& [t, value] : r.typed)
        {
            // the one difference that is meant: the released plug-in dropped a decimal comma ("12,5" was 125)
            const bool comma = t == "12,5";
            typed.isNear (q->getValueForText (t), comma ? (double) q->getValueForText ("12.5") : value, kValueTolerance, r.id + " \"" + t + "\"");
        }
        if (r.steps > 0)
        {
            juce::StringArray c;
            for (int k = 0; k < stepsOf (*q); ++k) c.add (q->getText ((float) k / (float) juce::jmax (1, stepsOf (*q) - 1), 200));
            choices.add (c.joinIntoString ("|") == r.choices, r.id + ": " + c.joinIntoString ("|"));
        }
    }

    // Logic's parameter list is sorted by version hint, then ID
    struct Entry { juce::uint32 id; int hint; };
    std::vector<Entry> au;
    for (auto* q : params) au.push_back ({ hostIdOf (ranged (q)->paramID), q->getVersionHint() });
    std::sort (au.begin(), au.end(), [] (auto a, auto b) { return a.hint != b.hint ? a.hint < b.hint : a.id < b.id; });
    Tally list ("the AU's parameter list is the released one");
    for (size_t i = 0; i < rel.auList.size(); ++i)
        list.add (i < au.size() && au[i].id == rel.auList[i], "position " + juce::String ((int) i));
}

/** Normalised -> plain over the whole range: the sweep states hold the plain value of every parameter at each point. */
void testRanges (const Released& rel)
{
    StVoxProcessor p;
    Tally t ("plain values across the range");
    for (int percent : { 0, 10, 25, 50, 75, 90, 100 })
    {
        const auto old = Saved (session ("sweep" + juce::String (percent).paddedLeft ('0', 3))).plain;
        for (auto& r : rel.params)
        {
            auto* q = p.apvts.getParameter (r.id);
            const auto it = old.find (r.id);
            if (q == nullptr || it == old.end()) { t.add (false, r.id + " missing"); continue; }
            t.isNear (q->convertFrom0to1 (atPercent (percent)), it->second, plainTolerance (it->second, *q), r.id + " at " + juce::String (percent) + "%");
        }
    }
    std::cout << "    " << t.count << " points across the ranges, largest difference " << t.worst << "\n";
}

double worstPlain = 0.0;
void expectPlain (StVoxProcessor& p, const Saved& old, const juce::String& what)
{
    Tally t (what);
    for (auto& [id, plain] : old.plain)
        if (auto* q = p.apvts.getParameter (id)) t.isNear (q->convertFrom0to1 (q->getValue()), plain, plainTolerance (plain, *q), id);
    worstPlain = juce::jmax (worstPlain, t.worst);
}

/** Every saved state, the way hosts restore it: into a running instance or before playback is set up. */
void testStates (const Released& rel)
{
    std::cout << "  states\n";
    {
        StVoxProcessor p;   // a new instance saves what a new instance of the old version saved
        expectFormat (save (p), session ("default"), "new instance");
    }
    std::set<int> latencies;
    for (auto& s : rel.states)
    {
        const bool early = s.startsWith (earlyPrefix);
        const auto& blob = session (s);
        const auto& auBlob = saved (s + ".au");                  // loaded and saved again by the released AU
        const auto& expected = early ? auBlob : blob;
        const Saved old (expected);
        check (old.version == released && (early || (int) old.plain.size() == numParameters), s + " is a session of that version");

        StVoxProcessor p;
        prepare (p);
        silence (p, 1);
        load (p, blob);
        expectValues (p, rel, s, s + " loads with the old values", kValueTolerance);
        expectUi (p.uiState, old, s);
        st::pumpMessages (0.003);   // stateRestored
        check (! p.undoManager.canUndo(), s + ": nothing to undo in a session just opened");
        check (p.getLatencySamples() == rel.latency.at (s), s + " latency " + juce::String (p.getLatencySamples()) + ", was " + juce::String (rel.latency.at (s)));
        latencies.insert (p.getLatencySamples());
        expectPlain (p, old, s + " plain values");
        const auto again = save (p);
        expectFormat (again, expected, s);

        // save -> load -> save
        StVoxProcessor q;
        load (q, again);   // before prepareToPlay this time
        prepare (q);
        st::pumpMessages (0.003);
        expectValues (q, rel, s, s + " after another save and load");
        expectUi (q.uiState, old, s + " after another save and load");
        expectPlain (q, old, s + " plain values after another save and load");
        check (q.getLatencySamples() == rel.latency.at (s), s + " latency when loaded before playback");
        expectFormat (save (q), expected, s + " after another save and load");

        // what the AU saved
        StVoxProcessor au;
        load (au, auBlob);
        check (Saved (auBlob).version == released, s + " (AU) is a session of that version");
        expectValues (au, rel, s, s + " (AU) loads with the old values");
        expectUi (au.uiState, old, s + " (AU)");
        expectFormat (save (au), auBlob, s + " (AU)");
        st::pumpMessages (0.003);
    }
    std::cout << "    " << rel.states.size() << " sessions, " << latencies.size() << " different latencies, largest plain difference to the session files " << worstPlain << "\n";
    check (latencies.size() >= 3, "sessions with the latency of Mixing, Tracking and Tracking without Tune");

    // one instance, one session after another: nothing of the previous one stays
    {
        StVoxProcessor p;
        prepare (p);
        for (auto* s : { "dense", "shape_heard", "sweep100", "tracking_no_tune", "ui_large", "midi_hold", "random5", "early_dense", "default" })
        {
            load (p, session (s));
            st::pumpMessages (0.003);
            expectValues (p, rel, s, juce::String (s) + " loaded over another session");
            expectUi (p.uiState, Saved (session (s)), juce::String (s) + " loaded over another session");
            check (p.uiState.hasProperty ("shapeProfile") == p.getEngine().shape.hasMeasured(), juce::String (s) + ": the Shape analysis is the session's");
            check (p.getLatencySamples() == rel.latency.at (s), juce::String (s) + " latency when loaded over another session");
        }
    }

    // the Shape analysis and the locks arrive where they are used
    {
        StVoxProcessor p;
        load (p, session ("shape_heard"));
        st::pumpMessages (0.003);
        const auto profile = juce::StringArray::fromTokens (Saved (session ("shape_heard")).ui["shapeProfile"], " ", {});
        const auto measured = p.getEngine().shape.measured();
        Tally t ("the Shape analysis is restored");
        t.add (profile.size() == (int) measured.size() && p.getEngine().shape.hasMeasured(), juce::String (profile.size()) + " bands");
        for (int i = 0; i < juce::jmin (profile.size(), (int) measured.size()); ++i) t.isNear (measured[(size_t) i], profile[i].getFloatValue(), 1.0e-6, "band " + juce::String (i));
        const std::pair<const char*, int> locks[] = { { "default", 15 }, { "ui_large", 0 }, { "ui_small", 127 }, { "ui_largest", 9 } };
        for (auto& [s, bits] : locks)
        {
            load (p, session (s));
            for (int l = 0; l < (int) Lock::count; ++l) check (p.isLocked ((Lock) l) == ((bits >> l & 1) != 0), juce::String (s) + ": lock " + lockName ((Lock) l));
            p.setLocked (Lock::key, ! p.isLocked (Lock::key));
            check ((int) p.uiState.getProperty ("locks", -1) == (bits ^ 8), juce::String (s) + ": a changed lock is saved as before");
        }
    }

    // the fixtures have what they stand for
    const auto value = [&rel] (const juce::String& id, const char* state) { for (auto& r : rel.params) if (r.id == id) return r.values.at (state); return -1.0; };
    Tally dense ("the dense session leaves nothing at its default");
    for (auto& r : rel.params) dense.add (std::abs (r.values.at ("dense") - r.def) > 1.0e-4, r.id);
    check (Saved (session ("shape_heard")).ui.count ("shapeProfile") == 1 && Saved (session ("default")).ui.count ("shapeProfile") == 0, "sessions with and without a Shape analysis");
    check (value ("corr_order", "ordered") > 0.0 && value ("corr_order", "early_dense") <= 0.0, "sessions with another order of modules");
    check (Saved (session ("undo")).plain != Saved (session ("edited")).plain, "the session after undo differs from the one before");
    check (value ("v1_on", "voicing") > 0.5, "the session with a voicing");
}

/** What presets and A / B leave alone with the locks of a new instance. */
const juce::StringArray& usuallyKept()
{
    static const auto kept = [] { juce::StringArray a { "in_gain", "in_mode", "monitoring", "ref_pitch", "root", "scale", "ess_listen", "bypass" }; for (int i = 0; i < 12; ++i) a.add ("note" + juce::String (i)); return a; }();
    return kept;
}

/** The preset of a session, a user preset saved by the old version, factory presets, locks, A / B, voicings. */
void testPresets (const Released& rel)
{
    std::cout << "  presets\n";
    StVoxProcessor p;
    const auto& list = p.presets.getPresets();
    check ((int) std::count_if (list.begin(), list.end(), [] (auto& x) { return x.isFactory; }) == numPresets, juce::String (numPresets) + " factory presets");
    for (int i = 0; i < numPresets; ++i)   // same place, same name, same values
    {
        const auto state = "preset" + juce::String (i).paddedLeft ('0', 2);
        const Saved old (session (state));
        check (old.presetIndex == juce::String (i), state + " fixture");
        load (p, session ("dense"));       // nothing at its default there
        st::pumpMessages (0.002);
        const bool there = i < (int) list.size() && list[(size_t) i].isFactory && list[(size_t) i].name == old.presetName;
        check (there, "factory preset " + juce::String (i) + " is " + old.presetName);
        if (! there || ! p.presets.loadPreset (i)) continue;
        expectValues (p, rel, state, "factory preset " + old.presetName, kReloadTolerance, usuallyKept());
        {
            Tally t (old.presetName + " leaves what is locked alone");
            for (auto& r : rel.params) if (usuallyKept().contains (r.id)) t.isNear (p.param (r.id).getValue(), r.values.at ("dense"), kReloadTolerance, r.id);
        }
        const Saved now (save (p));
        check (now.presetName == old.presetName && now.presetIndex == old.presetIndex, old.presetName + " is remembered in the session");

        StVoxProcessor q;   // an old session that used it finds it again
        load (q, session (state));
        st::pumpMessages (0.002);
        check (q.presets.getCurrentIndex() == i && q.presets.getCurrentName() == old.presetName && ! q.presets.isModified(), old.presetName + " is the current preset of an old session, unmodified");
    }

    // the same preset with other locks, as in the released version
    const std::pair<const char*, const char*> locks[] = { { "preset_no_locks", "0" }, { "preset_locks", "15" }, { "preset_all_locks", "127" } };
    for (auto& [state, bits] : locks)
    {
        StVoxProcessor q;
        load (q, withUi (session ("dense"), { { "locks", bits } }));
        st::pumpMessages (0.002);
        const auto name = Saved (session (state)).presetName;
        int index = -1;
        for (int i = 0; i < (int) q.presets.getPresets().size(); ++i) if (q.presets.getPresets()[(size_t) i].name == name) index = i;
        check (q.presets.loadPreset (index), name + " loads");
        expectValues (q, rel, state, name + " loaded with locks " + bits);
    }

    // A / B, the steps of the capture
    {
        StVoxProcessor q;
        load (q, session ("preset05"));
        st::pumpMessages (0.002);
        auto set = [&q] (const char* id, float v) { q.param (id).setValueNotifyingHost (v); };
        q.ab.copyActiveToOther();
        q.ab.toggle();
        set ("tune_speed", 0.37f); set ("rev_decay", 0.61f); set ("corr_order", 200.0f / 719.0f);
        q.ab.toggle();
        set ("monitoring", 0.0f);
        expectValues (q, rel, "ab_a", "A, while tracking");
        q.ab.toggle();
        check (q.param ("monitoring").getValue() < 0.5f, "Tracking / Mixing is common to A and B");
        set ("monitoring", 1.0f);
        expectValues (q, rel, "ab_b", "B");
    }
    {
        StVoxProcessor q;
        load (q, session ("ui_scale"));
        q.applyVoicing (2);
        expectValues (q, rel, "voicing", "the third voicing");
    }

    // a user preset, over other settings, with the usual locks and with none
    juce::TemporaryFile temp (".stpreset");
    const auto& preset = saved ("user.stpreset");
    temp.getFile().replaceWithData (preset.getData(), preset.getSize());
    const std::pair<const char*, const char*> cases[] = { { "user_reloaded", "15" }, { "user_unlocked", "0" } };
    for (auto& [state, bits] : cases)
    {
        StVoxProcessor q;
        const auto before = withUi (session ("random2"), { { "locks", bits } });
        load (q, before);
        st::pumpMessages (0.002);
        check (q.presets.loadPresetFile (temp.getFile()), "the user preset loads");
        expectValues (q, rel, state, juce::String ("the user preset has the old values with locks ") + bits);
        expectUi (q.uiState, Saved (before), "the user preset leaves the window alone");
        check (q.presets.getCurrentName() == Saved (session (state)).presetName, "name of the user preset");
        st::pumpMessages (0.002);
    }
}

/** User presets of the old version turn up in the list. Writes to the home folder, so it only runs in a spare one:
    CFFIXED_USER_HOME=<empty folder>. */
void testPresetFolder (const Released& rel)
{
   #if JUCE_MAC
    const auto presetRoot = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory).getChildFile ("Audio/Presets");
    if (juce::SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {}).isEmpty() || presetRoot.exists())
    {
        std::cout << "  preset folder: skipped (set CFFIXED_USER_HOME to an empty folder)\n";
        return;
    }
    std::cout << "  preset folder\n";
    const auto& preset = saved ("user.stpreset");
    const auto name = Saved (session ("user_reloaded")).presetName;
    const auto folder = presetRoot.getChildFile ("Stokarski Studios/ST Vox");   // where 0.1.0 saved it
    folder.createDirectory();
    const auto file = folder.getChildFile (name + ".stpreset");
    file.replaceWithData (preset.getData(), preset.getSize());
    {
        StVoxProcessor p;
        load (p, session ("user_reloaded"));   // refers to that preset
        st::pumpMessages (0.02);
        const int i = p.presets.getCurrentIndex();
        const bool found = juce::isPositiveAndBelow (i, (int) p.presets.getPresets().size()) && p.presets.getPresets()[(size_t) i].name == name && ! p.presets.getPresets()[(size_t) i].isFactory;
        check (found, "a session finds its user preset in the old version's folder");
        load (p, session ("random2"));
        st::pumpMessages (0.005);
        check (found && p.presets.loadPreset (i), "it loads from the list");
        expectValues (p, rel, "user_reloaded", "user preset from the old version's folder");

        // saving one: the same file as the old version wrote
        load (p, session ("user_saved"));
        st::pumpMessages (0.005);
        check (p.presets.saveUserPreset (name), "a user preset can be saved");
        auto now = juce::parseXML (file), old = juce::parseXML (preset.toString());
        check (now != nullptr && old != nullptr && now->hasTagName (old->getTagName()) && now->getNumAttributes() == old->getNumAttributes()
                   && now->getStringAttribute ("product") == old->getStringAttribute ("product") && now->getStringAttribute ("name") == old->getStringAttribute ("name"), "the preset file's head");
        Tally t ("the preset file's values");
        if (now != nullptr && old != nullptr && now->getFirstChildElement() != nullptr && old->getFirstChildElement() != nullptr)
            for (auto* e : old->getFirstChildElement()->getChildIterator())
            {
                const auto id = e->getStringAttribute ("id");
                auto *x = now->getFirstChildElement()->getChildByAttribute ("id", id);
                auto *q = p.apvts.getParameter (id);
                if (x == nullptr || q == nullptr) t.add (false, id + " is gone");
                else t.isNear (x->getDoubleAttribute ("value"), e->getDoubleAttribute ("value"), plainTolerance (e->getDoubleAttribute ("value"), *q), id);
            }
        st::pumpMessages (0.01);
    }
    presetRoot.deleteRecursively();   // the one made above, in the spare home
   #else
    juce::ignoreUnused (rel);
   #endif
}

/** Missing, unknown and broken parts of a state. */
void testOddStates (const Released& rel)
{
    std::cout << "  incomplete and odd states\n";
    const juce::String state ("ui_largest");
    const auto& source = session (state);
    auto expectIntact = [&] (const juce::String& what, const std::function<void (juce::XmlElement&)>& edit)
    {
        StVoxProcessor p;
        load (p, edited (source, edit));
        st::pumpMessages (0.003);
        expectValues (p, rel, state, what, kValueTolerance);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        draw (*ed);
        ed = nullptr;
        expectValues (p, rel, state, what + ", after the editor was open", kValueTolerance);
        prepare (p);
        juce::AudioBuffer<float> buf (2, 512);
        buf.clear();
        juce::MidiBuffer midi;
        p.processBlock (buf, midi);
        check (buf.getMagnitude (0, 512) < 1.0e-4f, what + ": silence stays silent");
    };

    expectIntact ("no UI state", [] (juce::XmlElement& x) { x.deleteAllChildElementsWithTagName ("UI"); });
    expectIntact ("empty UI state", [] (juce::XmlElement& x) { x.getChildByName ("UI")->removeAllAttributes(); });
    expectIntact ("no version", [] (juce::XmlElement& x) { x.removeAttribute ("version"); });
    for (auto* profile : { "", "abc", "1 2 3", "nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan nan" })
        expectIntact (juce::String ("Shape analysis \"") + profile + "\"", [profile] (juce::XmlElement& x) { x.getChildByName ("UI")->setAttribute ("shapeProfile", profile); });
    for (auto* number : { "-1", "99", "abc", "" })
        expectIntact (juce::String ("section, module and voice \"") + number + "\"", [number] (juce::XmlElement& x) { for (auto* key : { "section", "module", "voice" }) x.getChildByName ("UI")->setAttribute (key, number); });
    expectIntact ("unknown UI properties, children and parameters", [] (juce::XmlElement& x)
    {
        auto* ui = x.getChildByName ("UI");
        ui->setAttribute ("fromTheFuture", "yes");
        ui->createNewChildElement ("Panel")->setAttribute ("open", 1);
        auto* p = x.getChildByName ("STATE")->createNewChildElement ("PARAM");
        p->setAttribute ("id", "unknown");
        p->setAttribute ("value", 0.5);
        x.getChildByName ("STATE")->createNewChildElement ("SOMETHING");
        x.createNewChildElement ("ELSE");
    });

    // a parameter the state doesn't have is at its default
    {
        const juce::StringArray missing { "tune_on", "shape_amount", "corr_order", "dbl_detune" };
        StVoxProcessor p;
        load (p, edited (source, [&] (juce::XmlElement& x)
        {
            auto* s = x.getChildByName ("STATE");
            for (auto& id : missing) s->removeChildElement (s->getChildByAttribute ("id", id), true);
        }));
        expectValues (p, rel, state, "state with missing parameters: the others", kValueTolerance, missing);
        Tally t ("missing parameters are at their default in a new instance");
        for (auto& id : missing) t.isNear (p.param (id).getValue(), p.param (id).getDefaultValue(), kValueTolerance, id);
    }

    // garbage changes nothing
    {
        StVoxProcessor p;
        load (p, source);
        juce::MemoryBlock half (source.getData(), source.getSize() / 2), zeros (256, true);
        load (p, half);
        load (p, zeros);
        load (p, {});
        expectValues (p, rel, state, "a broken state leaves the instance as it was", kValueTolerance);
        expectUi (p.uiState, Saved (source), "a broken state leaves the instance as it was");
    }
    st::pumpMessages (0.02);
}

//==============================================================================
/** Opens the editor the way a host does (at the session's size), draws it and lets it run. Nothing may change: not the saved
    parameters (to the last digit), not the undo history. Then it closes again. Nothing here depends on how it looks. */
void openEditor (StVoxProcessor& p, const juce::String& what)
{
    const Saved before (save (p));
    const bool undoBefore = p.undoManager.canUndo();
    {
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        check (ed->getWidth() == juce::roundToInt (1100.0 * before.scale()) && ed->getHeight() == juce::roundToInt (700.0 * before.scale()),
               what + ": the window is as large as in the session (" + juce::String (ed->getWidth()) + " x " + juce::String (ed->getHeight()) + ")");
        draw (*ed);
        silence (p, 4);
        auto* vox = dynamic_cast<StVoxEditor*> (ed.get());
        for (int i = 0; vox != nullptr && i < 20; ++i) vox->stepFrame (0.02);
        st::pumpMessages (0.01);
        draw (*ed);
    }
    const Saved after (save (p));
    check (after.stateXml == before.stateXml, what + ": opening the editor leaves the saved parameters as they are");
    check (p.undoManager.canUndo() == undoBefore, what + ": opening the editor adds nothing to undo");
    Tally t (what + ": the editor's settings after it was open");
    const juce::StringArray known { "scale", "section", "module", "voice", "eqRange", "locks", "shapeProfile", "more_0", "more_1", "more_2", "more_3", "more_4", "more_5", "more_6" };
    for (auto& [name, value] : after.ui) t.add (known.contains (name), name + " is new");
    for (auto& [name, value] : before.ui)
    {
        const auto it = after.ui.find (name);
        t.add (it != after.ui.end() && sameSetting (name, it->second, value), name + " = " + (it == after.ui.end() ? juce::String ("nothing") : it->second) + ", was " + value);
    }
}

/** The window of a session, after its animations. */
juce::Image pictureOf (const juce::MemoryBlock& state)
{
    StVoxProcessor p;
    prepare (p);
    load (p, state);
    st::pumpMessages (0.003);
    std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
    auto* vox = dynamic_cast<StVoxEditor*> (ed.get());
    if (vox == nullptr) return {};
    vox->driveFramesManually();
    for (int i = 0; i < 60; ++i) vox->stepFrame (1.0 / 30.0);
    return draw (*ed);
}

/** Share of pixels that are clearly different, in percent. */
double difference (const juce::Image& a, const juce::Image& b)
{
    if (a.isNull() || a.getBounds() != b.getBounds()) return 100.0;
    const juce::Image::BitmapData x (a, juce::Image::BitmapData::readOnly), y (b, juce::Image::BitmapData::readOnly);
    int n = 0;
    for (int j = 0; j < a.getHeight(); ++j)
        for (int i = 0; i < a.getWidth(); ++i)
        {
            const auto p = x.getPixelColour (i, j), q = y.getPixelColour (i, j);
            if (std::abs (p.getRed() - q.getRed()) + std::abs (p.getGreen() - q.getGreen()) + std::abs (p.getBlue() - q.getBlue()) > 24) ++n;
        }
    return 100.0 * n / (a.getWidth() * a.getHeight());
}

/** A click as a user makes it, on whatever is there (design coordinates). */
void click (StVoxEditor& ed, float x, float y)
{
    auto* c = ed.getComponentAt (juce::roundToInt (x), juce::roundToInt (y));
    if (c == nullptr) return;
    const auto at = c->getLocalPoint (&ed, juce::Point<float> (x, y));
    const auto now = juce::Time::getCurrentTime();
    auto event = [&] (bool down) { return juce::MouseEvent (juce::Desktop::getInstance().getMainMouseSource(), at, down ? juce::ModifierKeys::leftButtonModifier : juce::ModifierKeys(), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, c, c, now, at, now, 1, false); };
    c->mouseMove (event (false));
    c->mouseDown (event (true));
    c->mouseUp (event (true));
    for (int i = 0; i < 50; ++i) ed.stepFrame (1.0 / 30.0);   // cards slide open
}

template <typename Wanted>
Wanted* findChild (juce::Component& c)
{
    if (auto* f = dynamic_cast<Wanted*> (&c)) return f;
    for (auto* child : c.getChildren()) if (auto* f = findChild<Wanted> (*child)) return f;
    return nullptr;
}

/** The editor: opened on every session it changes nothing, it shows what the session says and it saves its settings under the
    old names. */
void testWindow (const Released& rel)
{
    std::cout << "  window\n";
    for (auto& s : rel.states)
    {
        StVoxProcessor p;
        prepare (p);
        load (p, session (s));
        st::pumpMessages (0.003);
        openEditor (p, s);
        expectValues (p, rel, s, s + " unchanged after the editor was open", kValueTolerance);
        expectUi (p.uiState, Saved (session (s)), s + " after the editor was open", true);
        check (p.getLatencySamples() == rel.latency.at (s), s + " latency after the editor was open");
    }
    {
        StVoxProcessor p;
        load (p, session ("default"));
        st::pumpMessages (0.003);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        draw (*ed);
        expectFormat (save (p), session ("ui_default"), "default with the editor open");
        ed->setSize (1375, 875);
        ed = nullptr;
        check (std::abs (Saved (save (p)).scale() - 1.25) < 1.0e-6, "a changed window size is saved as scale");
    }

    // each setting is read: the window looks different with another value, and the same with the same one
    {
        struct Case { const char* what; const char* state; std::vector<std::pair<juce::String, juce::String>> a, b; };
        const std::vector<Case> cases {
            { "section", "chain", { { "section", "0" } }, { { "section", "1" } } },
            { "section (Effects)", "chain", { { "section", "1" } }, { { "section", "2" } } },
            { "module", "chain", { { "section", "0" }, { "module", "0" } }, { { "section", "0" }, { "module", "1" } } },
            { "module (Saturation)", "chain", { { "section", "0" }, { "module", "5" } }, { { "section", "0" }, { "module", "6" } } },
            { "more_1", "chain", { { "section", "0" }, { "module", "1" } }, { { "section", "0" }, { "module", "1" }, { "more_1", "1" } } },
            { "more_5", "chain", { { "section", "0" }, { "module", "5" } }, { { "section", "0" }, { "module", "5" }, { "more_5", "1" } } },
            { "eqRange", "chain", { { "section", "0" }, { "module", "4" } }, { { "section", "0" }, { "module", "4" }, { "eqRange", "24.0" } } },
            { "voice", "harmonies", { { "section", "1" }, { "voice", "0" } }, { { "section", "1" }, { "voice", "4" } } },
            { "shapeProfile", "chain", { { "section", "0" }, { "module", "2" } }, { { "section", "0" }, { "module", "2" }, { "shapeProfile", Saved (session ("shape_heard")).ui["shapeProfile"] } } },
        };
        std::cout << "    changed pixels (%):";
        for (auto& c : cases)
        {
            const auto a = pictureOf (withUi (session (c.state), c.a)), a2 = pictureOf (withUi (session (c.state), c.a)), b = pictureOf (withUi (session (c.state), c.b));
            const double same = difference (a, a2), other = difference (a, b);
            std::cout << " " << c.what << " " << juce::String (other, 2) << " (" << juce::String (same, 2) << ")";
            check (other > 0.3 && same < other * 0.5, juce::String ("the window follows the session's ") + c.what + ": " + juce::String (other, 2) + " % of it differ, " + juce::String (same, 2) + " % with the same value");
        }
        std::cout << "\n";
    }

    // each setting is written under its old name, by the clicks the capture made
    {
        StVoxProcessor p;
        prepare (p);
        load (p, session ("ui_chain"));
        st::pumpMessages (0.003);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* vox = dynamic_cast<StVoxEditor*> (ed.get());
        check (vox != nullptr, "the editor is a StVoxEditor");
        if (vox == nullptr) return;
        vox->driveFramesManually();
        vox->setVisible (true);   // never on the desktop, only so that clicks find their component
        struct Step { const char* what; float x, y; const char* state; };
        const Step steps[] = { { "the Gate card", 492.0f, 492.0f, "ui_gate" }, { "its More", 448.0f, 492.0f, "ui_gate_more" },
                               { "the Harmonies tab", 550.0f, 92.0f, "ui_harmonies" }, { "the third pair", 100.0f, 590.0f, "ui_pair" },
                               { "the Effects tab", 654.0f, 92.0f, "ui_effects" }, { "the Correction tab", 446.0f, 92.0f, "ui_back" } };
        for (auto& s : steps)
        {
            click (*vox, s.x, s.y);
            expectFormat (save (p), session (s.state), juce::String ("after a click on ") + s.what + " (" + juce::String (s.x) + ", " + juce::String (s.y) + ")");
        }
        auto* spectrum = findChild<SpectrumDisplay> (vox->getCorrection());   // the range's menu is native: do what it does
        check (spectrum != nullptr, "a SpectrumDisplay");
        if (spectrum != nullptr) spectrum->setRange (24.0f);
        check (p.uiState.hasProperty ("eqRange") && std::abs ((double) p.uiState.getProperty ("eqRange") - 24.0) < 1.0e-6, "the EQ's range is saved as eqRange");
    }

    // Analyze, then the same singing as in the capture: the same analysis ends up in the session
    {
        StVoxProcessor p;
        prepare (p);
        load (p, session ("ui_shape"));
        st::pumpMessages (0.003);
        std::unique_ptr<juce::AudioProcessorEditor> ed (p.createEditor());
        auto* vox = dynamic_cast<StVoxEditor*> (ed.get());
        vox->driveFramesManually();
        vox->setVisible (true);
        click (*vox, 650.0f, 492.0f);
        click (*vox, 547.0f, 562.0f);
        const compat::RenderSpec spec { "voice", "" };
        const auto voice = compat::makeSignal (spec);
        juce::AudioBuffer<float> buf (2, 512);
        juce::MidiBuffer midi;
        for (int pass = 0; pass < 4 && ! p.uiState.hasProperty ("shapeProfile"); ++pass)
        {
            for (int b = 0; b < compat::renderBlocks (spec); ++b)
            {
                for (int c = 0; c < 2; ++c) buf.copyFrom (c, 0, voice, c, b * 512, 512);
                p.processBlock (buf, midi);
            }
            st::pumpMessages (0.25);   // a timer moves it into the session
        }
        const auto now = juce::StringArray::fromTokens (p.uiState.getProperty ("shapeProfile").toString(), " ", {}), was = juce::StringArray::fromTokens (Saved (session ("shape_heard")).ui["shapeProfile"], " ", {});
        Tally t ("a Shape analysis started with Analyze (547, 562) is saved as shapeProfile");
        t.add (now.size() == was.size(), juce::String (now.size()) + " bands, had " + juce::String (was.size()));
        for (int i = 0; i < juce::jmin (now.size(), was.size()); ++i) t.isNear (now[i].getDoubleValue(), was[i].getDoubleValue(), 0.011, "band " + juce::String (i));
    }
}

//==============================================================================
struct Played { compat::Rendered sound; int latency = 0; bool pitched = false, keys = false; };

/** Whether a session follows the pitch: Tune, the harmonies or the doubler. The pitch engine is a new one since the released
    version (other notes are chosen, the pulses are marked elsewhere), so these can't give the same samples any more. They must
    be as loud as before. Everything else must still sound identical. */
bool followsPitch (StVoxProcessor& p)
{
    auto on = [&p] (const juce::String& id) { return p.param (id).getValue() >= 0.5f; };
    bool voices = on (ids::midiOn);
    for (int v = 0; v < limits::numVoices; ++v) voices = voices || on (ids::voice (v, "on"));
    return (on (ids::correctionOn) && on (ids::tuneOn)) || (on (ids::harmoniesOn) && voices) || (on (ids::effectsOn) && on (ids::doublerOn));
}

/** The levels of a session that follows the pitch, in dB: the loudness of the whole, and how far a moment is off in 90 % of them.
    A voice played on keys may be far from the lead, where its level depends more on where in the waveform the pulses are marked. */
struct Loudness
{
    double whole = 0.0, moments = 0.0;
    bool alike (bool keys) const { return std::abs (whole) < 1.0 && moments < (keys ? 4.5 : 2.5); }
    juce::String text() const { return "loudness " + juce::String (whole, 2) + " dB off, 90 % of the moments within " + juce::String (moments, 2) + " dB"; }
};
Loudness compareLoudness (const std::vector<float>& now, const std::vector<float>& was)
{
    double a = 1.0e-9, b = 1.0e-9;
    std::vector<double> off;
    for (size_t k = 0; k < juce::jmin (now.size(), was.size()); ++k)
    {
        a += std::pow (10.0, 0.1 * now[k]);
        b += std::pow (10.0, 0.1 * was[k]);
        if (was[k] > -60.0f) off.push_back (std::abs (now[k] - was[k]));
    }
    std::sort (off.begin(), off.end());
    return { 10.0 * std::log10 (a / b), off.empty() ? 0.0 : off[off.size() * 9 / 10] };
}

/** Loads a session the way the capture did, plays the reference signal; with the window open, it draws meanwhile. */
Played render (const compat::RenderSpec& spec, const juce::MemoryBlock& state, bool editorOpen)
{
    StVoxProcessor p;
    compat::Transport transport;
    transport.spec = &spec;
    std::unique_ptr<juce::AudioProcessorEditor> ed;
    auto close = [&] { p.setPlayHead (nullptr); ed = nullptr; };
    compat::makeReady (spec, [&] { prepare (p, spec.rate, spec.block, spec.ins, spec.outs); }, [&] { load (p, state); },
                       [&] (int n) { juce::AudioBuffer<float> b (juce::jmax (spec.ins, spec.outs), spec.block); juce::MidiBuffer m; for (int i = 0; i < n; ++i) { b.clear(); p.processBlock (b, m); } },
                       [] { st::pumpMessages (0.003); });
    if (editorOpen) ed.reset (p.createEditor());
    auto* vox = dynamic_cast<StVoxEditor*> (ed.get());
    if (spec.tempo > 0.0) p.setPlayHead (&transport);
    const int every = compat::renderBlocks (spec) / 3;
    Played out;
    out.sound = compat::play (spec, [&] (juce::AudioBuffer<float>& b, juce::MidiBuffer& m, int index)
                              {
                                  transport.b = index;
                                  p.processBlock (b, m);
                                  if (! editorOpen) return;
                                  if (index % 8 == 0 && vox != nullptr) vox->stepFrame (8.0 * spec.block / spec.rate);
                                  if (index % every == every / 2) { st::pumpMessages (0.002); draw (*ed); }
                              },
                              [&p] (const char* id, float v) { p.param (id).setValueNotifyingHost (v); });
    out.latency = p.getLatencySamples();
    out.pitched = followsPitch (p);
    out.keys = p.param (ids::midiOn).getValue() >= 0.5f;
    close();
    return out;
}

/** Whether the rebuilt colours can be heard in a session. */
bool isColoured (const compat::RenderSpec& spec, const juce::MemoryBlock& state)
{
    StVoxProcessor p;
    load (p, state);
    auto plain = [&p] (const juce::String& id) { return p.apvts.getRawParameterValue (id)->load(); };
    const bool drive = plain (ids::satOn) > 0.5f && plain (ids::satMix) > 0.05f && (SatType) juce::roundToInt (plain (ids::satType)) != SatType::digital;
    return spec.automation || drive || (plain (ids::compOn) > 0.5f && plain (ids::compTube) > 0.05f);
}

/** The same samples come out as from the released binary, unless the pitch engine is at work: all of them on the same CPU type, else closely. */
void testSound (const Released& rel, bool editorOpen)
{
    std::cout << "  sound" << (editorOpen ? " with the window open" : "") << " (with a tolerance)\n";
    const auto samples = table ("renders.f32");
    size_t offset = 0;
    int identical = 0, pieces = 0, number = 0, pitched = 0;
    double worst = -999.0, worstLevel = 0.0;
    for (auto& spec : compat::renderSpecs())
    {
        const auto it = rel.renders.find (spec.name);
        if (it == rel.renders.end()) continue;   // reported above
        const auto& ref = it->second;
        const int perPiece = spec.outs * compat::kKeptSamples;
        const auto length = (size_t) (perPiece * compat::kKeptPieces);
        const auto* old = static_cast<const float*> (samples.getData()) + offset;
        offset += length;
        const bool enough = offset * sizeof (float) <= samples.getSize();
        check (enough, juce::String (spec.name) + ": samples of the reference");
        if (! enough) continue;
        if (editorOpen && juce::String (spec.name).startsWith ("preset") && ++number % 4 != 0) continue;

        const auto what = juce::String (spec.name) + (editorOpen ? " (editor open)" : "");
        const auto now = render (spec, session (spec.state), editorOpen);
        check (now.sound.input == ref.input, what + ": the test signal is the one the reference was made with");
        check (now.latency == ref.latency, what + " latency " + juce::String (now.latency) + ", was " + juce::String (ref.latency));
        const bool sameLength = now.sound.kept.size() == length && now.sound.hashes.size() == ref.hashes.size() && (int) ref.hashes.size() == compat::numHashes (spec)
                                && ref.levels.size() == now.sound.levels.size() && (int) ref.levels.size() == compat::kLevels;
        check (sameLength, what + ": length of the reference");
        if (! sameLength) continue;

        // The released version fell silent after a broken sample. Now only that sample is lost: the rest sounds as it does without it.
        if (spec.badInput)
        {
            auto intact = spec;
            intact.badInput = false;
            const auto good = render (intact, session (spec.state), editorOpen);
            std::vector<float> off;
            for (int k = 0; k < compat::kLevels; ++k) off.push_back (std::abs (juce::jmax (-80.0f, now.sound.levels[(size_t) k]) - juce::jmax (-80.0f, good.sound.levels[(size_t) k])));
            const bool finite = std::all_of (now.sound.levels.begin(), now.sound.levels.end(), [] (float l) { return std::isfinite (l); });
            std::sort (off.begin(), off.end());
            const auto result = "the level is " + juce::String (off[off.size() / 2], 2) + " dB off in half of the time, " + juce::String (off[off.size() * 9 / 10], 2) + " dB in 90 %, " + juce::String (off.back(), 2) + " dB at most";
            std::cout << "    " << what << ": " << result << "\n";
            check (finite && off[off.size() / 2] < 0.5f && off[off.size() * 9 / 10] < 3.0f, what + " carries on after broken samples: " + result);
            continue;
        }

        if (now.pitched)
        {
            const auto l = compareLoudness (now.sound.levels, ref.levels);
            std::cout << "    " << what << " (follows the pitch): " << l.text() << "\n";
            check (l.alike (now.keys), what + " is as loud as before: " + l.text());
            ++pitched;
            continue;
        }

        const bool coloured = isColoured (spec, session (spec.state));
        if (coloured && editorOpen)
        {
            const auto closed = render (spec, session (spec.state), false);
            double sum = 0.0, diff = 0.0;
            for (size_t i = 0; i < length; ++i)
            {
                sum += (double) closed.sound.kept[i] * closed.sound.kept[i];
                diff += ((double) now.sound.kept[i] - closed.sound.kept[i]) * ((double) now.sound.kept[i] - closed.sound.kept[i]);
            }
            const double off = diff > 0.0 ? 10.0 * std::log10 (diff / juce::jmax (1.0e-20, sum)) : -999.0;
            check (off < kSoundToleranceDb, what + " sounds the same as with the window closed: " + juce::String (off, 1) + " dB off");
        }
        double db = -999.0, level = 0.0, levelOff = 0.0;
        for (int k = 0; k < compat::kKeptPieces; ++k)
        {
            double sum = 0.0, diff = 0.0;
            for (int i = k * perPiece; i < (k + 1) * perPiece; ++i)
            {
                sum += (double) old[i] * old[i];
                diff += ((double) now.sound.kept[(size_t) i] - old[i]) * ((double) now.sound.kept[(size_t) i] - old[i]);
            }
            level += sum;
            if (diff > 0.0) db = juce::jmax (db, 10.0 * std::log10 (diff / juce::jmax (sum, perPiece * kQuietest * kQuietest)));
        }
        for (int k = 0; k < compat::kLevels; ++k) if (! coloured || ref.levels[(size_t) k] > -50.0f) levelOff = juce::jmax (levelOff, (double) std::abs (juce::jmax (-80.0f, now.sound.levels[(size_t) k]) - juce::jmax (-80.0f, ref.levels[(size_t) k])));
        check (level > 0.0, what + ": the reference isn't silent");
        worst = juce::jmax (worst, db);
        worstLevel = juce::jmax (worstLevel, levelOff);
        int same = 0, first = -1;
        for (size_t b = 0; b < ref.hashes.size(); ++b)
        {
            if (now.sound.hashes[b] == ref.hashes[b]) ++same;
            else if (first < 0) first = (int) b;
        }
        identical += same;
        pieces += (int) ref.hashes.size();
        const auto result = juce::String (same) + " of " + juce::String (ref.hashes.size()) + " stretches identical"
                            + (first >= 0 ? ", first difference after " + juce::String (first * compat::blocksPerHash (spec) * spec.block / spec.rate, 2) + " s, kept samples at most " + juce::String (db, 1)
                                                + " dB off, levels " + juce::String (levelOff, 2) + " dB" : juce::String());
        std::cout << "    " << what << (coloured ? " (coloured): " : ": ") << result << "\n";
        if (coloured) check (levelOff < kColouredLevelTolerance, what + " is as loud as before: " + result);
        else          check (db < kSoundToleranceDb && levelOff < kLevelTolerance, what + " sounds as before: " + result);
    }
    comparisons += pieces;
    check (offset * sizeof (float) == samples.getSize(), "no reference samples left over");
    check (pieces > 0 && pitched > 0, "sessions with and without the pitch engine");
    std::cout << "    " << pitched << " sessions follow the pitch; of the others " << identical << " of " << pieces << " stretches identical" << (worst > -998.0 ? ", kept samples at most " + juce::String (worst, 1) + " dB off, levels " + juce::String (worstLevel, 2) + " dB" : juce::String()) << "\n";
}

//==============================================================================
#if JUCE_MAC
/** A released AU, loaded from its bundle (registered in this process only). */
struct OldAu
{
    AudioUnit unit = nullptr;
    juce::AudioBuffer<float> in { 2, 512 }, out { 2, 512 };
    Float64 time = 0;

    /** The effect (aufx) or the one that gets MIDI (aumf). */
    OldAu (const juce::File& component, bool withMidi, bool initialise = true)
    {
        auto* lib = dlopen (component.getChildFile ("Contents/MacOS/ST Vox").getFullPathName().toRawUTF8(), RTLD_NOW | RTLD_LOCAL);
        if (lib == nullptr) return;
        const auto factory = (AudioComponentFactoryFunction) dlsym (lib, "ST_VoxAUFactory");
        if (factory == nullptr) return;
        const AudioComponentDescription d { withMidi ? kAudioUnitType_MusicEffect : kAudioUnitType_Effect, 'Stvx', 'StAu', 0, 0 };
        static UInt32 version = 1;   // one registration (in this process only) per name and version
        CFStringRef name = ("Released: ST Vox " + juce::String (version)).toCFString();
        const auto c = AudioComponentRegister (&d, name, version++, factory);
        CFRelease (name);
        if (c == nullptr || AudioComponentInstanceNew (c, &unit) != noErr) return;
        const Float64 rate = 48000.0;
        for (auto scope : { kAudioUnitScope_Input, kAudioUnitScope_Output }) AudioUnitSetProperty (unit, kAudioUnitProperty_SampleRate, scope, 0, &rate, sizeof (rate));
        const UInt32 frames = 512;
        AudioUnitSetProperty (unit, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames, sizeof (frames));
        const AURenderCallbackStruct cb { pull, this };
        AudioUnitSetProperty (unit, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof (cb));
        if (initialise) AudioUnitInitialize (unit);
    }
    ~OldAu() { if (unit != nullptr) { AudioUnitUninitialize (unit); AudioComponentInstanceDispose (unit); } }

    static OSStatus pull (void* self, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 n, AudioBufferList* l)
    {
        auto& a = *static_cast<OldAu*> (self);
        for (UInt32 c = 0; c < l->mNumberBuffers; ++c)
        {
            if (l->mBuffers[c].mData == nullptr) l->mBuffers[c].mData = a.in.getWritePointer ((int) c);
            else memcpy (l->mBuffers[c].mData, a.in.getReadPointer ((int) c), n * sizeof (float));
        }
        return noErr;
    }
    void process()
    {
        struct { AudioBufferList l; ::AudioBuffer second; } list;
        list.l.mNumberBuffers = 2;
        for (int c = 0; c < 2; ++c) list.l.mBuffers[c] = { 1, 512 * sizeof (float), out.getWritePointer (c) };
        AudioTimeStamp ts {};
        ts.mSampleTime = time;
        ts.mFlags = kAudioTimeStampSampleTimeValid;
        time += 512;
        AudioUnitRenderActionFlags flags = 0;
        if (AudioUnitRender (unit, &flags, &ts, 0, 512, &list.l) != noErr) { out.clear(); return; }
        for (int c = 0; c < 2; ++c)
            if (list.l.mBuffers[c].mData != out.getWritePointer (c)) out.copyFrom (c, 0, static_cast<const float*> (list.l.mBuffers[c].mData), 512);
    }
    void silence (int blocks) { in.clear(); for (int i = 0; i < blocks; ++i) process(); }
    /** 48 kHz, 512 samples, stereo. */
    compat::Rendered render (const compat::RenderSpec& spec, const juce::MemoryBlock& state)
    {
        compat::makeReady (spec, [this] { AudioUnitUninitialize (unit); AudioUnitInitialize (unit); }, [&] { load (state); }, [this] (int n) { silence (n); }, [] { st::pumpMessages (0.01); });
        return compat::play (spec, [this] (juce::AudioBuffer<float>& b, juce::MidiBuffer& keys, int)
        {
            for (const auto e : keys) MusicDeviceMIDIEvent (unit, e.data[0], e.data[1], e.data[2], (UInt32) e.samplePosition);
            for (int c = 0; c < 2; ++c) in.copyFrom (c, 0, b, c, 0, 512);
            process();
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, out, c, 0, 512);
        }, [] (const char*, float) {});
    }

    /** The state it would give Logic to save. */
    juce::MemoryBlock save() const
    {
        juce::MemoryBlock mb;
        CFPropertyListRef info = nullptr;
        UInt32 size = sizeof (info);
        if (AudioUnitGetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &info, &size) != noErr) return mb;
        if (const auto own = (CFDataRef) CFDictionaryGetValue ((CFDictionaryRef) info, CFSTR ("jucePluginState")))
            mb.append (CFDataGetBytePtr (own), (size_t) CFDataGetLength (own));
        CFRelease (info);
        return mb;
    }
    bool load (const juce::MemoryBlock& mb) const
    {
        CFPropertyListRef info = nullptr;
        UInt32 size = sizeof (info);
        if (AudioUnitGetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &info, &size) != noErr) return false;
        CFMutableDictionaryRef d = CFDictionaryCreateMutableCopy (nullptr, 0, (CFDictionaryRef) info);
        CFDataRef data = CFDataCreate (nullptr, static_cast<const UInt8*> (mb.getData()), (CFIndex) mb.getSize());
        CFDictionarySetValue (d, CFSTR ("jucePluginState"), data);
        CFPropertyListRef edited = d;
        const auto result = AudioUnitSetProperty (unit, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &edited, sizeof (edited));
        CFRelease (data);
        CFRelease (d);
        CFRelease (info);
        return result == noErr;
    }
    double get (const Released::Param& r) const   // normalised; a choice comes back as a step number
    {
        AudioUnitParameterValue v = -1.0f;
        AudioUnitGetParameter (unit, r.hostId, kAudioUnitScope_Global, 0, &v);
        return r.steps > 1 ? v / (float) (r.steps - 1) : v;
    }
    int latency() const
    {
        Float64 seconds = -1.0;
        UInt32 size = sizeof (seconds);
        AudioUnitGetProperty (unit, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &seconds, &size);
        return juce::roundToInt (seconds * 48000.0);
    }
};

/** The released AU, recognised by its binary: $STVOX_RELEASED_AU, any folder in dist/ of the checkout or above it, or the
    installed one while that still is the release. */
juce::File findReleasedAu (const Released& rel)
{
    std::vector<juce::File> places;
    if (const auto v = juce::SystemStats::getEnvironmentVariable ("STVOX_RELEASED_AU", {}); v.isNotEmpty()) places.emplace_back (v);
    for (auto dir = juce::File (__FILE__).getParentDirectory(); dir != dir.getParentDirectory(); dir = dir.getParentDirectory())
        for (auto& f : dir.getChildFile ("dist").findChildFiles (juce::File::findDirectories, false)) places.push_back (f.getChildFile ("ST Vox.component"));
    if (const auto user = juce::SystemStats::getLogonName(); user.isNotEmpty())   // (not the home folder: the tests run with a spare one)
        places.emplace_back ("/Users/" + user + "/Library/Audio/Plug-Ins/Components/ST Vox.component");
    for (auto& f : places)
    {
        const auto binary = f.getChildFile ("Contents/MacOS/ST Vox");
        juce::MemoryBlock mb;
        if (binary.getSize() == rel.auSize && binary.loadFileAsData (mb) && compat::hashOf (mb.getData(), mb.getSize()) == rel.auHash) return f;
    }
    return {};
}

/** Side by side with the released version: the same files saved, sessions of this build open there as they were (going back),
    and random settings sound the same in both. Needs the released AU. */
void testOldBinary (const Released& rel)
{
    const auto au = findReleasedAu (rel);
    if (au == juce::File()) { std::cout << "  side by side with " << released << ": skipped (the released AU isn't here, see fixtures/README.md)\n"; return; }
    std::cout << "  side by side with " << released << " (" << au.getFullPathName() << ")\n";
    OldAu old (au, false);
    check (old.unit != nullptr, "the released AU loads");
    if (old.unit == nullptr) return;
    check (Saved (old.save()).version == released, "the released AU is that version");

    // the same sessions one after another into one old and one new instance: the same file comes out, to the last digit
    {
        StVoxProcessor p;
        Tally t ("the released version and this build save the same numbers");
        auto both = [&] (const juce::String& step, const juce::MemoryBlock& toOld, const juce::MemoryBlock& toNew)
        {
            check (old.load (toOld), "the released version loads " + step);
            load (p, toNew);
            st::pumpMessages (0.002);
            const auto a = old.save(), b = save (p);
            const Saved was (a), now (b);
            for (auto& [id, value] : was.plain)
            {
                auto* q = p.apvts.getParameter (id);
                const auto it = now.plain.find (id);
                // parameters of the first build that were dropped before the release stay in its sessions untouched
                if (it == now.plain.end()) t.add (false, step + " " + id + " is gone");
                else t.isNear (it->second, value, sameArithmetic || q == nullptr ? 0.0 : plainTolerance (value, *q), step + " " + id);
            }
            t.add (was.ui == now.ui, step + ": editor state");
            return std::pair { a, b };
        };
        for (auto& s : rel.states)
        {
            const auto& blob = session (s);
            const auto [a, b] = both (s, blob, blob);
            both (s + " saved again", a, b);
        }
    }

    // going back: what this build saves, opened in the old version
    for (auto* s : { "default", "dense", "chain_tracking", "shape_heard", "ordered", "midi_hold", "ui_large", "ui_pair", "random3", "early_dense", "preset21" })
    {
        const auto what = juce::String ("the released version with the new ") + s + " session";
        StVoxProcessor p;
        prepare (p);
        load (p, session (s));
        st::pumpMessages (0.003);
        openEditor (p, what);   // adds this build's own editor state
        const auto blob = save (p);
        const Saved now (blob);
        for (bool withMidi : { false, true })
        {
            OldAu fresh (au, withMidi);
            check (fresh.unit != nullptr && fresh.load (blob), what + " takes it");
            st::pumpMessages (0.01);
            {
                Tally t (what + " has the same values");
                for (auto& r : rel.params)
                    if (auto* q = p.apvts.getParameter (r.id)) t.isNear (fresh.get (r), q->getValue(), kReloadTolerance, r.id);
            }
            const Saved back (fresh.save());
            check (back.presetName == now.presetName && back.ui == now.ui, what + " has the same preset name, analysis, locks and window");
            check (fresh.latency() == rel.latency.at (s), what + " latency " + juce::String (fresh.latency()) + ", was " + juce::String (rel.latency.at (s)));
        }
    }

    // random settings, the same session in both
    juce::Random random (4711);
    Tally sound ("the released version and this build sound the same with random settings");
    int silent = 0;
    const auto profile = Saved (session ("shape_heard")).ui["shapeProfile"];
    for (int i = 0; i < 30; ++i)
    {
        StVoxProcessor p;
        for (auto* q : p.getParameters()) q->setValueNotifyingHost (random.nextFloat());
        for (auto* id : { "bypass", "ess_listen", "main_mute", "sat_on", "comp_tube" }) p.param (id).setValueNotifyingHost (0.0f);
        p.param ("in_gain").setValueNotifyingHost (0.45f);
        p.param ("out_gain").setValueNotifyingHost (0.5f);
        p.param ("main_level").setValueNotifyingHost (0.9f);
        p.param ("gate_open").setValueNotifyingHost (0.2f + 0.3f * random.nextFloat());
        const auto blob = i % 2 == 0 ? save (p) : withUi (save (p), { { "shapeProfile", profile } });

        const compat::RenderSpec spec { "random", "", 48000.0, 512, 2, 2, i % 3, 0.0, false, i % 5 == 4 };
        OldAu fresh (au, spec.midi != 0, false);
        const auto now = render (spec, blob, false);
        const auto was = fresh.render (spec, blob);
        const auto name = "setting " + juce::String (i);
        if (was.peak < 1.0e-3f) { ++silent; std::cout << "    " << name << " is silent, peak " << was.peak << "\n"; }
        if (now.pitched)
        {
            const auto l = compareLoudness (now.sound.levels, was.levels);
            std::cout << "    " << name << " (follows the pitch): " << l.text() << "\n";
            check (l.alike (now.keys), name + " is as loud as in the released version: " + l.text());
        }
        else for (size_t k = 0; k < now.sound.levels.size(); ++k) sound.isNear (juce::jmax (-80.0f, now.sound.levels[k]), juce::jmax (-80.0f, was.levels[k]), kLevelTolerance, name);
    }
    check (silent <= 2, "nearly all of the random settings can be heard");
}
#endif
} // namespace

/** Returns the number of failures. Needs a ScopedJuceInitialiser_GUI. */
int runStateCompat (const juce::StringArray& parts)
{
    std::cout << std::unitbuf << "State compatibility with the released version\n";   // shown up to the end even if something crashes
    checks = failures = comparisons = 0;
    const juce::StringArray known { "values", "states", "window", "sound", "sound-window", "released" };
    for (auto& part : parts) check (known.contains (part), "unknown part " + part + " (" + known.joinIntoString (" ") + ")");
    const Released rel;
    if (failures == 0)
    {
        StVoxProcessor p;
        if (std::any_of (rel.params.begin(), rel.params.end(), [&p] (auto& r) { return p.apvts.getParameter (r.id) == nullptr; }))
        {
            testParameters (rel);
            std::cout << "  stopped: a released parameter is gone. " << failures << " failures\n";
            return failures;
        }
    }
    const auto wanted = [&parts] (const char* part) { return parts.isEmpty() || parts.contains (part); };
    if (wanted ("values")) { testParameters (rel); testRanges (rel); testPresets (rel); testPresetFolder (rel); testOddStates (rel); }
    if (wanted ("states")) testStates (rel);
    if (wanted ("window")) testWindow (rel);
    if (wanted ("sound")) testSound (rel, false);
    if (wanted ("sound-window")) testSound (rel, true);
   #if JUCE_MAC
    if (wanted ("released")) testOldBinary (rel);
   #endif
    std::cout << "  " << checks << " checks (" << comparisons << " single comparisons), " << failures << " failures\n";
    return failures;
}
