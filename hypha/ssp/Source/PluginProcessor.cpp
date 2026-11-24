#include "PluginProcessor.h"

#include <cstdio>

#include "schwarm/PackMaker.h"

#include "PluginEditor.h"
#include "ssp/EditorHost.h"

using namespace schwarm;

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range
constexpr float kTrigHysteresis = 0.1f;  // falls below 0.1 to re-arm
constexpr int kMidiTicksPerStep = 6;     // 24 PPQN, 16th-note steps
constexpr int kMaxBlock = 8192;
constexpr int kMaxEvents = 512;

const char* kPackTag = "SCHWARM_PACK";
const char* kPhraseTag = "SCHWARM_PHRASE";
const char* kMidiInTag = "MIDI_IN";           // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";  // added here

bool edge(float v, bool& high) {
    if (!high && v > kTrigThreshold) {
        high = true;
        return true;
    }
    if (high && v < kTrigHysteresis) high = false;
    return false;
}

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    outL_.assign(kMaxBlock, 0.0f);
    rec_.assign(size_t(2 * 10 * 48000), 0.0f);
    outR_.assign(kMaxBlock, 0.0f);
    events_.reserve(kMaxEvents);
    init();
    midiTransportInput(true);  // MIDI start (e.g. I2M.START) resets; off by default in the base class
    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            releaseTriggers();
            if (++tick % 20 == 0 && !quit_.load()) housekeeping();
        }
    });
    StateLink::Hooks hooks;
    hooks.current = [this] {
        const String path = packInfo().path;
        return path.isEmpty() ? String() : File(path).getFileName();
    };
    hooks.load = [this](const String& name) { return loadPackByName(name); };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    hooks.skip = { "touch", "next", "tcircle" };  // triggers: not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("hypha", std::move(hooks));
}

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;  // going away
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

