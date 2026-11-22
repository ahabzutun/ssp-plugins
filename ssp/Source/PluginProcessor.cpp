#include "PluginProcessor.h"

#include "kette/KitMaker.h"

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "kette/Preset.h"
#include "ssp/EditorHost.h"

using namespace kette;

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range
constexpr float kTrigHysteresis = 0.1f;  // falls below 0.1 to re-arm
constexpr int kMidiTicksPerStep = 6;     // 24 PPQN clock, 16th-note steps
// default MIDI notes per box, General MIDI drums as the kit maker lays them out:
// kick, side stick, snare, clap, electric snare (perc), low tom, closed hat, open hat
constexpr int kDefaultNotes[8] = { 36, 37, 38, 39, 40, 41, 42, 46 };
const int kLockChoices[] = { 0, 1, 2, 4, 8 };

// The example graph from the design spec, until there is an editor for graphs.
const char* kDefaultGraph = R"(
seeds 1 x.......x.......
wire 1 3 80 2 90
wire 1 2 60 4 100
wire 3 4 30 1 80
wire 2 5 40 3 80
wire 5 1 25 2 80
)";

const char* kGraphTag = "KETTE_GRAPH";
const char* kKitTag = "KETTE_KIT";
const char* kMidiInTag = "MIDI_IN";            // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";   // added by Kette

bool edge(float v, bool& high) {
    if (!high && v > kTrigThreshold) {
        high = true;
        return true;
    }
    if (high && v < kTrigHysteresis) high = false;
    return false;
}

String boxParamId(const char* base, int box) {
    return String(base) + String(box + 1);
}

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    Globals unused;
    parsePreset(kDefaultGraph, engine_.graph, unused);
    uiGraph_ = engine_.graph;
    info_.name = "test sounds";
    init();
    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (++tick % 20 == 0 && !quit_.load()) housekeeping();
        }
    });
    StateLink::Hooks hooks;
    hooks.current = [this] {
        const String path = kitInfo().path;
        return path.isEmpty() ? String() : File(path).getFileName();
    };
    hooks.load = [this](const String& name) { return loadKitByName(name); };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    hooks.skip = { "hit" };  // the box buttons are momentary: not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("surge", std::move(hooks));
}

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;  // going away
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

// A kit folder by name, directly in kitsRoot(); "" = test sounds. False when there is no such kit.
bool PluginProcessor::loadKitByName(const String& name) {
    if (name.isEmpty()) {
        loadKitAsync({});
        return true;
    }
    const File root(kitsRoot()), dir = root.getChildFile(name);
    if (!dir.isDirectory() || dir.getParentDirectory() != root) {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.status = "kit not found: " + name;
        return false;
    }
    loadKitAsync(dir.getFullPathName());
    return true;
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();  // no more loads from the Pi; destroyed after the loaders are joined
    quit_.store(true);
    if (house_.joinable()) house_.join();
    if (maker_.joinable()) maker_.join();
    if (loader_.joinable()) loader_.join();
    // audio has stopped by now: free whatever is still in the hand-over chain
    delete pendingKit_.exchange(nullptr);
    for (auto& slot : retired_) delete slot.exchange(nullptr);
    delete activeKit_;
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : density(*apvt.getParameter(ID::density)),
      chaos(*apvt.getParameter(ID::chaos)),
      lock(*apvt.getParameter(ID::lock)),
      seed(*apvt.getParameter(ID::seed)),
      clockSrc(*apvt.getParameter(ID::clocksrc)),
      bpm(*apvt.getParameter(ID::bpm)),
      level(*apvt.getParameter(ID::level)) {
    for (int b = 0; b < kBoxes; ++b) {
        note[b] = apvt.getParameter(boxParamId(ID::note, b));
        hit[b] = apvt.getParameter(boxParamId(ID::hit, b));
    }
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::density, "Density", 0.0f, 2.0f, 1.0f));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::chaos, "Chaos", 0.0f, 1.0f, 0.0f));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::lock, "Lock",
                                                          StringArray{ "off", "1 bar", "2 bars", "4 bars", "8 bars" }, 3));
    params.add(std::make_unique<ssp::BaseIntParameter>(ID::seed, "Seed", 1, 9999, 1));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::clocksrc, "Clock",
                                                          StringArray{ "auto", "internal", "clock in", "midi" }, 0));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::bpm, "Int BPM", 60.0f, 240.0f, 170.0f, 1.0f));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::level, "Level", 0.0f, 2.0f, 1.0f));
    for (int b = 0; b < kBoxes; ++b)
        params.add(std::make_unique<ssp::BaseIntParameter>(boxParamId(ID::note, b), "Note " + String(b + 1), 0, 127,
                                                           kDefaultNotes[b]));
    // momentary soft buttons; the callback catches presses shorter than an audio block
    for (int b = 0; b < kBoxes; ++b)
        params.add(std::make_unique<ssp::BaseBoolParameter>(boxParamId(ID::hit, b), "Hit " + String(b + 1), false,
                                                            [this, b](const String&, bool on) {
                                                                if (on) hitBox(b);
                                                            }));
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    if (i == I_CLOCK) return "Clock";
    if (i == I_RESET) return "Reset";
    if (i >= I_FIRE_1 && i <= I_FIRE_8) return "Fire " + String(i - I_FIRE_1 + 1);
    if (i == I_DENSITY) return "Density";
    if (i == I_CHAOS) return "Chaos";
    return "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    if (i == O_MIX_L) return "Mix L";
    if (i == O_MIX_R) return "Mix R";
    if (i >= O_TRIG_1 && i <= O_TRIG_8) return "Trig " + String(i - O_TRIG_1 + 1);
    return "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    sampleRate_ = float(newSampleRate);
    player_.setSampleRate(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));
}

