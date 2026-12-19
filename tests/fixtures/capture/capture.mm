// Captures saved states, parameter tables and reference audio from a released ST Vox binary (hosted VST3 + AU).
//   CFFIXED_USER_HOME=<empty folder> capture <vst3> <au> <version> <outdir> [early]
// The bundles are loaded where they are: nothing is installed or registered with the system (the AU's factory function
// is registered inside this process only).
// Presets, A / B, undo, "Save", tabs, cards, Analyze and the drags are mouse events in the 0.1.0 editor: a later editor needs other
// coordinates (look at <version>-editor-*.png).
#import <AppKit/AppKit.h>
#include <AudioToolbox/AudioToolbox.h>
#include <dlfcn.h>
#include <objc/runtime.h>
#define JUCE_DONT_DECLARE_PROJECTINFO 1
#include <JuceHeader.h>
#include "../../StateCompatShared.h"
#pragma clang diagnostic ignored "-Wnullable-to-nonnull-conversion"
using namespace juce;

static void pump (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }
static void die (const String& s) { std::cout << "ERROR " << s << std::endl; _exit (1); }
static std::unique_ptr<XmlElement> xmlOf (const MemoryBlock& mb) { return AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize()); }
static String uiAttr (const MemoryBlock& mb, const String& name) { auto x = xmlOf (mb); auto* u = x->getChildByName ("UI"); return u == nullptr ? String() : u->getStringAttribute (name); }

//==============================================================================
struct Host
{
    std::unique_ptr<AudioPluginInstance> p;
    juce::AudioBuffer<float> buf;
    double rate; int block;
    String uid; PluginDescription desc;

    /** `prepared`: ready to play, two blocks of silence through. */
    Host (const String& path, double sr = 48000.0, int blockSize = 512, int ins = 2, int outs = 2, bool prepared = true) : rate (sr), block (blockSize)
    {
        static VST3PluginFormat fmt;
        OwnedArray<PluginDescription> d;
        fmt.findAllTypesForFile (d, path);
        if (d.isEmpty()) die ("no VST3 in " + path);
        uid = d[0]->createIdentifierString();
        desc = *d[0];
        String err;
        p = fmt.createInstanceFromDescription (*d[0], sr, block, err);
        if (p == nullptr) die (err);
        AudioProcessor::BusesLayout layout;
        layout.inputBuses.add (AudioChannelSet::canonicalChannelSet (ins)); layout.outputBuses.add (AudioChannelSet::canonicalChannelSet (outs));
        if (! p->setBusesLayout (layout) || p->getTotalNumInputChannels() != ins || p->getTotalNumOutputChannels() != outs) die ("layout");
        buf.setSize (jmax (ins, outs), block);
        if (prepared) { p->prepareToPlay (sr, block); run (2); }
    }
    ~Host() { p->setPlayHead (nullptr); p->releaseResources(); p = nullptr; pump (30); }
    void run (int blocks) { MidiBuffer m; for (int i = 0; i < blocks; ++i) { buf.clear(); p->processBlock (buf, m); } }
    void settle() { run (2); pump (60); run (4); pump (40); run (2); }
    void set (int i, float v) { p->getParameters()[i]->setValue (v); }
    MemoryBlock stateNow()   // the IComponent chunk: what the DAW stores and hands back
    {
        MemoryBlock mb; p->getStateInformation (mb);
        auto xml = AudioProcessor::getXmlFromBinary (mb.getData(), (int) mb.getSize());
        if (xml == nullptr) die ("host state");
        for (auto* e : xml->getChildIterator())
            if (e->hasTagName ("IComponent")) { MemoryBlock r; r.fromBase64Encoding (e->getAllSubText()); return r; }
        die ("no IComponent"); return {};
    }
    MemoryBlock component() { settle(); return stateNow(); }
    void restore (const MemoryBlock& comp)
    {
        XmlElement root ("VST3PluginState");
        root.createNewChildElement ("IComponent")->addTextElement (comp.toBase64Encoding());
        MemoryBlock mb; AudioProcessor::copyXmlToBinary (root, mb);
        p->setStateInformation (mb.getData(), (int) mb.getSize());
    }
    void load (const MemoryBlock& comp) { restore (comp); settle(); }
    /** The steps of compat::makeReady, then the reference signal. */
    compat::Rendered render (const compat::RenderSpec& spec, const MemoryBlock& state)
    {
        compat::makeReady (spec, [&] { p->releaseResources(); p->prepareToPlay (rate, block); }, [&] { restore (state); }, [&] (int n) { run (n); }, [] { pump (60); });
        transport.spec = &spec;
        if (spec.tempo > 0.0) p->setPlayHead (&transport);
        std::map<String, AudioProcessorParameter*> byId;
        if (spec.automation) for (auto* q : p->getParameters()) byId[dynamic_cast<HostedAudioProcessorParameter*> (q)->getParameterID()] = q;
        return compat::play (spec, [&] (juce::AudioBuffer<float>& b, MidiBuffer& m, int index) { transport.b = index; p->processBlock (b, m); },
                             [&] (const char* id, float v)
                             {
                                 const auto it = byId.find (String ((uint32) (String (id).hashCode() & 0x7fffffff)));
                                 if (it == byId.end()) die ("no parameter " + String (id));
                                 it->second->setValue (v);
                             });
    }
    compat::Transport transport;
    std::vector<float> values() { std::vector<float> v; for (auto* q : p->getParameters()) v.push_back (q->getValue()); return v; }
};

