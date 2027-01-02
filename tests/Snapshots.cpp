// Editor snapshots: StVoxPluginTests --snapshot <dir> renders the editor in its important states as PNGs (2x).
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "ui/Strip.h"
#include "Voice.h"
#include <st_shell/testing/st_gestures.h>
#include <st_shell/testing/st_test_app.h>

int runSnapshots (int argc, char** argv);

using namespace stvox;

namespace
{
void setParam (StVoxProcessor& p, const juce::String& id, float plain)
{
    auto& prm = p.param (id);
    prm.setValueNotifyingHost (prm.convertTo0to1 (plain));
}

/** Opens the text field of every `nth` value below a component (what a double-click does). */
void typeValues (juce::Component& c, int& count, int nth)
{
    if (! c.isVisible()) return;
    const bool value = dynamic_cast<DragControl*> (&c) != nullptr || dynamic_cast<st::Knob*> (&c) != nullptr || dynamic_cast<st::NumberBox*> (&c) != nullptr;
    if (value && count++ % nth == 0)
    {
        auto p = c.getLocalBounds().toFloat().getCentre();
        if (auto* k = dynamic_cast<st::Knob*> (&c)) p = k->getDialBounds().getCentre();
        st::testing::doubleClick (c, p);
    }
    for (auto* child : juce::Array<juce::Component*> (c.getChildren())) typeValues (*child, count, nth);
}

/** The same for the handle of a display, or of the stage, whose tooltip begins like this. */
bool typeHandle (juce::Component& c, const juce::String& tip)
{
    if (! c.isVisible()) return false;
    if (auto* t = dynamic_cast<juce::TooltipClient*> (&c); t != nullptr && (dynamic_cast<Display*> (&c) != nullptr || dynamic_cast<HarmonyStage*> (&c) != nullptr))
        for (float x = 6.0f; x < (float) c.getWidth(); x += 4.0f)
            for (float y = 10.0f; y < (float) c.getHeight(); y += 3.0f)
            {
                c.mouseMove (st::testing::mouseEvent (c, { x, y }));
                if (t->getTooltip().startsWith (tip)) { st::testing::doubleClick (c, { x + 2.0f, y + 2.0f }); return true; }
            }
    for (auto* child : juce::Array<juce::Component*> (c.getChildren())) if (typeHandle (*child, tip)) return true;
    return false;
}

/** A synthetic singer, streamed block by block in a loop. */
void feed (StVoxProcessor& p, int blocks, int blockSize, bool midiChord = false)
{
    static const auto song = TestVoice::phrase (48000.0, { 57, 59, 60, 64, 62, 57, 0, 55, 57, 60, 67, 64, 62, 60, 59, 57, 0 }, 0.42, 28.0, 38.0, true);
    static int at = 0;
    juce::AudioBuffer<float> buf (2, blockSize);
    for (int b = 0; b < blocks; ++b)
    {
        juce::MidiBuffer midi;
        if (midiChord && b == 0) for (int n : { 57, 60, 64, 69 }) midi.addEvent (juce::MidiMessage::noteOn (1, n, 0.8f), 0);
        for (int i = 0; i < blockSize; ++i)
        {
            for (int c = 0; c < 2; ++c) buf.setSample (c, i, song.getSample (c, at));
            at = (at + 1) % song.getNumSamples();
        }
        p.processBlock (buf, midi);
    }
}

struct Snapshotter : juce::Timer
{
    struct Job
    {
        std::function<void()> setup;
        juce::String name;
        float scale = 1.0f;
        Section section = Section::correction;
        style::Module module = style::Module::tune;
        std::function<void (StVoxEditor&)> afterOpen = {};
        int ticks = 60;
        bool midi = false;
        std::function<void (StVoxEditor&)> justBefore = {};      // right before the picture (an open text field closes when the focus goes)
    };
    StVoxProcessor& p;
    juce::File dir;
    std::vector<Job> jobs;
    size_t index = 0;
    int ticks = 0;
    bool opened = false;
    std::unique_ptr<juce::AudioProcessorEditor> ed;

    Snapshotter (StVoxProcessor& proc, juce::File d) : p (proc), dir (d) {}