// ---- fires from other threads ----

void PluginProcessor::hitBox(int box) {
    if (box < 0 || box >= kBoxes) return;
    fireVel_[box].store(127, std::memory_order_relaxed);
    fireMask_.fetch_or(1u << box, std::memory_order_release);
}

void PluginProcessor::midiNoteInput(unsigned note, unsigned velocity) {
    if (velocity == 0) return;
    for (int b = 0; b < kBoxes; ++b) {
        if (unsigned(normValue(*params_.note[b]) + 0.5f) != note) continue;
        fireVel_[b].store(velocity, std::memory_order_relaxed);
        fireMask_.fetch_or(1u << b, std::memory_order_release);
    }
}

void PluginProcessor::onMidiClock(double) {
    midiClockTicks_.fetch_add(1, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStart(double) {
    midiStart_.store(true, std::memory_order_relaxed);
}

// ---- kits ----

String PluginProcessor::kitsRoot() {
    return "/media/BOOT/surge/kits";
}

String PluginProcessor::samplesRoot() {
    return "/media/BOOT/samples";
}

PluginProcessor::MakeInfo PluginProcessor::makeInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return make_;
}

bool PluginProcessor::makeKitAsync(const StringArray& files) {
    if (files.isEmpty() || making_.exchange(true)) return false;
    if (maker_.joinable()) maker_.join();  // the previous one has finished (making_ was false)
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ true, 0.0f, "starting ..." };
    }
    maker_ = std::thread([this, files] { makeKitJob(files); });
    return true;
}

// Kit name: the folder the files came from (or the first file's name), made unique in kitsRoot().
static String kitNameFor(const StringArray& files) {
    const File first(files[0]);
    bool sameFolder = true;
    for (const auto& f : files) sameFolder &= File(f).getParentDirectory() == first.getParentDirectory();
    String name = files.size() == 1 ? first.getFileNameWithoutExtension()
                  : sameFolder      ? first.getParentDirectory().getFileName()
                                    : first.getFileNameWithoutExtension() + " mix";
    name = name.retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.()").trim();
    if (name.isEmpty()) name = "kit";
    const File root(PluginProcessor::kitsRoot());
    String unique = name;
    for (int k = 2; root.getChildFile(unique).exists(); ++k) unique = name + " " + String(k);
    return unique;
}

void PluginProcessor::makeKitJob(StringArray files) {
    const String name = kitNameFor(files);
    const String dir = File(kitsRoot()).getChildFile(name).getFullPathName();
    std::vector<std::string> paths;
    for (const auto& f : files) paths.push_back(f.toStdString());
    const auto r = kette::buildKit(paths, dir.toStdString(), [this](float p, const std::string& what) {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_.progress = p;
        make_.status = String(what);
    });
    String status;
    if (r.ok) {
        status << "made " << name << ": " << r.hits << (r.hits == 1 ? " hit" : " hits");
        if (r.candidates > r.hits) status << " chosen from " << r.candidates;
        if (!r.error.empty()) status << "  (" << String(r.error).trim().replaceCharacters("\n", ";") << ")";
    } else {
        status << "failed: " << String(r.error).trim().replaceCharacters("\n", ";");
    }
    fprintf(stderr, "surge: %s\n", status.toRawUTF8());
    if (r.ok) loadKitJob(dir);  // load it straight away, on this thread (like the loader would)
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ false, 1.0f, status };
    }
    making_.store(false);
}