// A pack folder by name, directly in packsRoot(); "" = no pack. False when there is no such pack.
bool PluginProcessor::loadPackByName(const String& name) {
    if (name.isEmpty()) {
        loadPackAsync({});
        return true;
    }
    const File root(packsRoot()), dir = root.getChildFile(name);
    if (!dir.isDirectory() || dir.getParentDirectory() != root) {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.status = "pack not found: " + name;
        return false;
    }
    loadPackAsync(dir.getFullPathName());
    return true;
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();  // no more loads from the Pi; destroyed after the loaders are joined
    quit_.store(true);
    if (house_.joinable()) house_.join();
    if (maker_.joinable()) maker_.join();
    if (loader_.joinable()) loader_.join();
    // audio has stopped by now: free whatever is left in the hand-over chain
    delete pendingPack_.exchange(nullptr);
    for (auto& slot : retired_) delete slot.exchange(nullptr);
    delete activePack_;
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : attrX(*apvt.getParameter(ID::attrx)),
      attrY(*apvt.getParameter(ID::attry)),
      radius(*apvt.getParameter(ID::radius)),
      velocity(*apvt.getParameter(ID::velocity)),
      reach(*apvt.getParameter(ID::reach)),
      likeness(*apvt.getParameter(ID::likeness)),
      spread(*apvt.getParameter(ID::spread)),
      rest(*apvt.getParameter(ID::rest)),
      pattern(*apvt.getParameter(ID::pattern)),
      motion(*apvt.getParameter(ID::motion)),
      rate(*apvt.getParameter(ID::rate)),
      swell(*apvt.getParameter(ID::swell)),
      stretch(*apvt.getParameter(ID::stretch)),
      grain(*apvt.getParameter(ID::grain)),
      gspread(*apvt.getParameter(ID::gspread)),
      borrow(*apvt.getParameter(ID::borrow)),
      pitch(*apvt.getParameter(ID::pitch)),
      delay(*apvt.getParameter(ID::delay)),
      sync(*apvt.getParameter(ID::sync)),
      level(*apvt.getParameter(ID::level)),
      autoOn(*apvt.getParameter(ID::autoon)),
      bars(*apvt.getParameter(ID::bars)),
      hold(*apvt.getParameter(ID::hold)),
      seed(*apvt.getParameter(ID::seed)),
      clockSrc(*apvt.getParameter(ID::clocksrc)),
      clkRate(*apvt.getParameter(ID::clkrate)),
      bpm(*apvt.getParameter(ID::bpm)),
      pan(*apvt.getParameter(ID::pan)),
      follow(*apvt.getParameter(ID::follow)),
      msync(*apvt.getParameter(ID::msync)),
      tcircle(*apvt.getParameter(ID::tcircle)),
      notes(*apvt.getParameter(ID::notes)),
      depth(*apvt.getParameter(ID::depth)),
      attrZ(*apvt.getParameter(ID::attrz)),
      view(*apvt.getParameter(ID::view)),
      next(*apvt.getParameter(ID::next)) {
    for (int i = 0; i < kTouchPads; ++i) touch[i] = apvt.getParameter(String(ID::touch) + String(i + 1));
    pull = apvt.getParameter(ID::pull);
    tilt = apvt.getParameter(ID::tilt);
    mode = apvt.getParameter(ID::mode);
    memory = apvt.getParameter(ID::memory);
    explore = apvt.getParameter(ID::explore);
    chop = apvt.getParameter(ID::chop);
    gate = apvt.getParameter(ID::gate);
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    StringArray patterns;
    for (int i = 0; i < kPatterns; ++i) patterns.add(patternName(i));

    params.add(std::make_unique<BaseFloatParameter>(ID::attrx, "Point X", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::attry, "Point Y", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::radius, "Radius", 0.02f, 0.6f, 0.2f));
    params.add(std::make_unique<BaseFloatParameter>(ID::velocity, "Velocity", 0.0f, 1.0f, 0.8f));

    params.add(std::make_unique<BaseIntParameter>(ID::reach, "Reach", 2, 6, 3));
    params.add(std::make_unique<BaseFloatParameter>(ID::likeness, "Likeness", 0.0f, 1.0f, 0.3f));
    params.add(std::make_unique<BaseFloatParameter>(ID::spread, "Coupling", 0.0f, 1.5f, 0.8f));
    params.add(std::make_unique<BaseFloatParameter>(ID::rest, "Rest s", 0.02f, 2.0f, 0.15f));

    params.add(std::make_unique<BaseChoiceParameter>(ID::pattern, "Base", patterns, P_ORBIT));
    params.add(std::make_unique<BaseFloatParameter>(ID::motion, "Motion", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::rate, "Rate", 0.15f, 3.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::swell, "Swell", 0.0f, 1.0f, 0.3f));

    params.add(std::make_unique<BaseFloatParameter>(ID::stretch, "Melt max", 0.0f, 1.0f, 0.4f));
    params.add(std::make_unique<BaseFloatParameter>(ID::grain, "Grain ms", 20.0f, 120.0f, 60.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::gspread, "Grain spread", 0.0f, 1.0f, 0.3f));
    params.add(std::make_unique<BaseFloatParameter>(ID::borrow, "Exch max", 0.0f, 1.0f, 0.6f));

    params.add(std::make_unique<BaseFloatParameter>(ID::pitch, "Pitch", -24.0f, 24.0f, 0.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::delay, "Delay", 0.0f, 1.0f, 0.4f));
    params.add(std::make_unique<BaseBoolParameter>(ID::sync, "Sync", false));
    params.add(std::make_unique<BaseFloatParameter>(ID::level, "Output", 0.0f, 2.0f, 1.0f));

    params.add(std::make_unique<BaseBoolParameter>(ID::autoon, "Auto", false));
    params.add(std::make_unique<BaseIntParameter>(ID::bars, "Phrase bars", 1, 16, 4));
    params.add(std::make_unique<BaseBoolParameter>(ID::hold, "Hold", false));
    params.add(std::make_unique<BaseIntParameter>(ID::seed, "Seed", 1, 9999, 1));

    params.add(std::make_unique<BaseChoiceParameter>(ID::clocksrc, "Clock",
                                                     StringArray{ "auto", "internal", "clock in", "midi" }, 0));
    params.add(std::make_unique<BaseChoiceParameter>(ID::clkrate, "MIDI clk",
                                                     StringArray{ "24 ppqn", "16ths", "8ths", "quarters" }, 0));
    params.add(std::make_unique<BaseFloatParameter>(ID::bpm, "Int BPM", 60.0f, 240.0f, 120.0f, 1.0f));
    params.add(std::make_unique<BaseBoolParameter>(ID::pan, "Pan", true));
    params.add(std::make_unique<BaseBoolParameter>(ID::follow, "Follow", false));

    // momentary soft buttons; the callbacks catch presses shorter than an audio block
    for (int i = 0; i < kTouchPads; ++i)
        params.add(std::make_unique<BaseBoolParameter>(String(ID::touch) + String(i + 1), i == 0 ? String("Touch") : "Touch " + String(i + 1), false,
                                                       [this, i](const String&, bool on) {
                                                           if (on) touchPad(i);
                                                       }));
    params.add(std::make_unique<BaseBoolParameter>(ID::next, "Next", false, [this](const String&, bool on) {
        if (on) nextPhrase();
    }));
    // Parameters added after 0.1 go here, at the end: the SSP stores MIDI mappings by parameter
    // position, so inserting one earlier moves every mapping after it onto the wrong parameter.
    params.add(std::make_unique<BaseBoolParameter>(ID::msync, "Host sync", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::tcircle, "Touch (alt)", false, [this](const String&, bool on) {
        if (on) circleRequest_.store(true);
    }));
    // MIDI notes (note input on in the MIDI settings): "play" = every note plays at the point
    // (velocity = loudness); "pitch" = the same, transposed by the note (C4 = as recorded)
    params.add(std::make_unique<BaseChoiceParameter>(ID::notes, "Notes", StringArray{ "play", "pitch" }, 0));
    // depth (0.4): how deep the swarm is (0 = flat), the attractor's depth, and the view angle
    // (the view only turns the picture, it does not change the sound)
    params.add(std::make_unique<BaseFloatParameter>(ID::depth, "Depth", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::attrz, "Point Z", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::view, "View", -180.0f, 180.0f, 0.0f, 1.0f));
    // 0.6 (the cloud): gravity of the play point, and how far the view looks down on the cloud
    params.add(std::make_unique<BaseFloatParameter>(ID::pull, "Pull", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::tilt, "Tilt", 0.0f, 60.0f, 22.0f, 1.0f));
    // 0.7: MYCEL's remaining controls
    params.add(std::make_unique<BaseChoiceParameter>(ID::mode, "Mode", StringArray{ "network", "point", "ring", "path" }, 0));
    params.add(std::make_unique<BaseFloatParameter>(ID::memory, "Memory", 0.0f, 1.0f, 0.4f));
    params.add(std::make_unique<BaseFloatParameter>(ID::explore, "Explore", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::chop, "Chop ms", 20.0f, 2000.0f, 2000.0f, 5.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::gate, "Gate dB", -60.0f, 0.0f, -33.0f, 1.0f));
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "Clock",    "Reset",   "Touch",  "Attract X", "Attract Y", "Motion",
                                        "Stretch", "Borrow",  "Hold",   "Next",      "Follow L",  "Follow R", "Stop",
                                        "Depth",    "Attract Z" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Mix L", "Mix R", "Hit", "Hit X", "Hit Y", "Energy", "Left zone", "Right zone" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    cpuMeter_.prepare(newSampleRate);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
    follower_.prepare(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));
}

