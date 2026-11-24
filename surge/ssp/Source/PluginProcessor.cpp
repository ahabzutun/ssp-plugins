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
const int kRestartChoices[] = { 0, 1, 2, 3, 4, 8, -1 };   // -1 = rnd
const int kPauseMaxChoices[] = { 2, 3, 4, 6, 8, 12, 16 };
const int kTakeSeconds[] = { 30, 60, 120, 300 };
constexpr int kTakeMaxSeconds = 300;
const float kPauseMixDefault[kette::PAUSE_KINDS] = { 1.0f, 1.0f, 0.6f, 0.4f, 0.3f, 0.3f };
const char* kPauseMixNames[kette::PAUSE_KINDS] = { "Cut", "Hold", "Throw", "Tape stop", "Rush", "Half time" };
const char* kPauseMixIds[kette::PAUSE_KINDS] = { "pcut", "phold", "pthrow", "pstop", "prush", "phalf" };
const char* kReturnTag = "SURGE_RETURN_BOXES";

int nearestIndex(const int* choices, int n, int v) {
    int best = 0;
    for (int i = 1; i < n; ++i)
        if (std::abs(choices[i] - v) < std::abs(choices[best] - v)) best = i;
    return best;
}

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
    for (auto& n : noteOn_) n = -1;
    midiTransportInput(true);  // MIDI start (e.g. I2M.START) restarts at bar 1; off by default in the base class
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
    hooks.skip = { "hit", "pausenow", "savetake", "throwp", "playbtn" };  // momentary buttons: not part of a snapshot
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
    if (taker_.joinable()) taker_.join();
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
      clkRate(*apvt.getParameter(ID::clkrate)),
      level(*apvt.getParameter(ID::level)),
      swing(*apvt.getParameter(ID::swing)),
      damage(*apvt.getParameter(ID::damage)),
      flood(*apvt.getParameter(ID::flood)),
      restart(*apvt.getParameter(ID::restart)),
      startBox(*apvt.getParameter(ID::startbox)),
      pauses(*apvt.getParameter(ID::pauses)),
      pauseGap(*apvt.getParameter(ID::pgap)),
      pauseMax(*apvt.getParameter(ID::pmax)),
      ret(*apvt.getParameter(ID::ret)),
      pauseNow(*apvt.getParameter(ID::pausenow)),
      notesOut(*apvt.getParameter(ID::notesout)),
      takeLen(*apvt.getParameter(ID::takelen)),
      saveTake(*apvt.getParameter(ID::savetake)),
      verbMode(*apvt.getParameter(ID::verbmode)),
      verbSize(*apvt.getParameter(ID::vsize)),
      verbLevel(*apvt.getParameter(ID::vlevel)),
      throwHeld(*apvt.getParameter(ID::throwp)),
      play(*apvt.getParameter(ID::play)),
      playBtn(*apvt.getParameter(ID::playbtn)) {
    for (int k = 0; k < kette::PAUSE_KINDS; ++k) pauseMix[size_t(k)] = apvt.getParameter(kPauseMixIds[k]);
    for (int b = 0; b < kBoxes; ++b) {
        note[b] = apvt.getParameter(boxParamId(ID::note, b));
        hit[b] = apvt.getParameter(boxParamId(ID::hit, b));
        tune[b] = apvt.getParameter(boxParamId(ID::tune, b));
        decay[b] = apvt.getParameter(boxParamId(ID::decay, b));
        level_[b] = apvt.getParameter(boxParamId(ID::blevel, b));
        roll[b] = apvt.getParameter(boxParamId(ID::roll, b));
        rollType[b] = apvt.getParameter(boxParamId(ID::rtype, b));
        mode[b] = apvt.getParameter(boxParamId(ID::mode, b));
        start[b] = apvt.getParameter(boxParamId(ID::start, b));
        send[b] = apvt.getParameter(boxParamId(ID::send, b));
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
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::clkrate, "MIDI clk",
                                                          StringArray{ "24 ppqn", "16ths", "8ths", "quarters" }, 0));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::level, "Level", 0.0f, 2.0f, 1.0f));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::swing, "Swing", 0.0f, 0.5f, 0.0f));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::damage, "Damage", 0.0f, 1.0f, 0.0f));
    params.add(std::make_unique<ssp::BaseIntParameter>(ID::flood, "Flood", 0, 32, 0));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::restart, "Restart",
                                                          StringArray{ "off", "1", "2", "3", "4", "8", "rnd" }, 0));
    params.add(std::make_unique<ssp::BaseIntParameter>(ID::startbox, "Start box", 1, 8, 1));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::pauses, "Pauses", 0.0f, 1.0f, 0.0f));
    params.add(std::make_unique<ssp::BaseIntParameter>(ID::pgap, "Pause gap", 1, 32, 8));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::pmax, "Pause max",
                                                          StringArray{ "2", "3", "4", "6", "8", "12", "16" }, 4));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::ret, "Return hit", 0.0f, 1.0f, 0.0f));
    for (int k = 0; k < kette::PAUSE_KINDS; ++k)
        params.add(std::make_unique<ssp::BaseFloatParameter>(kPauseMixIds[k], kPauseMixNames[k], 0.0f, 1.0f,
                                                             kPauseMixDefault[k]));
    params.add(std::make_unique<ssp::BaseBoolParameter>(ID::pausenow, "Pause now", false, [this](const String&, bool on) {
        if (on) pauseAsked_.store(true);
    }));
    StringArray channels{ "off" };
    for (int c = 1; c <= 16; ++c) channels.add("ch " + String(c));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::notesout, "Notes out", channels, 0));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::takelen, "Take",
                                                          StringArray{ "30 s", "1 min", "2 min", "5 min" }, 2));
    params.add(std::make_unique<ssp::BaseBoolParameter>(ID::savetake, "Save take", false, [this](const String&, bool on) {
        if (on) saveTakeAsync();
    }));
    params.add(std::make_unique<ssp::BaseChoiceParameter>(ID::verbmode, "Reverb",
                                                          StringArray{ "internal", "send out", "both" }, 0));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::vsize, "Rev size", 0.0f, 1.0f, 0.6f));
    params.add(std::make_unique<ssp::BaseFloatParameter>(ID::vlevel, "Rev level", 0.0f, 1.0f, 0.7f));
    params.add(std::make_unique<ssp::BaseBoolParameter>(ID::throwp, "Throw", false));
    params.add(std::make_unique<ssp::BaseBoolParameter>(ID::play, "Play", true));
    params.add(std::make_unique<ssp::BaseBoolParameter>(ID::playbtn, "Play/stop", false, [this](const String&, bool on) {
        if (on) togglePlay();
    }));
    StringArray starts, rolls;
    for (int i = 0; i < kette::START_COUNT; ++i) starts.add(kette::startName(i));
    for (int i = kette::ROLL_ROLL; i < kette::ROLL_COUNT; ++i) rolls.add(kette::rollName(i));
    for (int b = 0; b < kBoxes; ++b) {
        const String n(b + 1);
        params.add(std::make_unique<ssp::BaseIntParameter>(boxParamId(ID::note, b), "Note " + n, 0, 127, kDefaultNotes[b]));
        params.add(std::make_unique<ssp::BaseIntParameter>(boxParamId(ID::tune, b), "Tune " + n, -24, 24, 0));
        params.add(std::make_unique<ssp::BaseFloatParameter>(boxParamId(ID::decay, b), "Decay " + n, 0.05f, 1.0f, 1.0f));
        params.add(std::make_unique<ssp::BaseFloatParameter>(boxParamId(ID::blevel, b), "Level " + n, 0.0f, 1.0f, 1.0f));
        params.add(std::make_unique<ssp::BaseFloatParameter>(boxParamId(ID::roll, b), "Rolls " + n, 0.0f, 1.0f, 0.0f));
        params.add(std::make_unique<ssp::BaseChoiceParameter>(boxParamId(ID::rtype, b), "Rolls as " + n, rolls, 0));
        params.add(std::make_unique<ssp::BaseChoiceParameter>(boxParamId(ID::mode, b), "Mode " + n,
                                                              StringArray{ "split", "pick" }, 0));
        params.add(std::make_unique<ssp::BaseChoiceParameter>(boxParamId(ID::start, b), "Start " + n, starts, 0));
        params.add(std::make_unique<ssp::BaseFloatParameter>(boxParamId(ID::send, b), "Send " + n, 0.0f, 1.0f, 0.0f));
    }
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
    if (i == I_PAUSE) return "Pause";
    if (i == I_THROW) return "Throw";
    if (i == I_RUN) return "Run";
    return "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    if (i == O_MIX_L) return "Mix L";
    if (i == O_MIX_R) return "Mix R";
    if (i >= O_TRIG_1 && i <= O_TRIG_8) return "Trig " + String(i - O_TRIG_1 + 1);
    if (i >= O_BOX_1 && i <= O_BOX_8) return "Box " + String(i - O_BOX_1 + 1);
    if (i == O_SEND) return "Send";
    return "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    cpuMeter_.prepare(newSampleRate);
    sampleRate_ = float(newSampleRate);
    perf_.setSampleRate(sampleRate_);
    const size_t takeSize = size_t(sampleRate_) * kTakeMaxSeconds;
    if (take_.size() != takeSize) {
        take_.assign(takeSize, 0);
        takeWritten_.store(0);
    }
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