//==============================================================================
static AudioComponent registerAu (const String& path, OSType type)
{
    auto* h = dlopen ((path + "/Contents/MacOS/ST Vox").toRawUTF8(), RTLD_NOW | RTLD_LOCAL);
    if (h == nullptr) die (dlerror());
    auto f = (AudioComponentFactoryFunction) dlsym (h, "ST_VoxAUFactory");
    if (f == nullptr) die ("no AU factory");
    AudioComponentDescription d { type, 'Stvx', 'StAu', 0, 0 };
    return AudioComponentRegister (&d, type == kAudioUnitType_MusicEffect ? CFSTR ("Compat: ST Vox (MIDI)") : CFSTR ("Compat: ST Vox"), 0x7fff0000, f);
}
struct Au
{
    AudioUnit u = nullptr;
    juce::AudioBuffer<float> in { 2, 512 }, out { 2, 512 };
    Float64 time = 0;
    Au (AudioComponent c, bool initialise = true)
    {
        if (AudioComponentInstanceNew (c, &u) != noErr) die ("AU new");
        Float64 sr = 48000.0;
        for (auto scope : { kAudioUnitScope_Input, kAudioUnitScope_Output }) AudioUnitSetProperty (u, kAudioUnitProperty_SampleRate, scope, 0, &sr, sizeof sr);
        UInt32 frames = 512; AudioUnitSetProperty (u, kAudioUnitProperty_MaximumFramesPerSlice, kAudioUnitScope_Global, 0, &frames, sizeof frames);
        AURenderCallbackStruct cb { pull, this };
        AudioUnitSetProperty (u, kAudioUnitProperty_SetRenderCallback, kAudioUnitScope_Input, 0, &cb, sizeof cb);
        if (initialise) AudioUnitInitialize (u);
    }
    ~Au() { AudioUnitUninitialize (u); AudioComponentInstanceDispose (u); pump (30); }
    static OSStatus pull (void* self, AudioUnitRenderActionFlags*, const AudioTimeStamp*, UInt32, UInt32 n, AudioBufferList* l)
    {
        auto& a = *static_cast<Au*> (self);
        for (UInt32 c = 0; c < l->mNumberBuffers; ++c)
        {
            if (l->mBuffers[c].mData == nullptr) l->mBuffers[c].mData = a.in.getWritePointer ((int) c);
            else memcpy (l->mBuffers[c].mData, a.in.getReadPointer ((int) c), n * 4);
        }
        return noErr;
    }
    void process()
    {
        struct { AudioBufferList l; ::AudioBuffer second; } list;
        list.l.mNumberBuffers = 2;
        for (int c = 0; c < 2; ++c) list.l.mBuffers[c] = { 1, 512 * 4, out.getWritePointer (c) };
        AudioTimeStamp ts {}; ts.mSampleTime = time; ts.mFlags = kAudioTimeStampSampleTimeValid; time += 512;
        AudioUnitRenderActionFlags flags = 0;
        if (AudioUnitRender (u, &flags, &ts, 0, 512, &list.l) != noErr) die ("AU render");
        for (int c = 0; c < 2; ++c) if (list.l.mBuffers[c].mData != out.getWritePointer (c)) out.copyFrom (c, 0, (const float*) list.l.mBuffers[c].mData, 512);
    }
    void silence (int blocks) { in.clear(); for (int i = 0; i < blocks; ++i) process(); }
    /** Like Host::render, 48 kHz, 512 samples, stereo. */
    compat::Rendered render (const compat::RenderSpec& spec, const MemoryBlock& state)
    {
        compat::makeReady (spec, [&] { AudioUnitUninitialize (u); AudioUnitInitialize (u); }, [&] { load (state); }, [&] (int n) { silence (n); }, [] { pump (60); });
        return compat::play (spec, [this] (juce::AudioBuffer<float>& b, MidiBuffer& m, int)
        {
            for (const auto e : m) MusicDeviceMIDIEvent (u, e.data[0], e.data[1], e.data[2], (UInt32) e.samplePosition);
            for (int c = 0; c < 2; ++c) in.copyFrom (c, 0, b, c, 0, 512);
            process();
            for (int c = 0; c < 2; ++c) b.copyFrom (c, 0, out, c, 0, 512);
        }, [] (const char*, float) {});
    }
    NSMutableDictionary* info()
    {
        CFPropertyListRef pl = nullptr; UInt32 sz = sizeof pl;
        if (AudioUnitGetProperty (u, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &pl, &sz) != noErr) die ("ClassInfo");
        return [(__bridge NSDictionary*) pl mutableCopy];
    }
    MemoryBlock state() { NSData* d = info()[@"jucePluginState"]; return { d.bytes, d.length }; }
    void load (const MemoryBlock& mb)
    {
        auto* i = info(); i[@"jucePluginState"] = [NSData dataWithBytes: mb.getData() length: mb.getSize()];
        CFPropertyListRef pl = (__bridge CFPropertyListRef) i;
        if (AudioUnitSetProperty (u, kAudioUnitProperty_ClassInfo, kAudioUnitScope_Global, 0, &pl, sizeof pl) != noErr) die ("set ClassInfo");
    }
    float get (UInt32 id) { float v = -99; AudioUnitGetParameter (u, id, kAudioUnitScope_Global, 0, &v); return v; }
    double latencySeconds() { Float64 l = -1; UInt32 s = sizeof l; AudioUnitGetProperty (u, kAudioUnitProperty_Latency, kAudioUnitScope_Global, 0, &l, &s); return l; }
    std::vector<AudioUnitParameterID> list()
    {
        UInt32 size = 0; AudioUnitGetPropertyInfo (u, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, &size, nullptr);
        std::vector<AudioUnitParameterID> ids (size / 4);
        AudioUnitGetProperty (u, kAudioUnitProperty_ParameterList, kAudioUnitScope_Global, 0, ids.data(), &size);
        return ids;
    }
};

//==============================================================================
/** A tar archive, gzipped as a whole: the sessions are much alike. */
struct Tar
{
    MemoryOutputStream o;
    void add (const String& name, const MemoryBlock& mb)
    {
        char h[512] {};
        const auto put = [&h] (int at, const String& text) { memcpy (h + at, text.toRawUTF8(), text.getNumBytesAsUTF8()); };
        const auto octal = [] (int64 v, int digits) { String t; for (; digits > 0; --digits) { t = String ((int) (v & 7)) + t; v >>= 3; } return t; };
        put (0, name); put (100, "0000644"); put (108, "0000000"); put (116, "0000000");
        put (124, octal ((int64) mb.getSize(), 11)); put (136, octal (1797595200, 11)); put (148, "        "); put (156, "0"); put (257, "ustar"); put (263, "00");
        int sum = 0; for (char c : h) sum += (uint8) c;
        put (148, octal (sum, 6)); h[154] = 0; h[155] = ' ';
        o.write (h, 512); o.write (mb.getData(), mb.getSize());
        o.writeRepeatedByte (0, (512 - mb.getSize() % 512) % 512);
    }
    MemoryBlock finish() { o.writeRepeatedByte (0, 1024); return o.getMemoryBlock(); }
};