    void timerCallback() override
    {
        if (ed == nullptr)
        {
            if (index >= jobs.size()) { stopTimer(); juce::JUCEApplicationBase::quit(); return; }
            const auto& job = jobs[index];
            for (int l = 0; l < (int) Lock::count; ++l) p.setLocked ((Lock) l, false);      // a full reset between jobs
            p.presets.loadPreset (0);
            for (int l = 0; l < (int) Lock::count; ++l) p.setLocked ((Lock) l, ((defaultLocks >> l) & 1) != 0);
            p.clearShapeAnalysis();
            p.uiState.setProperty ("section", (int) job.section, nullptr);
            p.uiState.setProperty ("module", (int) job.module, nullptr);
            for (int m = 0; m < (int) style::Module::count; ++m) p.uiState.removeProperty ("more_" + juce::String (m), nullptr);
            setParam (p, ids::bypass, 0.0f);
            setParam (p, ids::root, 9.0f);
            setParam (p, ids::scale, 2.0f);
            if (job.setup) job.setup();
            p.applyPendingChanges();
            ed.reset (p.createEditor());
            ed->setSize (juce::roundToInt ((float) StVoxEditor::designWidth * job.scale), juce::roundToInt ((float) StVoxEditor::designHeight * job.scale));
            if (auto* e = dynamic_cast<StVoxEditor*> (ed.get())) e->driveFramesManually();       // the same picture in every run
            feed (p, 600, 512, job.midi);
            p.storeShapeAnalysis();
            ticks = 0;
            opened = false;
        }

        feed (p, 2, 400);
        if (auto* e = dynamic_cast<StVoxEditor*> (ed.get())) e->stepFrame (800.0 / 48000.0);
        if (! opened && ticks > 6 && jobs[index].afterOpen)
            if (auto* e = dynamic_cast<StVoxEditor*> (ed.get())) { jobs[index].afterOpen (*e); opened = true; }

        // drawn a few times over: what is kept from one frame to the next is in the picture as well
        if (++ticks > jobs[index].ticks - 5 && ticks <= jobs[index].ticks) ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
        if (ticks > jobs[index].ticks)
        {
            if (auto* e = dynamic_cast<StVoxEditor*> (ed.get()); e != nullptr && jobs[index].justBefore) jobs[index].justBefore (*e);
            auto img = ed->createComponentSnapshot (ed->getLocalBounds(), true, 2.0f);
            auto file = dir.getChildFile (jobs[index].name.replace ("docs_", "") + ".png");
            file.deleteFile();
            juce::FileOutputStream out (file);
            juce::PNGImageFormat().writeImageToStream (img, out);
            std::cout << "wrote " << file.getFullPathName() << "\n";
            ed.reset();
            ++index;
        }
    }
};

juce::File snapshotDir;
juce::StringArray only;

struct SnapshotApp : juce::JUCEApplicationBase
{
    std::unique_ptr<StVoxProcessor> proc;
    std::unique_ptr<Snapshotter> snap;
    std::unique_ptr<StVoxProcessor> second;          // with it "for all instances" appears beside Monitoring and Key

    const juce::String getApplicationName() override { return "StVoxSnapshots"; }
    const juce::String getApplicationVersion() override { return "1"; }
    bool moreThanOneInstanceAllowed() override { return true; }
    void anotherInstanceStarted (const juce::String&) override {}
    void suspended() override {}
    void resumed() override {}
    void systemRequestedQuit() override { quit(); }
    void unhandledException (const std::exception*, const juce::String&, int) override {}
    void shutdown() override { snap.reset(); second.reset(); proc.reset(); }