// ---- from other threads ----

void PluginProcessor::touchPad(int pad) {
    if (pad >= 0 && pad < kTouchPads) padMask_.fetch_or(1u << pad, std::memory_order_release);
}

void PluginProcessor::midiNoteInput(unsigned note, unsigned velocity) {
    if (velocity == 0) return;
    const uint32_t w = noteWrite_.load(std::memory_order_relaxed);
    noteFifo_[w % kNoteFifo].store((note << 8) | (velocity & 0x7f), std::memory_order_relaxed);
    noteWrite_.store(w + 1, std::memory_order_release);
}

void PluginProcessor::onMidiClock(double) {
    midiClockTicks_.fetch_add(1, std::memory_order_relaxed);
    midiClockSeen_.fetch_add(1, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStart(double) {
    midiStart_.store(true, std::memory_order_relaxed);
}

// ---- packs ----

String PluginProcessor::packsRoot() {
    return "/media/BOOT/hypha/packs";
}

PluginProcessor::PackInfo PluginProcessor::packInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return info_;
}

void PluginProcessor::stop() {
    stopRequest_.store(true);
    params_.autoOn.setValueNotifyingHost(0.0f);
}

String PluginProcessor::samplesRoot() {
    return "/media/BOOT/samples";
}

PluginProcessor::MakeInfo PluginProcessor::makeInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return make_;
}

bool PluginProcessor::makePackAsync(const StringArray& files, int fragments) {
    if (files.isEmpty() || making_.exchange(true)) return false;
    if (maker_.joinable()) maker_.join();  // the previous one has finished (making_ was false)
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ true, 0.0f, "starting ..." };
    }
    maker_ = std::thread([this, files, fragments] { makePackJob(files, fragments); });
    return true;
}

// Pack name: the folder the files came from (or the first file's name), made unique in packsRoot().
static String packNameFor(const StringArray& files) {
    const File first(files[0]);
    bool sameFolder = true;
    for (const auto& f : files) sameFolder &= File(f).getParentDirectory() == first.getParentDirectory();
    String name = files.size() == 1 ? first.getFileNameWithoutExtension()
                  : sameFolder      ? first.getParentDirectory().getFileName()
                                    : first.getFileNameWithoutExtension() + " mix";
    name = name.retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.()").trim();
    if (name.isEmpty()) name = "pack";
    const File root(PluginProcessor::packsRoot());
    String unique = name;
    for (int k = 2; root.getChildFile(unique).exists(); ++k) unique = name + " " + String(k);
    return unique;
}