static String innerXml (const MemoryBlock& mb) { auto x = xmlOf (mb); return x != nullptr ? x->toString() : String(); }
static MemoryBlock edited (const MemoryBlock& mb, std::function<void (XmlElement&)> edit)
{
    auto x = xmlOf (mb); if (x == nullptr) die ("state xml");
    edit (*x); MemoryBlock r; AudioProcessor::copyXmlToBinary (*x, r); return r;
}
static std::map<String, String> plainValues (const MemoryBlock& mb)
{
    std::map<String, String> m; auto x = xmlOf (mb);
    for (auto* e : x->getChildByName ("STATE")->getChildWithTagNameIterator ("PARAM")) m[e->getStringAttribute ("id")] = e->getStringAttribute ("value");
    return m;
}
static void write (const File& f, const void* data, size_t size)
{
    f.deleteFile(); FileOutputStream o (f); GZIPCompressorOutputStream z (o, 9, GZIPCompressorOutputStream::windowBitsGZIP); z.write (data, size); z.flush();
}
static void write (const File& f, const MemoryBlock& mb) { write (f, mb.getData(), mb.getSize()); }
static void write (const File& f, const String& s) { write (f, s.toRawUTF8(), s.getNumBytesAsUTF8()); }
static String csv (const String& s) { return "\"" + s.replace ("\"", "\"\"") + "\""; }

//==============================================================================
static NSView* pluginView (NSView* v)   // deepest JUCE view inside the host window
{
    NSView* best = nil;
    for (NSView* s in v.subviews) if (NSView* r = pluginView (s)) best = r;
    if (best != nil) return best;
    return [NSStringFromClass ([v class]) hasPrefix: @"JUCEView"] ? v : nil;
}
// the editor window stays off screen: tell JUCE's hit test that it is the one under the pointer
static NSInteger theWindow = 0;
static BOOL noMenu (id, SEL, NSMenuItem*, NSPoint, NSView*) { std::cout << "    (a menu was asked for)" << std::endl; return NO; }   // a menu would wait for the user
static NSInteger windowAtPoint (id, SEL, NSPoint, NSInteger) { return theWindow; }
static void click (NSView* v, float x, float y)
{
    NSPoint p = NSMakePoint (x, y);
    if (! v.isFlipped) p.y = v.bounds.size.height - p.y;
    p = [v convertPoint: p toView: nil];
    auto ev = [&] (NSEventType t, int n) { return [NSEvent mouseEventWithType: t location: p modifierFlags: 0 timestamp: [[NSProcessInfo processInfo] systemUptime]
                                                  windowNumber: v.window.windowNumber context: nil eventNumber: 0 clickCount: n pressure: 1.0f]; };
    [v mouseMoved: ev (NSEventTypeMouseMoved, 0)]; pump (60);
    [v mouseDown: ev (NSEventTypeLeftMouseDown, 1)];   // nothing in between: the real pointer could take over
    [v mouseUp: ev (NSEventTypeLeftMouseUp, 1)]; pump (250);
}
static void picture (NSView* v, const File& f)
{
    if (auto* rep = [v bitmapImageRepForCachingDisplayInRect: v.bounds])
    {
        [v cacheDisplayInRect: v.bounds toBitmapImageRep: rep];
        [[rep representationUsingType: NSBitmapImageFileTypePNG properties: @{}] writeToFile: [NSString stringWithUTF8String: f.getFullPathName().toRawUTF8()] atomically: YES];
    }
}

static void drag (NSView* v, float x, float y, float dx, float dy)
{
    auto at = [&] (float px, float py) { NSPoint p = NSMakePoint (px, py); if (! v.isFlipped) p.y = v.bounds.size.height - p.y; return [v convertPoint: p toView: nil]; };
    auto ev = [&] (NSEventType t, NSPoint p, int n) { return [NSEvent mouseEventWithType: t location: p modifierFlags: 0 timestamp: [[NSProcessInfo processInfo] systemUptime]
                                                             windowNumber: v.window.windowNumber context: nil eventNumber: 0 clickCount: n pressure: 1.0f]; };
    [v mouseMoved: ev (NSEventTypeMouseMoved, at (x, y), 0)]; pump (60);
    [v mouseDown: ev (NSEventTypeLeftMouseDown, at (x, y), 1)];
    for (int i = 1; i <= 6; ++i) [v mouseDragged: ev (NSEventTypeLeftMouseDragged, at (x + dx * (float) i / 6.0f, y + dy * (float) i / 6.0f), 1)];
    [v mouseUp: ev (NSEventTypeLeftMouseUp, at (x + dx, y + dy), 1)]; pump (250);
}