PluginProcessor::KitInfo PluginProcessor::kitInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return info_;
}

void PluginProcessor::loadKitAsync(const String& folder) {
    std::lock_guard<std::mutex> guard(loaderMutex_);
    if (loader_.joinable()) loader_.join();  // one load at a time; loads take well under a second
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.loading = true;
        info_.status = folder.isEmpty() ? String() : "loading " + File(folder).getFileName() + " ...";
    }
    loader_ = std::thread([this, folder] { loadKitJob(folder); });
}

void PluginProcessor::loadKitJob(String folder) {
    std::unique_ptr<Kit> kit;
    std::string log;
    if (folder.isEmpty()) {
        kit = std::make_unique<Kit>();  // no samples: every box uses its test sound
        kit->name = "test sounds";
    } else {
        std::vector<std::string> names;
        for (const auto& f : File(folder).findChildFiles(File::findFiles, false, "*"))
            names.push_back(f.getFileName().toStdString());
        kit = loadKit(folder.toStdString(), names, log);
        if (!File(folder).isDirectory()) log = "folder not found\n";
    }

    KitInfo done;
    done.name = String(kit->name);
    done.path = String(kit->path);
    for (int b = 0; b < kBoxes; ++b)
        done.sampleNames[b] = kit->samples[b].empty() ? String("-") : String(kit->samples[b].name);
    done.status = String(log).trim();
    done.loading = false;

    // free kits the audio thread has handed back, then publish the new one
    for (auto& slot : retired_) delete slot.exchange(nullptr, std::memory_order_acq_rel);
    delete pendingKit_.exchange(kit.release(), std::memory_order_acq_rel);  // one audio never picked up

    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_ = done;
    }
    if (stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
}

void PluginProcessor::applyPendingKit() {
    Kit* k = pendingKit_.exchange(nullptr, std::memory_order_acq_rel);
    if (!k) return;
    player_.setKit(k);  // stops voices that point into the old kit
    Kit* old = activeKit_;
    activeKit_ = k;
    if (!old) return;
    // never free on the audio thread: park the old kit for the worker
    for (auto& slot : retired_) {
        Kit* expected = nullptr;
        if (slot.compare_exchange_strong(expected, old, std::memory_order_acq_rel)) return;
    }
    // all slots full (needs several loads while audio was stalled): leak rather than block
}

// ---- state: parameters are saved by the base class; graph as preset text, kit as folder ----

Graph PluginProcessor::graph() {
    std::lock_guard<std::mutex> l(uiGraphMutex_);
    return uiGraph_;
}

void PluginProcessor::setGraph(const Graph& g) {
    {
        std::lock_guard<std::mutex> l(uiGraphMutex_);
        uiGraph_ = g;
    }
    const SpinLock::ScopedLockType sl(graphLock_);  // the audio thread only try-locks this
    pendingGraph_ = g;
    graphPending_ = true;
}

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute(kGraphTag, String(writePreset(graph(), Globals{})));
    xml->setAttribute(kKitTag, kitInfo().path);
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    if (xml->hasAttribute(kGraphTag)) {
        Graph g;
        Globals unused;
        if (parsePreset(xml->getStringAttribute(kGraphTag).toStdString(), g, unused).line == 0) setGraph(g);
    }
    loadKitAsync(xml->getStringAttribute(kKitTag));
}

// ---- MIDI input by name ----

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
    // the saved id may now belong to nothing (or to another device): look the name up instead
    if (id.isNotEmpty() && midiInName_.isNotEmpty() && midiInNameFor(id) != midiInName_) {
        const String now = midiInIdFor(midiInName_);
        if (now.isNotEmpty()) xml->setAttribute(kMidiInTag, now);
    }
    BaseProcessor::midiFromXml(xml);
}