void PluginProcessor::makePackJob(StringArray files, int fragments) {
    const String name = packNameFor(files);
    const String dir = File(packsRoot()).getChildFile(name).getFullPathName();
    std::vector<std::string> paths;
    for (const auto& f : files) paths.push_back(f.toStdString());
    schwarm::MakeSettings set;
    set.fragments = fragments;
    set.name = name.toStdString();
    const auto r = schwarm::buildPack(paths, dir.toStdString(), set, [this](float p, const std::string& what) {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_.progress = p;
        make_.status = String(what);
    });
    String status;
    if (r.ok) {
        status << "made " << name << ": " << r.fragments << " fragments, " << String(r.seconds, 1) << " s from "
               << r.sources << (r.sources == 1 ? " file" : " files");
        if (!r.error.empty()) status << "  (" << String(r.error).trim().replaceCharacters("\n", ";") << ")";
    } else {
        status << "failed: " << String(r.error).trim().replaceCharacters("\n", ";");
    }
    fprintf(stderr, "hypha: %s\n", status.toRawUTF8());
    if (r.ok) loadPackJob(dir);  // load it straight away (this thread, like the loader would)
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ false, 1.0f, status };
    }
    making_.store(false);
}

void PluginProcessor::loadPackAsync(const String& folder) {
    std::lock_guard<std::mutex> guard(loaderMutex_);
    if (loader_.joinable()) loader_.join();  // one load at a time
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.loading = true;
        info_.status = folder.isEmpty() ? String() : "loading " + File(folder).getFileName() + " ...";
    }
    loader_ = std::thread([this, folder] { loadPackJob(folder); });
}

void PluginProcessor::loadPackJob(String folder) {
    std::unique_ptr<Pack> pack;
    std::string err;
    // patches saved while the packs lived in /media/BOOT/schwarm/packs
    const String oldRoot = "/media/BOOT/schwarm/packs/";
    if (folder.startsWith(oldRoot) && !File(folder).isDirectory())
        folder = packsRoot() + "/" + folder.substring(oldRoot.length());
    if (folder.isNotEmpty()) pack = loadPack(folder.toStdString(), err);

    PackInfo done;
    if (pack) {
        done.name = String(pack->name);
        done.path = String(pack->path);
        done.fragments = int(pack->fragments.size());
        done.seconds = float(pack->audio.size()) / pack->sampleRate;
    } else if (folder.isNotEmpty()) {
        done.path = folder;  // keep the path so a preset still points at it
        done.name = File(folder).getFileName();
        done.status = String(err);
    }

    // free packs the audio thread has handed back, then publish (nullptr clears the pack)
    for (auto& slot : retired_) delete slot.exchange(nullptr, std::memory_order_acq_rel);
    Pack* publish = pack ? pack.release() : new Pack();  // an empty pack = silence
    delete pendingPack_.exchange(publish, std::memory_order_acq_rel);

    fprintf(stderr, "hypha: loaded '%s': %d fragments, %.1f s%s%s\n", folder.toRawUTF8(), done.fragments,
            done.seconds, done.status.isEmpty() ? "" : ", error: ", done.status.toRawUTF8());
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_ = done;
    }
    if (stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
}

void PluginProcessor::applyPendingPack() {
    Pack* p = pendingPack_.exchange(nullptr, std::memory_order_acq_rel);
    if (!p) return;
    engine_.setPack(p->fragments.empty() ? nullptr : p);  // the engine stops reading the old pack here
    engineFragments_.store(int(p->fragments.size()), std::memory_order_relaxed);
    Pack* old = activePack_;
    activePack_ = p;
    if (!old) return;
    for (auto& slot : retired_) {  // never free on the audio thread
        Pack* expected = nullptr;
        if (slot.compare_exchange_strong(expected, old, std::memory_order_acq_rel)) return;
    }
    // all slots full (several loads while audio stalled): leak rather than block
}

// ---- state ----

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute(kPackTag, packInfo().path);
    xml->setAttribute(kPhraseTag, int(phraseIndexUi_.load()));
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    restoreCount_.store(uint32_t(std::max(1, xml->getIntAttribute(kPhraseTag, 1))));
    loadPackAsync(xml->getStringAttribute(kPackTag));
}

String PluginProcessor::midiInNameFor(const String& id) {
    for (const auto& d : MidiInput::getAvailableDevices())
        if (d.identifier == id) return d.name;
    return {};
}

String PluginProcessor::midiInIdFor(const String& name) {
    for (const auto& d : MidiInput::getAvailableDevices())
        if (d.name == name) return d.identifier;
    return {};
}

void PluginProcessor::midiToXml(XmlElement* xml) {
    BaseProcessor::midiToXml(xml);
    const String name = midiInNameFor(String(getMidiInId()));
    xml->setAttribute(kMidiInNameTag, name.isNotEmpty() ? name : midiInName_);
}

void PluginProcessor::midiFromXml(XmlElement* xml) {
    const String id = xml->getStringAttribute(kMidiInTag);
    midiInName_ = xml->getStringAttribute(kMidiInNameTag);
    if (id.isNotEmpty() && midiInName_.isNotEmpty() && midiInNameFor(id) != midiInName_) {
        const String now = midiInIdFor(midiInName_);
        if (now.isNotEmpty()) xml->setAttribute(kMidiInTag, now);
    }
    BaseProcessor::midiFromXml(xml);
}