    void initialise (const juce::String&) override
    {
        proc = std::make_unique<StVoxProcessor>();
        auto& p = *proc;
        p.setPlayConfigDetails (2, 2, 48000.0, 512);
        p.prepareToPlay (48000.0, 512);
        snapshotDir.createDirectory();

        static juce::PropertySet stars;                     // leave the user's favourites alone
        Favorites::testStore = &stars;
        for (auto& preset : p.presets.getPresets()) if (juce::StringArray { "Polished Pop", "Velvet Soul", "Octave Bed" }.contains (preset.name)) Favorites::set (preset, true);

        using style::Module;
        snap = std::make_unique<Snapshotter> (p, snapshotDir);
        auto add = [this] (Snapshotter::Job j) { if (only.isEmpty() || std::any_of (only.begin(), only.end(), [&] (auto& s) { return j.name.contains (s); })) snap->jobs.push_back (std::move (j)); };

        auto chain = [&p]
        {
            setParam (p, ids::tuneOn, 1.0f);           setParam (p, ids::tuneSpeed, 62.0f);      setParam (p, ids::tuneHumanize, 35.0f);
            setParam (p, ids::gateOpen, -38.0f);       setParam (p, ids::gateClose, -46.0f);
            setParam (p, ids::shapeAmount, 80.0f);     setParam (p, ids::shapeDynamic, 45.0f);   setParam (p, ids::shapeTarget, 2.0f);
            setParam (p, ids::essAmount, 55.0f);
            setParam (p, ids::eq (0, "on"), 1.0f);     setParam (p, ids::eq (2, "gain"), -3.5f); setParam (p, ids::eq (4, "gain"), 2.5f); setParam (p, ids::eq (6, "gain"), 4.0f);
            setParam (p, ids::optoAmount, 52.0f);      setParam (p, ids::compTube, 30.0f);
            setParam (p, ids::satMix, 35.0f);          setParam (p, ids::satDrive, 60.0f);       setParam (p, ids::satLowCut, 180.0f);
        };
        auto voicing = [&p] (int i) { p.applyVoicing (i); setParam (p, ids::voice (4, "pan"), -100.0f); };
        auto wet = [&p]
        {
            setParam (p, ids::delayOn, 1.0f);   setParam (p, ids::delayPingPong, 1.0f); setParam (p, ids::delayFeedback, 55.0f); setParam (p, ids::delayDuck, 50.0f);
            setParam (p, ids::reverbOn, 1.0f);  setParam (p, ids::modOn, 1.0f);         setParam (p, ids::doublerOn, 1.0f);
        };

        auto preset = [&p] (const char* name)
        {
            const auto& all = p.presets.getPresets();
            for (int i = 0; i < (int) all.size(); ++i) if (all[(size_t) i].isFactory && all[(size_t) i].name == name) p.presets.loadPreset (i);
        };
        add ({ {}, "01_default", 1.0f });
        add ({ chain, "02_tune", 1.0f });
        add ({ chain, "03_gate", 1.0f, Section::correction, Module::gate });
        add ({ [=, &p] { chain(); p.startShapeAnalysis(); }, "04_shape", 1.0f, Section::correction, Module::shape });
        add ({ {}, "05_shape_unknown", 1.0f, Section::correction, Module::shape });
        add ({ {}, "06_shape_listening", 1.0f, Section::correction, Module::shape, [&p] (StVoxEditor&) { p.startShapeAnalysis(); } });
        add ({ chain, "07_deess", 1.0f, Section::correction, Module::deEsser });
        add ({ chain, "08_eq", 1.0f, Section::correction, Module::eq });
        add ({ chain, "09_comp", 1.0f, Section::correction, Module::compressor });
        add ({ [=, &p] { chain(); setParam (p, ids::compType, 1.0f); setParam (p, ids::fetAmount, 65.0f); }, "10_comp_fet", 1.0f, Section::correction, Module::compressor });
        add ({ [=, &p] { chain(); setParam (p, ids::compType, 2.0f); setParam (p, ids::multiAmount, 65.0f); }, "11_comp_multi", 1.0f, Section::correction, Module::compressor });
        add ({ chain, "12_saturate", 1.0f, Section::correction, Module::saturation });
        add ({ {}, "13_harmonies_empty", 1.0f, Section::harmonies });
        add ({ [=] { chain(); voicing (3); }, "14_harmonies", 1.0f, Section::harmonies });
        add ({ [=, &p]
        {
            voicing (4);
            setParam (p, ids::pairLink (1), 0.0f);
            setParam (p, ids::voice (3, "interval"), 5.0f);
            setParam (p, ids::midiOn, 1.0f);
            setParam (p, ids::midiUnison, 1.0f);
        }, "15_harmonies_midi", 1.0f, Section::harmonies, Module::tune, {}, 60, true });
        add ({ {}, "16_effects_off", 1.0f, Section::effects });
        add ({ [=, &p] { wet(); setParam (p, ids::modType, 1.0f); }, "17_effects", 1.0f, Section::effects });
        add ({ [=, &p]
        {
            wet();
            setParam (p, ids::delayType, 1.0f); setParam (p, ids::reverbType, 2.0f); setParam (p, ids::delaySync, 0.0f); setParam (p, ids::reverbDuck, 50.0f);
        }, "18_effects_multitap", 1.0f, Section::effects });
        add ({ [=, &p] { wet(); setParam (p, ids::delayType, 3.0f); setParam (p, ids::inputMode, 1.0f); setParam (p, ids::modSync, 1.0f); }, "19_effects_dual_stereo", 1.0f, Section::effects });
        add ({ chain, "20_scale_editor", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { e.openScaleEditor(); } });
        const auto listen = [&p] { p.startKeyDetection(); };
        add ({ [=] { chain(); listen(); }, "20_key_listening", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { e.openScaleEditor(); }, 420 });
        add ({ [=] { chain(); listen(); }, "20_key_found", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { e.openScaleEditor(); }, 2400 });
        add ({ [=, &p] { chain(); setParam (p, ids::bypass, 1.0f); }, "21_bypass", 1.0f });
        add ({ chain, "22_small_eq", 0.75f, Section::correction, Module::eq });
        add ({ [=] { chain(); voicing (4); }, "23_small_harmonies", 0.75f, Section::harmonies });
        add ({ chain, "24_small_tune", 0.75f });
        add ({ [=, &p] { setParam (p, ids::inputMode, 1.0f); voicing (4); }, "25_harmonies_stereo", 1.0f, Section::harmonies });
        add ({ [=, &p] { chain(); p.uiState.setProperty ("more_5", true, nullptr); }, "27_comp_more", 1.0f, Section::correction, Module::compressor });
        add ({ [=, &p] { chain(); p.uiState.setProperty ("more_1", true, nullptr); }, "28_gate_more", 1.0f, Section::correction, Module::gate });
        add ({ [=, &p]
        {
            chain();
            auto order = p.getModuleOrder();
            order.move (Module::compressor, 1);
            order.move (Module::saturation, 2);
            p.setModuleOrder (order);
        }, "29_reordered", 1.0f, Section::correction, Module::compressor, [] (StVoxEditor& e) { e.getUtility().reveal(); } });
        add ({ [=] { preset ("Velvet Soul"); }, "30_presets", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { e.openPresets(); } });
        add ({ [=] { preset ("Octave Bed"); }, "31_presets_search", 1.0f, Section::harmonies, Module::tune, [] (StVoxEditor& e) { e.openPresets(); e.getPresetBrowser()->setSearch ("oct"); } });
        add ({ [=, this] { chain(); second = std::make_unique<StVoxProcessor>(); }, "32_two_instances", 1.0f, Section::correction, Module::shape, [] (StVoxEditor& e) { e.getUtility().reveal(); } });
        add ({ chain, "26_multiview", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { e.openMultiView(); } });
        add ({ chain, "33_typing", 1.0f, Section::correction, Module::tune, {}, 60, false, [] (StVoxEditor& e) { int n = 0; typeValues (e.getContent(), n, 1); } });
        add ({ [=] { wet(); }, "34_typing_effects", 1.0f, Section::effects, Module::tune, {}, 60, false, [] (StVoxEditor& e) { int n = 0; typeValues (e.getContent(), n, 2); } });
        add ({ [=, &p] { wet(); setParam (p, ids::inputGain, 15.0f); setParam (p, ids::limiter, -6.0f); setParam (p, ids::outputGain, 9.0f); setParam (p, ids::monitoring, 0.0f);
                         setParam (p, ids::root, 8.0f); setParam (p, ids::scale, 3.0f); setParam (p, ids::harmoniesOn, 0.0f); }, "35_loud", 1.0f, Section::effects });
        add ({ [=] { wet(); }, "36_small_effects", 0.75f, Section::effects });
        add ({ chain, "37_save_prompt", 1.0f, Section::correction, Module::tune, [] (StVoxEditor& e) { st::TextPrompt::show (e.getContent(), "Save preset", "My Voice", "Save", [] (const juce::String&) {}); } });
        add ({ chain, "38_bypassed_multiview", 1.0f, Section::correction, Module::tune, [&p] (StVoxEditor& e) { e.openMultiView(); setParam (p, ids::bypass, 1.0f); setParam (p, ids::effectsOn, 0.0f); } });
        struct Typed { const char *name, *tip; Section section; Module module; };
        for (const auto& t : { Typed { "39_typing_gate", "Close:", Section::correction, Module::gate }, Typed { "40_typing_deess", "Edge of", Section::correction, Module::deEsser },
                               Typed { "41_typing_eq", "Bell 2", Section::correction, Module::eq }, Typed { "42_typing_comp", "Threshold", Section::correction, Module::compressor },
                               Typed { "43_typing_sat", "Low Cut", Section::correction, Module::saturation }, Typed { "44_typing_lead", "The lead", Section::harmonies, Module::tune } })
            add ({ chain, t.name, 1.0f, t.section, t.module, {}, 60, false, [tip = juce::String (t.tip)] (StVoxEditor& e) { typeHandle (e.getContent(), tip); } });
        add ({ [=, &p] { chain(); setParam (p, ids::mainLevel, 6.0f); }, "45_typing_loud_lead", 0.75f, Section::harmonies, Module::tune, {}, 60, false, [] (StVoxEditor& e) { typeHandle (e.getContent(), "The lead"); } });
        // the pictures in docs/: --snapshot docs docs_
        add ({ [=, &p] { preset ("Polished Pop"); p.startShapeAnalysis(); }, "docs_screenshot", 1.0f, Section::correction, Module::tune });
        add ({ [=] { preset ("Full Triad"); }, "docs_harmonies", 1.0f, Section::harmonies });
        add ({ [=] { preset ("Polished Pop"); }, "docs_effects", 1.0f, Section::effects });
        snap->startTimer (4);
    }
};

juce::JUCEApplicationBase* createSnapshotApp() { return new SnapshotApp(); }
}

int runSnapshots (int argc, char** argv)
{
    juce::StringArray args (argv + 1, argc - 1);
    const int at = args.indexOf ("--snapshot") + 1;
    snapshotDir = juce::File (args[at]);
    for (int i = at + 1; i < args.size(); ++i) only.add (args[i]);
    juce::JUCEApplicationBase::createInstance = &createSnapshotApp;
    return st::runTestApp (argc, argv);
}