//==============================================================================
int main (int argc, char** argv)
{
    if (argc < 5) die ("usage");
    ScopedJuceInitialiser_GUI gui;
    Process::setDockIconVisible (false);
    const String vst3 (argv[1]), au (argv[2]), ver (argv[3]);
    const File out { String (argv[4]) };
    out.createDirectory();
    if (SystemStats::getEnvironmentVariable ("CFFIXED_USER_HOME", {}).isEmpty()) die ("set CFFIXED_USER_HOME to an empty folder (this tool saves a user preset)");

    auto h = std::make_unique<Host> (vst3);
    auto params = h->p->getParameters();
    std::cout << h->uid << " v" << h->desc.version << " latency " << h->p->getLatencySamples()
              << " in/out " << h->p->getTotalNumInputChannels() << "/" << h->p->getTotalNumOutputChannels() << std::endl;
    if (h->desc.version != ver) die ("this is version " + h->desc.version);
    const bool early = argc > 5;

    Tar sessions;
    const float pts[] = { 0.0f, 0.1f, 0.25f, 0.5f, 0.75f, 0.9f, 1.0f };
    std::vector<std::pair<String, MemoryBlock>> states;
    auto add = [&] (const String& name) { states.push_back ({ name, h->component() }); };
    add ("default");
    const auto defaultPlain = plainValues (states[0].second);
    // the plug-in's own parameters come first, then the VST3 wrapper's Bypass and its MIDI controllers
    const int n = (int) defaultPlain.size();
    StringArray hostIds; for (int i = 0; i < n; ++i) hostIds.add (dynamic_cast<HostedAudioProcessorParameter*> (params[i])->getParameterID());
    std::map<String, String> idOfHash;
    for (auto& [id, plain] : defaultPlain) idOfHash[String ((uint32) (id.hashCode() & 0x7fffffff))] = id;
    for (auto& i : hostIds) if (idOfHash.count (i) == 0) die ("host ID " + i);
    std::cout << n << " parameters, then " << params[n]->getName (100) << " and " << params.size() - n - 1 << " more of the wrapper" << std::endl;
    auto idx = [&] (const String& id) { const int i = hostIds.indexOf (String ((uint32) (id.hashCode() & 0x7fffffff))); if (i < 0) die ("no parameter " + id); return i; };
    const auto state = [&] (const String& name) -> MemoryBlock { for (auto& s : states) if (s.first == name) return s.second; die ("no state " + name); return {}; };
    const auto fresh = [&] (int channels = 2) { h = nullptr; h = std::make_unique<Host> (vst3, 48000.0, 512, channels, channels); params = h->p->getParameters(); };
    auto steps = [&] (int i) { return params[i]->getNumSteps() < 1000 && params[i]->isDiscrete() ? params[i]->getNumSteps() : 0; };

    /** Values as a user types them; "on" and "off" for switches. */
    using Values = std::vector<std::pair<String, String>>;
    auto set = [&] (const Values& values)
    {
        for (auto& [id, text] : values)
        {
            const int i = idx (id);
            h->set (i, steps (i) == 2 && text == "on" ? 1.0f : steps (i) == 2 && text == "off" ? 0.0f : params[i]->getValueForText (text));
        }
    };
    auto from = [&] (const String& base, const Values& values, const String& name) { fresh(); h->load (state (base)); set (values); add (name); };

    const auto fillDense = [&]
    {
        // every parameter somewhere else than its default
        Random r (77);
        for (int i = 0; i < n; ++i)
        {
            const float d = params[i]->getDefaultValue();
            if (const int s = steps (i); s > 0) h->set (i, (float) ((roundToInt (d * (float) (s - 1)) + 1 + r.nextInt (jmax (1, s - 1))) % s) / (float) (s - 1));
            else h->set (i, d < 0.5f ? d + 0.3f + 0.2f * r.nextFloat() : d - 0.3f - 0.2f * r.nextFloat());
        }
    };
    if (early)   // sessions only, for a later capture: some with the switches that 0.1.0 no longer has in their rarer position
    {
        fillDense(); add ("dense");
        Random r (515);
        for (int k = 0; k < 3; ++k) { fresh(); for (int i = 0; i < n; ++i) h->set (i, r.nextFloat()); if (k < 2) h->set (idx ("bypass"), 0.0f); add ("random" + String (k)); }
        for (auto& [name, mb] : states) { const auto f = out.getChildFile ("early_" + name + ".vst3"); f.replaceWithData (mb.getData(), mb.getSize()); std::cout << f.getFileName() << " " << mb.getSize() << std::endl; }
        h = nullptr; _exit (0);
    }

    // ---- settings
    {
        fillDense();
        add ("dense");
        const auto plain = plainValues (state ("dense"));
        for (auto& [id, value] : defaultPlain) if (plain.at (id) == value) die ("dense leaves " + id + " at its default");
    }
    from ("default", { { "root", "A" }, { "scale", "Natural Minor" }, { "in_gain", "1.5" }, { "tune_on", "on" }, { "tune_speed", "62" }, { "tune_tolerance", "8" }, { "tune_humanize", "35" }, { "tune_formant", "0.7" },
                       { "gate_open", "-44" }, { "gate_close", "-50" }, { "gate_hold", "90" }, { "gate_depth", "32" }, { "ess_amount", "48" }, { "eq1_on", "on" }, { "eq1_freq", "95" }, { "eq3_gain", "-2.4" },
                       { "eq5_gain", "1.7" }, { "eq7_gain", "3.1" }, { "eq_output", "-0.6" }, { "opto_amount", "47" }, { "comp_tube", "22" }, { "opto_output", "1.8" }, { "sat_mix", "31" }, { "sat_drive", "52" },
                       { "sat_low_cut", "180" }, { "dly_on", "on" }, { "dly_note", "1/8" }, { "dly_main", "18" }, { "dly_duck", "40" }, { "rev_on", "on" }, { "rev_main", "16" }, { "rev_duck", "25" },
                       { "dbl_on", "on" }, { "dbl_level", "-15" }, { "lim_ceiling", "-0.8" }, { "out_gain", "-1.3" } }, "chain");
    from ("chain", { { "in_mode", "Stereo" } }, "chain_stereo");
    from ("chain", { { "monitoring", "Tracking" } }, "chain_tracking");
    from ("chain", { { "monitoring", "Tracking" }, { "in_mode", "Stereo" }, { "v1_on", "on" }, { "v2_on", "on" }, { "v5_on", "on" } }, "tracking_stereo");
    from ("chain", { { "monitoring", "Tracking" }, { "tune_on", "off" } }, "tracking_no_tune");
    from ("chain_tracking", { { "corr_on", "off" }, { "fx_on", "off" } }, "tracking_no_correction");
    from ("chain", { { "bypass", "on" } }, "bypass");
    from ("chain", { { "corr_order", "437" }, { "ess_amount", "80" }, { "sat_type", "Digital" } }, "ordered");
    from ("chain", { { "comp_type", "FET" }, { "fet_amount", "64" }, { "fet_ratio", "10:1" }, { "fet_output", "2.2" }, { "comp_attack", "71" }, { "comp_release", "23" }, { "comp_mix", "77" }, { "sat_type", "Tube" } }, "comp_fet");
    from ("chain", { { "comp_type", "Multi" }, { "multi_amount", "58" }, { "multi_preset", "Mid Focus" }, { "multi_output", "2.9" }, { "comp_detector_cut", "Off" } }, "comp_multi");
    from ("default", { { "root", "A" }, { "scale", "Natural Minor" }, { "v1_on", "on" }, { "v2_on", "on" }, { "v1_interval", "2" }, { "v2_interval", "2" }, { "v3_on", "on" }, { "v3_interval", "4" }, { "v3_octave", "-1" },
                       { "v3_formant", "-2.5" }, { "v3_level", "-5" }, { "v6_on", "on" }, { "v6_interval", "-3" }, { "v6_pan", "40R" }, { "pair2_link", "off" }, { "pair3_link", "off" }, { "harm_snap", "on" },
                       { "harm_rnd_pitch", "60" }, { "harm_rnd_time", "45" }, { "harm_width", "80" }, { "harm_level", "1.5" }, { "harm_low_cut", "210" }, { "harm_high_cut", "9000" }, { "main_level", "-2" } }, "harmonies");
    from ("harmonies", { { "monitoring", "Tracking" }, { "tune_on", "on" } }, "harmonies_tracking");
    from ("harmonies", { { "midi_on", "on" }, { "main_mute", "on" } }, "midi");
    from ("midi", { { "midi_hold", "on" }, { "main_mute", "off" }, { "dly_on", "on" } }, "midi_hold");
    from ("midi", { { "midi_unison", "on" }, { "midi_voices", "4" }, { "midi_spread", "27" } }, "midi_unison");
    from ("default", { { "dly_on", "on" }, { "dly_pingpong", "on" }, { "dly_note", "1/8T" }, { "dly_feedback", "55" }, { "dly_mod", "40" }, { "dly_drive", "60" }, { "dly_to_reverb", "30" }, { "rev_on", "on" }, { "rev_type", "Hall" },
                       { "rev_decay", "3.4" }, { "rev_size", "70" }, { "mod_on", "on" }, { "mod_sync", "on" }, { "mod_note", "1/2" }, { "mod_to_reverb", "20" }, { "dbl_on", "on" }, { "dbl_spread", "90" }, { "dbl_level", "-8" },
                       { "dbl_to_reverb", "35" } }, "effects");
    from ("effects", { { "dly_type", "Dual" }, { "dly_sync", "off" }, { "dly_time", "213" }, { "dly_sync_r", "off" }, { "dly_time_r", "317" }, { "dly_diffusion", "45" }, { "rev_type", "Ambience" }, { "rev_width", "60" },
                       { "mod_type", "Phaser" }, { "mod_sync", "off" }, { "mod_rate", "1.7" }, { "mod_manual", "70" }, { "dbl_timing", "31" }, { "dbl_timbre", "80" } }, "effects_other");
    from ("chain", { { "scale", "Custom" }, { "ref_pitch", "432" }, { "note1", "off" }, { "note3", "off" }, { "note4", "off" }, { "note6", "off" }, { "note8", "off" }, { "note10", "off" }, { "note11", "off" }, { "tune_speed", "100" }, { "tune_shift", "-3" } }, "key_custom");
    Random random (2026);
    for (int k = 0; k < 8; ++k)
    {
        fresh();
        for (int i = 0; i < n; ++i) h->set (i, random.nextFloat());
        set ({ { "bypass", "off" }, { "ess_listen", "off" } });
        // these are rendered: not silent, and each routing once
        h->set (idx ("monitoring"), (float) (k & 1)); h->set (idx ("in_mode"), (float) ((k >> 1) & 1));
        set ({ { "main_mute", k == 4 ? "on" : "off" }, { "main_level", k % 2 ? "-6" : "1" }, { "gate_open", k % 3 == 1 ? "-35" : "-60" }, { "gate_close", "-62" }, { "in_gain", "-3" }, { "out_gain", k == 2 ? "4" : "-2" } });
        add ("random" + String (k));
    }

    // ---- the real editor (mouse events)
    auto stateAttr = [&] (const MemoryBlock& mb, const char* name) { return xmlOf (mb)->getChildByName ("STATE")->getStringAttribute (name); };
    auto uiText = [&] (const MemoryBlock& mb) { auto x = xmlOf (mb); auto* u = x->getChildByName ("UI"); return u == nullptr ? String ("no UI") : u->toString (XmlElement::TextFormat().singleLine().withoutHeader()); };
    std::unique_ptr<AudioProcessorEditor> ed; NSView* v = nil; float k = 1.0f;
    auto open = [&]
    {
        ed.reset (h->p->createEditorIfNeeded());
        ed->setTopLeftPosition (-4000, 100);
        ed->addToDesktop (ComponentPeer::windowIsTemporary);
        ed->setVisible (true);
        pump (800);
        v = pluginView ((__bridge NSView*) ed->getPeer()->getNativeHandle());
        if (v == nil) die ("no editor view");
        theWindow = v.window.windowNumber;
        k = (float) v.bounds.size.width / 1100.0f;   // all coordinates are for the window at 100 %
        std::cout << "editor " << v.bounds.size.width << "x" << v.bounds.size.height << " " << NSStringFromClass ([v class]).UTF8String << std::endl;
    };
    method_setImplementation (class_getInstanceMethod ([NSMenu class], @selector (popUpMenuPositioningItem:atLocation:inView:)), (IMP) noMenu);
    method_setImplementation (class_getClassMethod ([NSWindow class], @selector (windowNumberAtPoint:belowWindowWithWindowNumber:)), (IMP) windowAtPoint);
    auto snap = [&] (const String& name) { picture (v, out.getChildFile (ver + "-editor-" + name + ".png")); };
    // a synthetic event is sometimes lost (the window is off screen): repeat it until it did something
    auto until = [&] (const String& what, std::function<void()> act, std::function<bool (const MemoryBlock&)> done)
    {
        for (int i = 0; i < 6; ++i) { act(); auto s = h->component(); if (done (s)) return s; std::cout << "    again: " << what << " " << uiText (s) << std::endl; }
        snap ("failed");
        die ("no reaction: " + what); return MemoryBlock();
    };
    auto tap = [&] (float x, float y) { click (v, x * k, y * k); pump (350); };   // (cards slide open)
    auto value = [&] (int i) { return h->p->getParameters()[i]->getValue(); };
    auto change = [&] (const String& what, const char* id, std::function<void()> act)   // an event that changes a parameter
    {
        const int i = idx (id); const float before = value (i);
        until (what, act, [&, before, i] (const MemoryBlock&) { return std::abs (value (i) - before) > 1.0e-4f; });
        std::cout << "    " << what << ": " << params[i]->getText (value (i), 100) << std::endl;
    };
    auto uiBecomes = [&] (const String& what, float x, float y, const String& name, const String& wanted)
    {
        if (uiAttr (h->component(), name) == wanted) return;
        until (what, [&] { tap (x, y); }, [&] (const MemoryBlock& mb) { return uiAttr (mb, name) == wanted; });
        std::cout << "    " << what << ": " << uiText (h->component()) << std::endl;
    };
    const float y = 22.0f, left = 250.0f;
    const float undoX = left + 15, redoX = left + 51, abX = left + 109, copyX = left + 156, prevX = left + 214, nextX = left + 534, saveX = left + 578;
    const float promptX = 550.0f + 180 - 20 - 48, promptY = 350.0f - 82 + 20 + 34 + 36 + 18 + 15;
    const float tabY = 92.0f, correctionX = 446.0f, harmoniesX = 550.0f, effectsX = 654.0f;

    // opened and closed, nothing touched; then every place the window keeps
    fresh(); open(); snap ("default"); add ("ui_default"); ed = nullptr;
    from ("chain", {}, "ui_chain"); open(); add ("ui_chain_opened");
    uiBecomes ("the Gate card", 492.0f, 492.0f, "module", "1"); snap ("gate"); add ("ui_gate");
    uiBecomes ("its More", 448.0f, 492.0f, "more_1", "1"); snap ("gate_more"); add ("ui_gate_more");
    uiBecomes ("the Harmonies tab", harmoniesX, tabY, "section", "1"); snap ("harmonies"); add ("ui_harmonies");
    uiBecomes ("the third pair", 1180.0f - 1100.0f + 20.0f, 590.0f, "voice", "4"); snap ("pair"); add ("ui_pair");
    uiBecomes ("the Effects tab", effectsX, tabY, "section", "2"); snap ("effects"); add ("ui_effects");
    uiBecomes ("the Correction tab", correctionX, tabY, "section", "0"); add ("ui_back");
    ed = nullptr;

    // a voicing
    from ("default", { { "root", "A" }, { "scale", "Natural Minor" } }, "ui_scale"); open();
    uiBecomes ("the Harmonies tab", harmoniesX, tabY, "section", "1");
    change ("next voicing", "v1_on", [&] { tap (651.0f, 163.0f); });
    tap (651.0f, 163.0f); tap (651.0f, 163.0f); add ("voicing"); snap ("voicing"); ed = nullptr;

    // Shape hears the voice: its Analyze button, then some seconds of singing
    from ("default", { { "shape_amount", "85" }, { "shape_dynamic", "40" }, { "shape_tilt", "0.8" }, { "shape_target", "Airy" } }, "ui_shape"); open();
    uiBecomes ("the Shape card", 650.0f, 492.0f, "module", "2"); snap ("shape");
    until ("Analyze", [&]
    {
        tap (547.0f, 562.0f);
        compat::RenderSpec spec { "voice", "" };
        const auto voice = compat::makeSignal (spec);
        MidiBuffer m;
        for (int pass = 0; pass < 4 && uiAttr (h->stateNow(), "shapeProfile").isEmpty(); ++pass)
        {
            for (int b = 0; b < compat::renderBlocks (spec); ++b)
            {
                for (int c = 0; c < 2; ++c) h->buf.copyFrom (c, 0, voice, c, b * 512, 512);
                h->p->processBlock (h->buf, m);
            }
            pump (300);
        }
    }, [&] (const MemoryBlock& mb) { return uiAttr (mb, "shapeProfile").isNotEmpty(); });
    snap ("shape_heard"); add ("shape_heard"); std::cout << "  " << uiText (state ("shape_heard")) << std::endl;
    ed = nullptr;
    from ("shape_heard", { { "monitoring", "Tracking" }, { "shape_target", "Warm" } }, "shape_tracking");

    // edits with the mouse, then back and forth in the undo history
    fresh(); open();
    change ("Input knob", "in_gain", [&] { drag (v, 78.0f * k, 92.0f * k, 0.0f, -12.0f * k); });
    change ("Monitoring", "monitoring", [&] { tap (299.0f, 111.0f); });
    change ("Voice", "in_mode", [&] { tap (184.0f, 88.0f); });
    change ("Tune", "tune_on", [&] { tap (139.0f, 492.0f); });
    change ("Attack", "tune_speed", [&] { drag (v, 80.0f * k, 628.0f * k, 40.0f * k, 0.0f); });
    uiBecomes ("the Gate card", 492.0f, 492.0f, "module", "1");
    change ("Hold", "gate_hold", [&] { drag (v, 370.0f * k, 628.0f * k, 40.0f * k, 0.0f); });
    change ("Limiter knob", "lim_ceiling", [&] { drag (v, 890.0f * k, 92.0f * k, 0.0f, 25.0f * k); });
    uiBecomes ("the Effects tab", effectsX, tabY, "section", "2");
    change ("Reverb", "rev_on", [&] { tap (516.0f, 167.0f); });
    change ("Reverb decay", "rev_decay", [&] { drag (v, 340.0f * k, 423.0f * k, 30.0f * k, 0.0f); });
    change ("Bypass", "bypass", [&] { tap (55.0f, 684.0f); });
    change ("Bypass off", "bypass", [&] { tap (55.0f, 684.0f); });
    change ("Output knob", "out_gain", [&] { drag (v, 1022.0f * k, 92.0f * k, 0.0f, 9.0f * k); });
    snap ("edited"); add ("edited");
    auto all = [&] { const auto plain = plainValues (h->stateNow()); String s; for (auto& [id, t] : plain) if (t != defaultPlain.at (id)) s << id << " " << t << "  "; return s; };
    h->settle();
    std::vector<String> trail { all() };
    auto step = [&] (float x, const String& what)
    {
        const auto before = all();
        until (what, [&] { tap (x, y); }, [&, before] (const MemoryBlock&) { return all() != before; });
        trail.push_back (all());
        std::cout << "    " << what << ": " << trail.back() << std::endl;
    };
    for (int i = 0; i < 4; ++i) step (undoX, "undo");
    for (int i = 0; i < 2; ++i) step (redoX, "redo");
    if (trail[2] != trail[6]) die ("undo and redo meet");
    for (int i = 0; i < 4; ++i) step (undoX, "undo");
    step (redoX, "redo");
    add ("undo");
    ed = nullptr;

    // what only native menus change (locks, the EQ's range) goes in as the plug-in writes it, like the window's size; then the
    // editor is open once and the plug-in saves what it has made of them
    auto setPreset = [] (XmlElement& x, const String& name, int index) { auto* s = x.getChildByName ("STATE"); s->setAttribute ("stPresetName", name); s->setAttribute ("stPresetIndex", index); };
    struct Ui { const char* name; double scale; int locks, module, eqRange; const char* values; };
    for (const Ui& u : { Ui { "ui_large", 1.25, 0, 4, 24, "dense" }, Ui { "ui_small", 0.75, 127, 5, 12, "random1" }, Ui { "ui_largest", 1.5, 9, 4, 12, "shape_heard" } })
    {
        fresh();
        h->load (edited (state (u.values), [&] (XmlElement& x)
        {
            setPreset (x, "My Voice", 45);   // a user preset this machine doesn't have
            auto* ui = x.getChildByName ("UI"); if (ui == nullptr) die ("no UI state");
            ui->setAttribute ("locks", u.locks); ui->setAttribute ("eqRange", u.eqRange); ui->setAttribute ("module", u.module); ui->setAttribute ("more_5", 1); ui->setAttribute ("scale", u.scale);
        }));
        open();
        add (u.name);
        snap (u.name);
        std::cout << "  " << u.name << " " << uiText (states.back().second) << std::endl;
        if (String (u.name) != "ui_large") { ed = nullptr; continue; }
        auto saved = [] { return File::getSpecialLocation (File::userHomeDirectory).findChildFiles (File::findFiles, true, "*.stpreset"); };
        for (int i = 0; i < 12 && saved().isEmpty(); ++i)   // "Save" in the header; Bypass is on and goes into the file
        {
            if (i % 4 == 0) { tap (60.0f, 15.0f); tap (saveX, y); pump (300); snap ("save"); }
            tap (promptX, promptY); pump (300);
        }
        if (saved().size() != 1) { snap ("failed"); die (String (saved().size()) + " saved presets"); }
        std::cout << "  saved " << saved()[0].getFullPathName() << std::endl;
        MemoryBlock mb; saved()[0].loadFileAsData (mb); sessions.add ("user.stpreset", mb);
        add ("user_saved");

        // loaded again from the list, over other settings, first with the usual locks, then with none
        auto load = [&] (int locks)
        {
            h->load (edited (state ("random2"), [&] (XmlElement& x) { x.getChildByName ("UI")->setAttribute ("locks", locks); }));
            const auto name = saved()[0].getFileNameWithoutExtension();
            for (int i = 0; i < 6 && stateAttr (h->component(), "stPresetName") != name; ++i) tap (prevX, y);
            if (stateAttr (h->component(), "stPresetName") != name) die ("no user preset in the list");
        };
        load (15); add ("user_reloaded");
        load (0);  add ("user_unlocked");
        saved()[0].deleteFile();
        ed = nullptr;
    }

    // every factory preset, until the list starts again
    fresh(); open();
    {
        std::map<int, MemoryBlock> found;
        for (String index;;)
        {
            const auto now = until ("next preset", [&] { tap (nextX, y); }, [&] (auto& s) { const auto i = stateAttr (s, "stPresetIndex"); return i.isNotEmpty() && i != index; });
            index = stateAttr (now, "stPresetIndex");
            if (! found.emplace (index.getIntValue(), now).second) break;
            std::cout << "   " << index << " " << stateAttr (now, "stPresetName") << std::endl;
        }
        const int numPresets = (int) found.size();
        for (auto& [index, now] : found) states.push_back ({ "preset" + String (index).paddedLeft ('0', 2), now });
        if (found.rbegin()->first != numPresets - 1) die ("preset indices");
        std::cout << "  " << numPresets << " factory presets" << std::endl;

        // what a preset leaves alone: nothing but Bypass and Listen, everything that can be locked, the usual locks
        for (auto& [locks, name] : { std::pair { 0, "preset_no_locks" }, { 127, "preset_all_locks" }, { 15, "preset_locks" } })
        {
            h->load (edited (state ("dense"), [&, l = locks] (XmlElement& x) { setPreset (x, "Plate and Slap", 28); x.getChildByName ("UI")->setAttribute ("locks", l); }));
            until ("next preset", [&] { tap (nextX, y); }, [&] (auto& s) { return stateAttr (s, "stPresetIndex") != "28"; });
            add (name);
            std::cout << "  " << name << " " << stateAttr (states.back().second, "stPresetName") << std::endl;
        }

        // A / B: each side its own settings; Bypass, the routing and Listen common to both
        h->load (state ("preset05"));
        const int speed = idx ("tune_speed"); const float a = value (speed);
        auto speedIs = [&] (float l) { return [&, l] (const MemoryBlock&) { return std::abs (value (speed) - l) < 2.0e-3f; }; };
        tap (copyX, y);                      // A -> B
        tap (abX, y);                        // B
        h->set (speed, 0.37f); h->set (idx ("rev_decay"), 0.61f); h->set (idx ("corr_order"), 200.0f / 719.0f); h->settle();
        until ("A", [&] { tap (abX, y); }, speedIs (a));
        h->set (idx ("monitoring"), 0.0f);
        add ("ab_a");
        until ("B", [&] { tap (abX, y); }, speedIs (0.37f));
        std::cout << "  B with " << params[idx ("monitoring")]->getText (value (idx ("monitoring")), 20) << std::endl;
        h->set (idx ("monitoring"), 1.0f);
        add ("ab_b");
        ed = nullptr;
    }

    // ---- the whole range: every parameter at fixed normalised points
    fresh();
    for (float pt : pts)
    {
        for (int i = 0; i < n; ++i) h->set (i, pt);
        add ("sweep" + String (roundToInt (pt * 100.0f)).paddedLeft ('0', 3));
    }

    // ---- sessions of the first build that called itself 0.1.0 (see README.md), made by a run of this tool with "early"
    for (auto* name : { "early_default", "early_dense", "early_random0", "early_random1", "early_random2" })
    {
        MemoryBlock mb; if (! out.getChildFile (String (name) + ".vst3").loadFileAsData (mb)) die ("run this with \"early\" first");
        states.push_back ({ name, mb });
    }

    // ---- AU: what the same version exposes to Logic; the effect (aufx) and the one that gets MIDI (aumf)
    auto comp = registerAu (au, kAudioUnitType_Effect), compMidi = registerAu (au, kAudioUnitType_MusicEffect);
    std::vector<AudioUnitParameterID> auList;
    { Au a (comp), b (compMidi); auList = a.list(); if (auList != b.list()) die ("the two AUs have other parameters"); }
    std::cout << "AU params " << auList.size() << std::endl;

    // ---- what the old plug-in itself reads back from each state, in a fresh instance (VST3 and both AUs must agree)
    std::vector<std::vector<float>> reload; std::vector<int> latency;
    for (auto& [name, mb] : states)
    {
        Host f (vst3); f.load (mb);
        reload.push_back (f.values()); latency.push_back (f.p->getLatencySamples());
        MemoryBlock auState; int auLatency = 0, bad = 0; double worst = 0; bool same = true;
        for (auto c : { comp, compMidi })
        {
            Au g (c); g.load (mb); pump (60);
            for (int i = 0; i < n; ++i)
            {
                const int s = steps (i);
                const float av = g.get ((UInt32) hostIds[i].getLargeIntValue());
                auto* q = params[i];
                const double d = std::abs (av / (s > 1 ? (float) (s - 1) : 1.0f) - reload.back()[(size_t) i]); worst = jmax (worst, d); if (d > 1.0e-6) { if (++bad < 3) std::cout << "      " << q->getName (50) << " " << av << std::endl; }
            }
            const auto now = g.state();
            if (c == comp) auState = now; else same = now == auState;
            auLatency = roundToInt (g.latencySeconds() * 48000.0);
            if (auLatency != latency.back()) die ("latency of the AU in " + name);
        }
        std::cout << "  " << name << ": " << mb.getSize() << " bytes, latency " << latency.back() << " (AU " << auLatency << "), AU vs VST3 " << bad << " differ (max " << worst << "), re-saved identical "
                  << (innerXml (f.component()) == innerXml (mb)) << ", AU chunk = VST3 chunk " << (innerXml (auState) == innerXml (f.component())) << ", aumf chunk = aufx chunk " << same << std::endl;
        if (! same) die ("the two AUs save different states");
        sessions.add (name + ".vst3", mb);
        sessions.add (name + ".au", auState);
    }
    write (out.getChildFile ("sessions-" + ver + ".tar.gz"), sessions.finish());

    // ---- tables
    String t, typed ("param_id,text,value\n");
    t << "index,vst3_id,param_id,name,default,steps,label,automatable";
    for (float pt : pts) t << ",text_" << String (roundToInt (pt * 100.0f));
    for (auto& s : states) t << "," << s.first;
    t << ",choices\n";
    for (int i = 0; i < n; ++i)
    {
        auto* q = params[i];
        const auto id = idOfHash[hostIds[i]];
        t << i << "," << hostIds[i] << "," << id << "," << csv (q->getName (200)) << "," << String (q->getDefaultValue(), 9) << "," << steps (i)
          << "," << csv (q->getLabel()) << "," << (q->isAutomatable() ? 1 : 0);
        for (float pt : pts) t << "," << csv (q->getText (pt, 200));
        for (auto& r : reload) t << "," << String (r[(size_t) i], 9);
        StringArray choices;
        for (int c = 0; c < steps (i); ++c) choices.add (q->getText ((float) c / (float) (steps (i) - 1), 200));
        t << "," << csv (choices.joinIntoString ("|")) << "\n";
        auto type = [&] (const String& text) { typed << id << "," << csv (text) << "," << String (q->getValueForText (text), 9) << "\n"; };
        for (float pt : pts) type (q->getText (pt, 200));   // the plug-in's own texts typed back in
        for (auto* text : compat::typedTexts()) type (text);
    }
    write (out.getChildFile ("released-params.csv.gz"), t);
    write (out.getChildFile ("released-typed.csv.gz"), typed);

    // ---- reference audio: each in an instance of its own, twice, and through the AUs
    String m;
    m << "uid," << h->uid << "\nname," << csv (h->desc.name) << "\nmanufacturer," << csv (h->desc.manufacturerName) << "\n";
    for (auto& [what, path] : { std::pair { "vst3", vst3 }, std::pair { "au", au } })   // which binary this was
    {
        MemoryBlock mb; File (path).getChildFile ("Contents/MacOS/ST Vox").loadFileAsData (mb);
        m << "binary_" << what << "," << (int) mb.getSize() << "," << String::toHexString ((int) compat::hashOf (mb.getData(), mb.getSize())) << "\n";
    }
    for (size_t i = 0; i < states.size(); ++i) m << "latency_" << states[i].first << "," << latency[i] << "\n";
    m << "au_parameter_list"; for (auto id : auList) m << "," << String ((uint32) id); m << "\n";
    MemoryOutputStream samples;
    for (auto& s : compat::renderSpecs())
    {
        const auto mb = state (s.state);
        compat::Rendered r[2]; int lat = 0;
        for (auto& one : r)
        {
            Host f (vst3, s.rate, s.block, s.ins, s.outs, false);
            one = f.render (s, mb);
            lat = f.p->getLatencySamples();
        }
        std::cout << "  render " << s.name << ": two instances identical " << (r[0].hashes == r[1].hashes) << ", peak " << r[0].peak << ", latency " << lat;
        if (! s.automation && s.tempo <= 0.0 && s.ins == 2 && s.outs == 2 && s.block == 512 && s.rate == 48000.0)
        {
            if (s.midi == 0) { Au g (comp, false); std::cout << ", AU identical " << (g.render (s, mb).hashes == r[0].hashes); }
            Au g (compMidi, false); std::cout << ", MIDI AU identical " << (g.render (s, mb).hashes == r[0].hashes);
        }
        std::cout << std::endl;
        if (r[0].peak < 1.0e-3f) die ("silent");
        m << "render," << s.name << "," << lat << "," << String::toHexString ((int) r[0].input);
        for (auto x : r[0].hashes) m << "," << String::toHexString ((int) x);
        m << "\nlevels," << s.name;
        for (auto x : r[0].levels) m << "," << String (x, 2);
        m << "\n";
        samples.write (r[0].kept.data(), r[0].kept.size() * 4);
    }
    write (out.getChildFile ("released-renders.f32.gz"), samples.getMemoryBlock());
    write (out.getChildFile ("released-host.csv.gz"), m);
    std::cout << "done" << std::endl;
    h = nullptr;
    _exit (0);
}