void PluginProcessor::togglePlay() {
    setValue(params_.play, value(params_.play) > 0.5f ? 0.0f : 1.0f);
}

// MIDI stop / continue (e.g. I2M.STOP / I2M.CONT): stop, or play on from where it is
void PluginProcessor::onMidiStop(double) {
    setValue(params_.play, 0.0f);
}

void PluginProcessor::onMidiContinue(double) {
    midiContinue_.store(true);
    setValue(params_.play, 1.0f);
}

void PluginProcessor::onMidiStart(double) {
    setValue(params_.play, 1.0f);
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
    xml->setAttribute(kReturnTag, int(returnBoxes_.load()));
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    if (xml->hasAttribute(kGraphTag)) {
        Graph g;
        Globals unused;
        if (parsePreset(xml->getStringAttribute(kGraphTag).toStdString(), g, unused).line == 0) setGraph(g);
    }
    if (xml->hasAttribute(kReturnTag)) returnBoxes_.store(uint8_t(xml->getIntAttribute(kReturnTag, 0b101)));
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

kette::Globals PluginProcessor::globalsFromParams() const {
    auto& pr = const_cast<PluginParams&>(params_);
    kette::Globals gl;
    gl.density = normValue(pr.density);
    gl.chaos = normValue(pr.chaos);
    gl.lockBars = kLockChoices[std::clamp(int(normValue(pr.lock) + 0.5f), 0, 4)];
    gl.masterSeed = uint32_t(normValue(pr.seed) + 0.5f);
    gl.flood = int(normValue(pr.flood) + 0.5f);
    gl.restart = kRestartChoices[std::clamp(int(normValue(pr.restart) + 0.5f), 0, 6)];
    gl.startBox = std::clamp(int(normValue(pr.startBox) + 0.5f) - 1, 0, kBoxes - 1);
    gl.pauses = normValue(pr.pauses);
    gl.pauseGap = int(normValue(pr.pauseGap) + 0.5f);
    gl.pauseMax = kPauseMaxChoices[std::clamp(int(normValue(pr.pauseMax) + 0.5f), 0, 6)];
    for (int k = 0; k < kette::PAUSE_KINDS; ++k) gl.pauseMix[size_t(k)] = normValue(*pr.pauseMix[size_t(k)]);
    gl.returnChance = normValue(pr.ret);
    gl.returnBoxes = returnBoxes_.load(std::memory_order_relaxed);
    gl.swing = normValue(pr.swing);
    gl.damage = normValue(pr.damage);
    gl.bpm = normValue(pr.bpm);
    gl.verbSize = normValue(pr.verbSize);
    gl.verbLevel = normValue(pr.verbLevel);
    for (int b = 0; b < kBoxes; ++b) {
        auto& bx = gl.boxes[size_t(b)];
        bx.tune = normValue(*pr.tune[b]);
        bx.decay = normValue(*pr.decay[b]);
        bx.level = normValue(*pr.level_[b]);
        bx.rollChance = normValue(*pr.roll[b]);
        bx.rollType = uint8_t(kette::ROLL_ROLL + std::clamp(int(normValue(*pr.rollType[b]) + 0.5f), 0, kette::ROLL_COUNT - 2));
        bx.mode = uint8_t(std::clamp(int(normValue(*pr.mode[b]) + 0.5f), 0, 1));
        bx.start = uint8_t(std::clamp(int(normValue(*pr.start[b]) + 0.5f), 0, kette::START_COUNT - 1));
        bx.send = normValue(*pr.send[b]);
    }
    return gl;
}

void PluginProcessor::applyGlobals(const kette::Globals& gl) {
    auto& pr = params_;
    setValue(pr.density, gl.density);
    setValue(pr.chaos, gl.chaos);
    setValue(pr.lock, float(nearestIndex(kLockChoices, 5, gl.lockBars)));
    setValue(pr.seed, float(std::clamp<uint32_t>(gl.masterSeed, 1, 9999)));
    setValue(pr.flood, float(gl.flood));
    setValue(pr.restart, float(gl.restart < 0 ? 6 : nearestIndex(kRestartChoices, 6, gl.restart)));
    setValue(pr.startBox, float(gl.startBox + 1));
    setValue(pr.pauses, gl.pauses);
    setValue(pr.pauseGap, float(gl.pauseGap));
    setValue(pr.pauseMax, float(nearestIndex(kPauseMaxChoices, 7, gl.pauseMax)));
    for (int k = 0; k < kette::PAUSE_KINDS; ++k) setValue(*pr.pauseMix[size_t(k)], gl.pauseMix[size_t(k)]);
    setValue(pr.ret, gl.returnChance);
    returnBoxes_.store(gl.returnBoxes);
    setValue(pr.swing, gl.swing);
    setValue(pr.damage, gl.damage);
    if (gl.bpm > 0.0f) setValue(pr.bpm, gl.bpm);
    setValue(pr.verbSize, gl.verbSize);
    setValue(pr.verbLevel, gl.verbLevel);
    for (int b = 0; b < kBoxes; ++b) {
        const auto& bx = gl.boxes[size_t(b)];
        setValue(*pr.tune[b], bx.tune);
        setValue(*pr.decay[b], bx.decay);
        setValue(*pr.level_[b], bx.level);
        setValue(*pr.roll[b], bx.rollChance);
        setValue(*pr.rollType[b], float(std::max(0, int(bx.rollType) - kette::ROLL_ROLL)));
        setValue(*pr.mode[b], float(bx.mode));
        setValue(*pr.start[b], float(bx.start));
        setValue(*pr.send[b], bx.send);
    }
}

// ---- patterns ----

String PluginProcessor::patternsRoot() {
    return "/media/BOOT/surge/patterns";
}

String PluginProcessor::patternName() const {
    std::lock_guard<std::mutex> l(const_cast<std::mutex&>(infoMutex_));
    return patternName_;
}

String PluginProcessor::loadPattern(const String& path) {
    const File f(path);
    if (!f.existsAsFile()) return "not found: " + f.getFileName();
    Graph g;
    Globals gl;
    const auto err = parsePreset(f.loadFileAsString().toStdString(), g, gl);
    if (err.line) return f.getFileName() + " line " + String(err.line) + ": " + String(err.message);
    setGraph(g);
    applyGlobals(gl);
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        patternName_ = f.getFileNameWithoutExtension();
    }
    fprintf(stderr, "surge: loaded pattern %s\n", path.toRawUTF8());
    return {};
}