// Every 2 s on the message thread: remember the name of the connected device, and if its id
// has gone (USB re-enumerated), reconnect to the device with that name under its new id.
void PluginProcessor::housekeeping() {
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

void PluginProcessor::applyPendingGraph() {
    const SpinLock::ScopedTryLockType tl(graphLock_);  // never blocks the audio thread
    if (tl.isLocked() && graphPending_) {
        engine_.graph = pendingGraph_;
        graphPending_ = false;
    }
}

// ---- audio ----

void PluginProcessor::doStep(float densityCv, float chaosCv) {
    engine_.globals.density = std::clamp(normValue(params_.density) + densityCv, 0.0f, 2.0f);
    engine_.globals.chaos = std::clamp(normValue(params_.chaos) + chaosCv, 0.0f, 1.0f);
    const int lockIdx = std::clamp(int(normValue(params_.lock) + 0.5f), 0, 4);
    engine_.globals.lockBars = kLockChoices[lockIdx];
    engine_.globals.masterSeed = uint32_t(normValue(params_.seed) + 0.5f);

    if (resetArmed_) {
        engine_.reset();
        resetArmed_ = false;
    }

    Hit hits[kBoxes];
    const int n = engine_.step(hits);
    for (int i = 0; i < n; ++i) {
        const int b = hits[i].box;
        player_.trigger(b, hits[i].velocity);
        trigLeft_[b] = trigLength_;
        hitCount_[b].fetch_add(1, std::memory_order_relaxed);
    }
    uiStep_.store(engine_.stepInBar(), std::memory_order_relaxed);
    uiBar_.store(engine_.bar(), std::memory_order_relaxed);
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    BaseProcessor::processBlock(buffer, midiMessages);
    applyPendingGraph();
    applyPendingKit();

    const int sz = buffer.getNumSamples();

    // MIDI start, MIDI notes, soft buttons and clock ticks collected since the last block
    if (midiStart_.exchange(false)) {
        resetArmed_ = true;
        midiTickCount_ = 0;
    }
    const uint32_t fireMask = fireMask_.exchange(0, std::memory_order_acquire);
    for (int b = 0; b < kBoxes; ++b)
        if (fireMask & (1u << b)) engine_.fire(b, fireVel_[b].load(std::memory_order_relaxed) / 127.0f);

    int midiSteps = 0;
    const int ticks = midiClockTicks_.exchange(0);
    if (ticks > 0) samplesSinceMidiClock_ = 0;
    for (int t = 0; t < ticks; ++t)
        if (midiTickCount_++ % kMidiTicksPerStep == 0) ++midiSteps;
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * 0.5f);
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);

    // pick the clock: a fixed choice, or auto = clock input if patched, else MIDI if running, else internal
    int clock = std::clamp(int(normValue(params_.clockSrc) + 0.5f), 0, 3);
    if (clock == CLK_AUTO) clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);

    const double stepsPerSample = normValue(params_.bpm) * 4.0 / 60.0 / sampleRate_;
    const float level = normValue(params_.level);

    for (int s = 0; s < sz; ++s) {
        // read every input for this sample before any output is written
        const float clockIn = buffer.getSample(I_CLOCK, s);
        const float resetIn = buffer.getSample(I_RESET, s);
        float fireIn[kBoxes];
        for (int b = 0; b < kBoxes; ++b) fireIn[b] = buffer.getSample(I_FIRE_1 + b, s);
        const float densityCv = isInputEnabled(I_DENSITY) ? buffer.getSample(I_DENSITY, s) : 0.0f;
        const float chaosCv = isInputEnabled(I_CHAOS) ? buffer.getSample(I_CHAOS, s) : 0.0f;

        if (isInputEnabled(I_RESET) && edge(resetIn, resetHigh_)) {
            resetArmed_ = true;
            internalPhase_ = 1.0;  // internal clock: play step 1 right away
        }
        for (int b = 0; b < kBoxes; ++b)
            if (isInputEnabled(I_FIRE_1 + b) && edge(fireIn[b], fireHigh_[b])) engine_.fire(b, std::max(fireIn[b], 0.5f));

        bool tick = false;
        switch (clock) {
            case CLK_INPUT: tick = edge(clockIn, clockHigh_); break;
            case CLK_MIDI: tick = (s == 0 && midiSteps > 0); break;  // block-accurate
            default:
                internalPhase_ += stepsPerSample;
                if (internalPhase_ >= 1.0) {
                    internalPhase_ -= 1.0;
                    tick = true;
                }
        }
        if (tick) doStep(densityCv, chaosCv);

        const float mix = player_.tick() * level;
        buffer.setSample(O_MIX_L, s, mix);
        buffer.setSample(O_MIX_R, s, mix);
        for (int b = 0; b < kBoxes; ++b) {
            buffer.setSample(O_TRIG_1 + b, s, trigLeft_[b] > 0 ? 1.0f : 0.0f);
            if (trigLeft_[b] > 0) --trigLeft_[b];
        }
    }
}

AudioProcessorEditor* PluginProcessor::createEditor() {
#ifdef FORCE_COMPACT_UI
    return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
#else
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), useCompactUI());
    return new ssp::EditorHost(this, new PluginEditor(*this), useCompactUI());
#endif
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