// every 2 s: if the MIDI input's id has gone (USB re-enumerated), reconnect by name
void PluginProcessor::writeDebugState() {
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    const auto info = packInfo();
    t << "pack " << info.path << "  fragments " << info.fragments << "  status '" << info.status << "'\n";
    t << "audio blocks " << int(audioBlocks()) << "\n";
    t << "clock source " << int(activeClock()) << " (0 auto 1 internal 2 clock in 3 midi)  clock bpm " << clockBpmUi_.load()
      << "  phrase step " << stepUi_.load() << "\n";
    t << "hold gate " << int(holdGateUi_.load()) << "  follow active " << int(followUi_.load()) << "\n";
    t << "screen: cloud drawn by " << (drawGpu_.load() ? "GPU" : "CPU") << ", built in " << String(drawMs_.load(), 2)
      << " ms (about 20 times a second)\n";
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(i)) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(i)) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiInName_ << ")  channel " << midiChannel()
      << "  clock input " << int(midiClockInput()) << "  transport input " << int(midiTransportInput())
      << "  clock ticks received " << int(midiClockSeen_.exchange(0)) << "  Clock setting "
      << int(val(params_.clockSrc) + 0.5f) << "\n";
    t << "\nsince last dump:\n";
    static const char* kinds[] = { "clock", "reset", "touch", "next", "follow", "stop", "play" };
    for (int k = 0; k < 7; ++k) t << "  " << kinds[k] << " events " << int(eventCount_[size_t(k)].exchange(0)) << "\n";
    t << "  touches from pads " << int(padEvents_.exchange(0)) << ", midi notes " << int(noteEvents_.exchange(0))
      << ", touch input " << int(touchInEvents_.exchange(0)) << "\n";
    t << "  hits direct " << int(directHits_.exchange(0)) << ", by chains " << int(chainHits_.exchange(0)) << "\n  hits per fragment:";
    for (int i = 0; i < schwarm::kMaxFragments; ++i) {
        const uint32_t c = fragHits_[size_t(i)].exchange(0);
        if (c) t << " " << i << ":" << int(c);
    }
    schwarm::Snapshot s;
    uiSnapshot(s);
    t << "\n\nengine: n " << s.n << "  state " << schwarm::stateName(schwarm::State(s.state)) << "  energy " << s.energy
      << "  voices " << s.activeVoices << "  auto " << int(s.autoOn) << "  hold " << int(s.hold) << "  phrase #"
      << int(s.phraseIndex) << " step " << s.phraseStep << "  pattern " << schwarm::patternName(s.pattern) << "\n";
    t << "\nparameters:\n";
    for (auto* p : getParameters())
        if (auto* rp = dynamic_cast<RangedAudioParameter*>(p))
            t << "  " << rp->getParameterID() << " = " << rp->getCurrentValueAsText() << "\n";
    File("/tmp/hypha-state.txt").replaceWithText(t);
}

void PluginProcessor::writeRecording() {
    File f("/tmp/hypha-rec.wav");
    f.deleteFile();
    std::unique_ptr<FileOutputStream> out(f.createOutputStream());
    if (!out) return;
    const int frames = int(rec_.size() / 2), sr = int(sampleRate_ + 0.5f);
    auto u32 = [&](uint32_t v) { out->writeInt(int(v)); };
    auto u16 = [&](uint16_t v) { out->writeShort(short(v)); };
    out->write("RIFF", 4);
    u32(uint32_t(36 + frames * 8));
    out->write("WAVEfmt ", 8);
    u32(16);
    u16(3);
    u16(2);
    u32(uint32_t(sr));
    u32(uint32_t(sr * 8));
    u16(8);
    u16(32);
    out->write("data", 4);
    u32(uint32_t(frames * 8));
    out->write(rec_.data(), rec_.size() * sizeof(float));
}

// Touch 1-6 and Next are triggers: they act when switched on. Switch them back off shortly after,
// so a press whose release never arrives (or a MIDI mapping that only sends "on") cannot leave
// them stuck, and the next "on" always counts.
void PluginProcessor::releaseTriggers() {
    auto release = [](RangedAudioParameter* p) {
        if (p && p->getValue() > 0.5f) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(0.0f);
            p->endChangeGesture();
        }
    };
    for (auto* p : params_.touch) release(p);
    release(&params_.next);
    release(&params_.tcircle);
}

void PluginProcessor::housekeeping() {
    noGl_.store(File("/tmp/hypha-nogl").exists(), std::memory_order_relaxed);
    if (File("/tmp/hypha-debug").exists()) writeDebugState();
    if (recState_.load() == 0 && File("/tmp/hypha-rec").exists()) {
        File("/tmp/hypha-rec").deleteFile();
        recPos_ = 0;
        recState_.store(1);
    } else if (recState_.load() == 2) {
        writeRecording();
        recState_.store(0);
    }
    const String id(getMidiInId());
    if (id.isEmpty()) return;
    const String name = midiInNameFor(id);
    if (name.isNotEmpty()) {
        midiInName_ = name;
        return;
    }
    if (midiInName_.isEmpty()) return;
    const String now = midiInIdFor(midiInName_);
    if (now.isNotEmpty() && now != id) setMidiInDevice(now.toStdString());
}