String PluginProcessor::savePattern() {
    const File root(patternsRoot());
    root.createDirectory();
    String name;
    for (int k = 1; k < 1000; ++k) {
        name = "pattern " + String(k).paddedLeft('0', 2);
        if (!root.getChildFile(name + ".kette").exists()) break;
    }
    const File f = root.getChildFile(name + ".kette");
    const String text = "# saved on the SSP\n" + String(writePreset(graph(), globalsFromParams()));
    if (!f.replaceWithText(text)) return {};
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        patternName_ = name;
    }
    return name;
}

// ---- takes ----

String PluginProcessor::takesRoot() {
    return "/media/BOOT/surge/takes";
}

String PluginProcessor::takeStatus() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return takeStatus_;
}

void PluginProcessor::saveTakeAsync() {
    if (taking_.exchange(true)) return;
    if (taker_.joinable()) taker_.join();
    const int seconds = kTakeSeconds[std::clamp(int(normValue(params_.takeLen) + 0.5f), 0, 3)];
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        takeStatus_ = "saving the last " + String(seconds) + " s ...";
    }
    taker_ = std::thread([this, seconds] { saveTakeJob(seconds); });
}

void PluginProcessor::saveTakeJob(int seconds) {
    String status;
    const uint64_t written = takeWritten_.load();
    const size_t size = take_.size();
    const uint64_t want = std::min<uint64_t>(uint64_t(seconds) * uint64_t(sampleRate_), std::min<uint64_t>(written, size));
    if (want == 0 || size == 0) {
        status = "nothing played yet";
    } else {
        std::vector<int16_t> copy(static_cast<size_t>(want));
        const uint64_t first = written - want;
        for (uint64_t i = 0; i < want; ++i) copy[size_t(i)] = take_[size_t((first + i) % size)];
        const File root(takesRoot());
        root.createDirectory();
        const File f = root.getChildFile("surge " + Time::getCurrentTime().formatted("%Y-%m-%d %H%M%S") + ".wav");
        FileOutputStream out(f);
        if (out.openedOk()) {
            auto u32 = [&](uint32_t v) { out.writeInt(int(v)); };  // little endian on the SSP
            auto u16 = [&](uint16_t v) { out.writeShort(short(v)); };
            const uint32_t bytes = uint32_t(want * 2), rate = uint32_t(sampleRate_);
            out.write("RIFF", 4); u32(36 + bytes); out.write("WAVE", 4);
            out.write("fmt ", 4); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
            out.write("data", 4); u32(bytes);
            out.write(copy.data(), copy.size() * 2);
            out.flush();
            status = "saved " + f.getFileName() + " (" + String(int(want / uint64_t(sampleRate_))) + " s)";
        } else {
            status = "could not write to " + root.getFullPathName();
        }
    }
    fprintf(stderr, "surge: %s\n", status.toRawUTF8());
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        takeStatus_ = status;
    }
    taking_.store(false);
}

// ---- audio ----

void PluginProcessor::doStep(float densityCv, float chaosCv) {
    kette::Globals gl = globalsFromParams();
    gl.density = std::clamp(gl.density + densityCv, 0.0f, 2.0f);
    gl.chaos = std::clamp(gl.chaos + chaosCv, 0.0f, 1.0f);
    engine_.globals = gl;

    if (resetArmed_) {
        perf_.reset();
        resetArmed_ = false;
    }
    if (pauseAsked_.exchange(false)) engine_.pauseNow(kette::PAUSE_NONE, 0);
    perf_.clockTick();
    uiStep_.store(engine_.stepInBar(), std::memory_order_relaxed);
    uiBar_.store(engine_.bar(), std::memory_order_relaxed);
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    applyPendingGraph();
    applyPendingKit();

    const int sz = buffer.getNumSamples();

    // MIDI start, MIDI notes, soft buttons and clock ticks collected since the last block
    bool midiStarted = false;
    const bool midiContinued = midiContinue_.exchange(false);
    if (midiStart_.exchange(false)) {
        resetArmed_ = true;
        midiTickCount_ = 0;
        subStepsLeft_ = 0;
        midiStarted = true;
    }
    const uint32_t fireMask = fireMask_.exchange(0, std::memory_order_acquire);
    for (int b = 0; b < kBoxes; ++b)
        if (fireMask & (1u << b)) engine_.fire(b, fireVel_[b].load(std::memory_order_relaxed) / 127.0f);

    // One MIDI clock pulse is 1/24 of a quarter (standard), or a 16th / 8th / quarter (for clocks like
    // Teletype's I2M.CLK that can't send 24 ppqn). 8ths and quarters are split into 16ths, spaced by
    // the time between the last two pulses.
    const int rate = std::clamp(int(normValue(params_.clkRate) + 0.5f), 0, 3);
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
    // stopped = no pulse for a while (a quarter-note pulse at 60 BPM comes once a second)
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * (rate >= 2 ? 1.6f : 0.6f));
    {
        static const float pulsesPerQuarter[] = { 24.0f, 4.0f, 2.0f, 1.0f };
        uiMidiBpm_.store(midiClockRunning && tickInterval_ > 0
                             ? 60.0f * sampleRate_ / (float(tickInterval_) * pulsesPerQuarter[rate])
                             : 0.0f,
                         std::memory_order_relaxed);
    }
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);

    // pick the clock: a fixed choice, or auto = clock input if patched, else MIDI if running, else internal
    int clock = std::clamp(int(normValue(params_.clockSrc) + 0.5f), 0, 3);
    if (clock == CLK_AUTO) clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);

    const double stepsPerSample = normValue(params_.bpm) * 4.0 / 60.0 / sampleRate_;
    const float level = normValue(params_.level);
    const int notesCh = std::clamp(int(normValue(params_.notesOut) + 0.5f), 0, 16);  // 0 = off
    const int noteLength = std::max(1, int(sampleRate_ * 0.03f));
    MidiBuffer midiOut;
    kette::Performer::Frame frame;
    const int verbMode = std::clamp(int(normValue(params_.verbMode) + 0.5f), 0, 2);
    const bool verbInternal = verbMode != 1, verbOut = verbMode != 0;
    const bool throwParam = params_.throwHeld.getValue() > 0.5f;
    if (notesCh == 0)
        for (int b = 0; b < kBoxes; ++b) noteOn_[b] = -1;  // switched off: nothing more to send

    for (int s = 0; s < sz; ++s) {
        // read every input for this sample before any output is written
        const float clockIn = buffer.getSample(I_CLOCK, s);
        const float resetIn = buffer.getSample(I_RESET, s);
        float fireIn[kBoxes];
        for (int b = 0; b < kBoxes; ++b) fireIn[b] = buffer.getSample(I_FIRE_1 + b, s);
        const float densityCv = isInputEnabled(I_DENSITY) ? buffer.getSample(I_DENSITY, s) : 0.0f;
        const float chaosCv = isInputEnabled(I_CHAOS) ? buffer.getSample(I_CHAOS, s) : 0.0f;
        const float pauseIn = buffer.getSample(I_PAUSE, s);
        if (isInputEnabled(I_PAUSE) && edge(pauseIn, pauseHigh_)) pauseAsked_.store(true);
        const float throwIn = buffer.getSample(I_THROW, s);
        if (isInputEnabled(I_THROW)) edge(throwIn, throwHigh_);  // a gate: held while high
        perf_.setThrow(throwParam || (isInputEnabled(I_THROW) && throwHigh_));

        if (isInputEnabled(I_RESET) && edge(resetIn, resetHigh_)) {
            resetArmed_ = true;
            internalPhase_ = 1.0;  // internal clock: play step 1 right away
        }
        for (int b = 0; b < kBoxes; ++b)
            if (isInputEnabled(I_FIRE_1 + b) && edge(fireIn[b], fireHigh_[b])) engine_.fire(b, std::max(fireIn[b], 0.5f));

        bool tick = false;
        switch (clock) {
            case CLK_INPUT: tick = edge(clockIn, clockHigh_); break;
            case CLK_MIDI:
                tick = (s == 0 && midiSteps > 0);  // block-accurate
                if (!tick && subStepsLeft_ > 0 && subStepLen_ > 0.0 && (subStepIn_ -= 1.0) <= 0.0) {
                    tick = true;
                    --subStepsLeft_;
                    subStepIn_ += subStepLen_;
                }
                break;
            default:
                internalPhase_ += stepsPerSample;
                if (internalPhase_ >= 1.0) {
                    internalPhase_ -= 1.0;
                    tick = true;
                }
        }
        // play / stop (the play setting, or the Run input when patched)
        bool want = value(params_.play) > 0.5f;
        if (isInputEnabled(I_RUN)) {
            edge(buffer.getSample(I_RUN, s), runHigh_);
            want = runHigh_;
        }
        if (want != playWanted_) {
            playWanted_ = want;
            if (!want) {
                playing_ = false;
                startArmed_ = false;
            } else if (midiStarted || midiContinued) {
                playing_ = true;  // MIDI start resets (resetArmed_), continue plays on from here
            } else if (clock == CLK_INTERNAL) {
                playing_ = true;  // own clock: bar 1, right away
                resetArmed_ = true;
                internalPhase_ = 1.0;
            } else {
                startArmed_ = true;  // outside clock: in on its next bar
            }
        }
        if (tick) {
            if (resetArmed_) gridStep_ = 0;
            const uint32_t at = gridStep_++;
            if (!playing_ && startArmed_ && at % kette::kSteps == 0) {
                playing_ = true;
                startArmed_ = false;
                resetArmed_ = true;
            }
            if (playing_) doStep(densityCv, chaosCv);
            else resetArmed_ = false;  // a reset while stopped only moves the count (gridStep_ = 0 above)
        }

        perf_.tick(frame);
        const float mix = frame.mix * level;
        const float wetL = verbInternal ? frame.wetL * level : 0.0f, wetR = verbInternal ? frame.wetR * level : 0.0f;
        buffer.setSample(O_MIX_L, s, mix + wetL);
        buffer.setSample(O_MIX_R, s, mix + wetR);
        buffer.setSample(O_SEND, s, verbOut ? frame.send : 0.0f);
        if (!take_.empty()) {
            const uint64_t w = takeWritten_.load(std::memory_order_relaxed);
            take_[size_t(w % take_.size())] = int16_t(std::clamp(mix + 0.5f * (wetL + wetR), -1.0f, 1.0f) * 32767.0f);
            takeWritten_.store(w + 1, std::memory_order_release);
        }
        for (int b = 0; b < kBoxes; ++b) {
            if (frame.fired & (1u << b)) {
                trigLeft_[b] = trigLength_;
                hitCount_[b].fetch_add(1, std::memory_order_relaxed);
                if (notesCh > 0) {
                    if (noteOn_[b] >= 0) midiOut.addEvent(MidiMessage::noteOff(noteChannel_[b], noteOn_[b]), s);
                    const int note = std::clamp(int(normValue(*params_.note[b]) + 0.5f), 0, 127);
                    const uint8 vel = uint8(std::clamp(int(frame.vel[b] * 127.0f + 0.5f), 1, 127));
                    midiOut.addEvent(MidiMessage::noteOn(notesCh, note, vel), s);
                    noteOn_[b] = note;
                    noteChannel_[b] = notesCh;
                    noteOffIn_[b] = noteLength;
                }
            } else if (noteOn_[b] >= 0 && --noteOffIn_[b] <= 0) {
                midiOut.addEvent(MidiMessage::noteOff(noteChannel_[b], noteOn_[b]), s);
                noteOn_[b] = -1;
            }
            buffer.setSample(O_TRIG_1 + b, s, trigLeft_[b] > 0 ? 1.0f : 0.0f);
            if (trigLeft_[b] > 0) --trigLeft_[b];
            buffer.setSample(O_BOX_1 + b, s, frame.box[size_t(b)]);
        }
    }
    uiPause_.store(perf_.pauseShown(), std::memory_order_relaxed);
    uiPlay_.store(playing_ ? 1 : (startArmed_ ? 2 : 0), std::memory_order_relaxed);
    if (!midiOut.isEmpty() && isConnectedMidiOut(getMidiOutId())) sendMidiMessagesNow(midiOut);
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