// ---- UI ----

void PluginProcessor::uiSnapshot(Snapshot& s) {
    const SpinLock::ScopedLockType sl(snapLock_);
    s = snap_;
}

// ---- audio ----

void PluginProcessor::applyParams(float motionCv, float stretchCv, float borrowCv, float ax, float ay, bool holdGate,
                                  bool muted) {
    auto& p = engine_.params;
    p.attrX = ax;
    p.attrY = ay;
    p.radius = val(params_.radius);
    p.velocity = val(params_.velocity);
    p.reach = int(val(params_.reach) + 0.5f);
    p.likeness = val(params_.likeness);
    p.spread = val(params_.spread);
    p.rest = val(params_.rest);
    p.pattern = int(val(params_.pattern) + 0.5f);
    p.motion = jlimit(0.0f, 1.0f, val(params_.motion) + motionCv);
    p.rate = val(params_.rate);
    p.swell = val(params_.swell);
    p.stretch = jlimit(0.0f, 1.0f, val(params_.stretch) + stretchCv);
    p.grainMs = val(params_.grain);
    p.grainSpread = val(params_.gspread);
    p.borrow = jlimit(0.0f, 1.0f, val(params_.borrow) + borrowCv);
    p.pitch = val(params_.pitch);
    p.delay = val(params_.delay);
    p.sync = val(params_.sync) > 0.5f;
    p.level = val(params_.level);
    p.autoOn = val(params_.autoOn) > 0.5f;
    p.phraseBars = int(val(params_.bars) + 0.5f);
    p.hold = val(params_.hold) > 0.5f || holdGate;
    p.pan = val(params_.pan) > 0.5f;
    p.motionSync = val(params_.msync) > 0.5f;
    p.depth = jlimit(0.0f, 1.0f, val(params_.depth) + depthCv_);
    p.attrZ = jlimit(0.0f, 1.0f, val(params_.attrZ) + attrZCv_ * 0.5f);
    p.pull = val(*params_.pull);
    p.mode = jlimit(0, 3, int(val(*params_.mode) + 0.5f));
    p.memory = val(*params_.memory);
    p.explore = val(*params_.explore);
    p.chopMs = val(*params_.chop);
    follower_.setGate(val(*params_.gate));
    p.mute = muted;
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    applyPendingPack();

    // seed changes restart the phrase sequence; a restored preset replays its phrases
    const uint32_t seed = uint32_t(val(params_.seed) + 0.5f);
    const uint32_t restore = restoreCount_.exchange(0);
    if (restore) {
        engine_.restoreAuto(seed, restore);
        lastSeed_ = seed;
    } else if (seed != lastSeed_) {
        engine_.restoreAuto(seed, 1);
        lastSeed_ = seed;
    }
    if (nextRequest_.exchange(false)) engine_.nextPhrase();
    if (stopRequest_.exchange(false)) engine_.stop();

    const int sz = std::min(buffer.getNumSamples(), kMaxBlock);
    events_.clear();
    auto addEvent = [this](int offset, BlockEvent::Kind kind, float a = 0, float b = 0, float c = 0) {
        if (int(events_.size()) < kMaxEvents) events_.push_back(BlockEvent{ offset, kind, a, b, c });
    };

    // CV, read once per block
    auto cv = [&](int ch) { return isInputEnabled(ch) ? buffer.getSample(ch, 0) : 0.0f; };
    const float cvX = cv(I_ATTR_X), cvY = cv(I_ATTR_Y);
    const float ax = jlimit(0.0f, 1.0f, val(params_.attrX) + cvX * 0.5f);
    const float ay = jlimit(0.0f, 1.0f, val(params_.attrY) + cvY * 0.5f);
    const bool holdGate = isInputEnabled(I_HOLD) && buffer.getSample(I_HOLD, 0) > kTrigThreshold;
    const bool follow = val(params_.follow) > 0.5f && isInputEnabled(I_FOLLOW_L);
    const float vel = val(params_.velocity);

    // MIDI start, clock, notes; soft-button pads (all at the start of the block)
    if (midiStart_.exchange(false)) {
        addEvent(0, BlockEvent::RESET);
        midiTickCount_ = 0;
        subStepsLeft_ = 0;
    }
    const int rate = jlimit(0, 3, int(val(params_.clkRate) + 0.5f));
    int midiSteps = 0;
    const int ticks = midiClockTicks_.exchange(0);
    if (ticks > 0) {
        samplesSinceMidiClock_ = 0;
        if (samplesSinceTick_ < int(sampleRate_ * 4.0f)) tickInterval_ = samplesSinceTick_ / ticks;
        samplesSinceTick_ = 0;
    }
    samplesSinceTick_ = std::min(samplesSinceTick_ + sz, 1 << 30);
    for (int t = 0; t < ticks; ++t) {
        if (rate == 0) {
            if (midiTickCount_++ % kMidiTicksPerStep == 0) ++midiSteps;
        } else {
            ++midiSteps;
            const int per = rate == 1 ? 1 : rate == 2 ? 2 : 4;
            subStepsLeft_ = per - 1;  // a late pulse drops what was left of the last one
            subStepLen_ = tickInterval_ > 0 ? double(tickInterval_) / per : 0.0;
            subStepIn_ = subStepLen_;
        }
    }
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * (rate >= 2 ? 1.6f : 0.6f));
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);
    {
        static const float pulsesPerQuarter[] = { 24.0f, 4.0f, 2.0f, 1.0f };
        uiMidiBpm_.store(midiClockRunning && tickInterval_ > 0
                             ? 60.0f * sampleRate_ / (float(tickInterval_) * pulsesPerQuarter[rate])
                             : 0.0f,
                         std::memory_order_relaxed);
    }

    const uint32_t w = noteWrite_.load(std::memory_order_acquire);
    if (w - noteRead_ > uint32_t(kNoteFifo)) noteRead_ = w - kNoteFifo;
    for (; noteRead_ != w; ++noteRead_) {
        const uint32_t v = noteFifo_[noteRead_ % kNoteFifo].load(std::memory_order_relaxed);
        const int note = int(v >> 8);
        const float velocity = float(v & 0x7f) / 127.0f;
        // at the play point; in pitch mode transposed (C4 = as recorded)
        addEvent(0, BlockEvent::CIRCLE, velocity, val(params_.notes) > 0.5f ? float(note - 60) : 0.0f);
        noteEvents_.fetch_add(1, std::memory_order_relaxed);
    }
    if (circleRequest_.exchange(false)) addEvent(0, BlockEvent::CIRCLE, vel);
    const uint32_t pads = padMask_.exchange(0, std::memory_order_acquire);
    for (int i = 0; i < kTouchPads; ++i)
        if (pads & (1u << i)) {
            addEvent(0, BlockEvent::CIRCLE, vel);
            padEvents_.fetch_add(1, std::memory_order_relaxed);
        }

    int clock = jlimit(0, 3, int(val(params_.clockSrc) + 0.5f));
    if (clock == CLK_AUTO) clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);
    if (clock == CLK_MIDI)
        for (int i = 0; i < midiSteps; ++i) addEvent(0, BlockEvent::CLOCK);
    const double stepsPerSample = val(params_.bpm) * 4.0 / 60.0 / sampleRate_;

    // scan every input sample before anything is written to the shared buffer
    for (int s = 0; s < sz; ++s) {
        if (clock == CLK_MIDI) {
            if (subStepsLeft_ > 0 && subStepLen_ > 0.0 && (subStepIn_ -= 1.0) <= 0.0) {
                addEvent(s, BlockEvent::CLOCK);  // the 16ths inside an 8th / quarter pulse
                --subStepsLeft_;
                subStepIn_ += subStepLen_;
            }
        } else if (clock == CLK_INPUT) {
            if (edge(buffer.getSample(I_CLOCK, s), clockHigh_)) addEvent(s, BlockEvent::CLOCK);
        } else if (clock == CLK_INTERNAL) {
            internalPhase_ += stepsPerSample;
            if (internalPhase_ >= 1.0) {
                internalPhase_ -= 1.0;
                addEvent(s, BlockEvent::CLOCK);
            }
        }
        if (isInputEnabled(I_RESET) && edge(buffer.getSample(I_RESET, s), resetHigh_)) {
            addEvent(s, BlockEvent::RESET);
            internalPhase_ = 1.0;
        }
        if (isInputEnabled(I_TOUCH)) {
            const float v = buffer.getSample(I_TOUCH, s);
            if (edge(v, touchHigh_)) {
                addEvent(s, BlockEvent::CIRCLE, jlimit(0.3f, 1.0f, v));
                touchInEvents_.fetch_add(1, std::memory_order_relaxed);
            }
        }
        if (isInputEnabled(I_NEXT) && edge(buffer.getSample(I_NEXT, s), nextHigh_)) addEvent(s, BlockEvent::NEXT);
        if (isInputEnabled(I_STOP) && edge(buffer.getSample(I_STOP, s), stopHigh_)) addEvent(s, BlockEvent::STOP);
        if (follow) {
            const float l = buffer.getSample(I_FOLLOW_L, s);
            const float r = isInputEnabled(I_FOLLOW_R) ? buffer.getSample(I_FOLLOW_R, s) : l;
            if (follower_.process(l, r))
                addEvent(s, BlockEvent::FOLLOW, follower_.brightness(), follower_.level(), 0.0f);
        }
    }

    // FOLLOW steers the attractor by brightness (x) and level (y); CV still offsets it
    float fx = ax, fy = ay;
    if (follow) {
        fx = jlimit(0.0f, 1.0f, follower_.brightness() + cvX * 0.5f);
        fy = jlimit(0.0f, 1.0f, follower_.level() + cvY * 0.5f);
    }
    if (!isInputEnabled(I_STOP)) stopHigh_ = false;
    depthCv_ = cv(I_DEPTH);
    attrZCv_ = cv(I_ATTR_Z);
    applyParams(cv(I_MOTION), cv(I_STRETCH), cv(I_BORROW), fx, fy, holdGate, stopHigh_);

    // render in segments between events (events_ is in time order)
    const uint64_t blockStart = engine_.now();
    int pos = 0;
    for (const auto& e : events_) {
        if (e.offset > pos) {
            engine_.process(outL_.data() + pos, outR_.data() + pos, e.offset - pos);
            pos = e.offset;
        }
        eventCount_[size_t(e.kind)].fetch_add(1, std::memory_order_relaxed);
        switch (e.kind) {
            case BlockEvent::CLOCK: engine_.clockStep(); break;
            case BlockEvent::RESET: engine_.reset(); break;
            case BlockEvent::TOUCH: engine_.touch(e.a, e.b, e.c); break;
            case BlockEvent::NEXT: engine_.nextPhrase(); break;
            case BlockEvent::FOLLOW: engine_.touch(e.a, e.b, jlimit(0.3f, 1.0f, e.b + 0.3f)); break;
            case BlockEvent::STOP: engine_.stop(); break;
            case BlockEvent::CIRCLE: engine_.touchPoint(e.a, e.b); break;
        }
    }
    if (pos < sz) engine_.process(outL_.data() + pos, outR_.data() + pos, sz - pos);

    // outputs
    const float energy = engine_.energy();
    int h = 0;
    const int nh = engine_.hitCount();
    for (int s = 0; s < sz; ++s) {
        while (h < nh && int(engine_.hit(h).time - blockStart) <= s) {
            const auto& hit = engine_.hit(h++);
            if (hit.frag >= 0 && hit.frag < schwarm::kMaxFragments) fragHits_[size_t(hit.frag)].fetch_add(1, std::memory_order_relaxed);
            (hit.hops > 0 ? chainHits_ : directHits_).fetch_add(1, std::memory_order_relaxed);
            hitTrig_ = trigLength_;
            hitX_ = hit.x;
            hitY_ = hit.y;
            if (hit.x < 1.0f / 3.0f) leftTrig_ = trigLength_;
            if (hit.x > 2.0f / 3.0f) rightTrig_ = trigLength_;
        }
        buffer.setSample(O_MIX_L, s, outL_[s]);
        buffer.setSample(O_MIX_R, s, outR_[s]);
        buffer.setSample(O_HIT, s, hitTrig_ > 0 ? 1.0f : 0.0f);
        buffer.setSample(O_HIT_X, s, hitX_);
        buffer.setSample(O_HIT_Y, s, hitY_);
        buffer.setSample(O_ENERGY, s, energy);
        buffer.setSample(O_LEFT, s, leftTrig_ > 0 ? 1.0f : 0.0f);
        buffer.setSample(O_RIGHT, s, rightTrig_ > 0 ? 1.0f : 0.0f);
        if (hitTrig_ > 0) --hitTrig_;
        if (leftTrig_ > 0) --leftTrig_;
        if (rightTrig_ > 0) --rightTrig_;
    }
    for (int s = sz; s < buffer.getNumSamples(); ++s)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < O_MAX; ++o) buffer.setSample(o, s, 0.0f);
    engine_.clearHits();

    if (recState_.load(std::memory_order_acquire) == 1) {
        const int n = std::min(sz, int(rec_.size() / 2) - recPos_);
        for (int s = 0; s < n; ++s) {
            rec_[size_t(2 * (recPos_ + s))] = outL_[size_t(s)];
            rec_[size_t(2 * (recPos_ + s) + 1)] = outR_[size_t(s)];
        }
        recPos_ += n;
        if (recPos_ >= int(rec_.size() / 2)) recState_.store(2, std::memory_order_release);
    }
    holdGateUi_.store(holdGate, std::memory_order_relaxed);
    followUi_.store(follow, std::memory_order_relaxed);
    clockBpmUi_.store(engine_.clockBpm(), std::memory_order_relaxed);
    stepUi_.store(engine_.phraseStep(), std::memory_order_relaxed);

    phraseIndexUi_.store(engine_.phraseIndex(), std::memory_order_relaxed);
    const SpinLock::ScopedTryLockType tl(snapLock_);  // skip a frame rather than wait for the UI
    if (tl.isLocked()) engine_.snapshot(snap_);
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
