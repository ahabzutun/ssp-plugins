#include "PluginProcessor.h"

#include <chrono>
#include <cmath>
#include <functional>

#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#include "CrashLog.h"
#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "trip/LoopBuilder.h"
#include "ssp/EditorHost.h"

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range (1.0 = 5 V)
constexpr float kTrigHysteresis = 0.1f;  // falls below this to re-arm
constexpr int kGridNoteBase = 48;        // C3 (middle C = C4 = 60): 16 notes jump to the 16 cells
constexpr double kRollMs = 500.0;        // pack change: one slot every half second
constexpr int kSyncBars[] = { 0, 1, 2, 4, 8, 16 };

const char* kMidiInTag = "MIDI_IN";           // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";  // added here: reconnect by name
const char* kPackTag = "TRIP_PACK";

bool edge(float v, bool& high) {
    if (!high && v > kTrigThreshold) {
        high = true;
        return true;
    }
    if (high && v < kTrigHysteresis) high = false;
    return false;
}

double nowMs() { return Time::getMillisecondCounterHiRes(); }

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    crashlog::install();  // /media/BOOT/trip/crash.log if the host process faults (CrashLog.h)
    for (auto& o : out_) o.assign(kMaxBlock, 0.0f);
    init();
    midiTransportInput(true);  // MIDI start resets the room sync

    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            releaseTriggers();
            if (++tick % 20 == 0 && !quit_.load()) housekeeping();
        }
    });
    worker_ = std::thread([this] { worker(); });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h).
    StateLink::Hooks hooks;
    hooks.current = [this] { return packInfo().name; };
    hooks.load = [this](const String& name) {
        if (name.isEmpty()) return true;
        for (const auto& f : packFolders())
            if (File(f).getFileName() == name) {
                if (packInfo().path != f) loadPackAsync(f);
                return true;
            }
        return false;
    };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    hooks.skip = { "jump", "scatter", "prevpack", "nextpack" };  // buttons are not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("trip", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    makeCancel_.store(true);
    if (maker_.joinable()) maker_.join();
    if (worker_.joinable()) worker_.join();
    if (house_.joinable()) house_.join();
    job_.waiting.reset();
    crashlog::uninstall();
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : x(*apvt.getParameter(ID::x)),
      y(*apvt.getParameter(ID::y)),
      spread(*apvt.getParameter(ID::spread)),
      glide(*apvt.getParameter(ID::glide)),
      speed(*apvt.getParameter(ID::speed)),
      drift(*apvt.getParameter(ID::drift)),
      wander(*apvt.getParameter(ID::wander)),
      level(*apvt.getParameter(ID::level)),
      rotate(*apvt.getParameter(ID::rotate)),
      width(*apvt.getParameter(ID::width)),
      rear(*apvt.getParameter(ID::rear)),
      sync(*apvt.getParameter(ID::sync)),
      mode(*apvt.getParameter(ID::mode)),
      cutoff(*apvt.getParameter(ID::cutoff)),
      res(*apvt.getParameter(ID::res)),
      drive(*apvt.getParameter(ID::drive)),
      codec(*apvt.getParameter(ID::codec)),
      loss(*apvt.getParameter(ID::loss)),
      rate(*apvt.getParameter(ID::rate)),
      dmix(*apvt.getParameter(ID::dmix)),
      hold(*apvt.getParameter(ID::hold)),
      jump(*apvt.getParameter(ID::jump)),
      scatter(*apvt.getParameter(ID::scatter)),
      filterOn(*apvt.getParameter(ID::filteron)),
      degradeOn(*apvt.getParameter(ID::degradeon)),
      prevPack(*apvt.getParameter(ID::prevpack)),
      nextPack(*apvt.getParameter(ID::nextpack)),
      gridNotes(*apvt.getParameter(ID::gridnotes)),
      progChange(*apvt.getParameter(ID::progchange)) {
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    // float parameters with their own value text (what the encoder row shows)
    using ToText = std::function<String(float)>;
    auto F = [&](const char* id, const char* name, float lo, float hi, float def, float step, ToText text) {
        NormalisableRange<float> range(lo, hi, step);
        params.add(std::make_unique<AudioParameterFloat>(
            ParameterID(id), name, range, def,
            AudioParameterFloatAttributes().withStringFromValueFunction([text](float v, int) { return text(v); })));
    };
    const ToText pct = [](float v) { return String(int(std::lround(v * 100.0f))) + " %"; };
    const ToText cell = [](float v) { return String(1.0f + 3.0f * v, 2); };  // 1 = first column / row, 4 = last
    const ToText secs = [](float v) { return String(v, 2) + " s"; };
    const ToText times = [](float v) { return String(v, 2) + "x"; };
    const ToText dB = [](float v) {
        return v < 0.001f ? String("-inf dB") : String(20.0f * std::log10(v), 1) + " dB";
    };
    const ToText hz = [](float v) {
        const float f = 20.0f * std::pow(1000.0f, v);
        return f < 1000.0f ? String(int(std::lround(f))) + " Hz" : String(f / 1000.0f, f < 10000.0f ? 2 : 1) + " kHz";
    };
    const ToText rot = [](float v) { return (v > 0.0f ? "+" : "") + String(v, 3) + " Hz"; };
    const ToText degrees = [](float v) { return String(int(std::lround(v * 180.0f))) + " deg"; };
    const ToText mode = [](float v) {
        static const char* names[] = { "LP", "BP", "HP", "notch" };
        const int i = std::min(2, int(v));
        const float t = v - float(i);
        if (t < 0.03f) return String(names[i]);
        if (t > 0.97f) return String(names[i + 1]);
        return String(names[i]) + ">" + names[i + 1] + " " + String(int(std::lround(t * 100.0f))) + "%";
    };
    // page 1 MORPH
    F(ID::x, "X", 0.0f, 1.0f, 0.0f, 0.0f, cell);
    F(ID::y, "Y", 0.0f, 1.0f, 0.0f, 0.0f, cell);
    F(ID::spread, "Spread", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    F(ID::glide, "Glide", 0.0f, 10.0f, 0.5f, 0.01f, secs);
    // page 2 LOOPS
    F(ID::speed, "Speed", 0.25f, 2.0f, 1.0f, 0.01f, times);
    F(ID::drift, "Drift", 0.0f, 1.0f, 0.3f, 0.0f, pct);
    F(ID::wander, "Wander", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    F(ID::level, "Level", 0.0f, 2.0f, 1.0f, 0.0f, dB);
    // page 3 ROOM
    F(ID::rotate, "Rotate", -0.5f, 0.5f, 0.0f, 0.001f, rot);
    F(ID::width, "Width", 0.0f, 1.0f, 0.5f, 0.0f, degrees);
    F(ID::rear, "Rear", 0.0f, 1.0f, 0.3f, 0.0f, pct);
    params.add(std::make_unique<BaseChoiceParameter>(
        ID::sync, "Sync", StringArray{ "free", "1 bar", "2 bars", "4 bars", "8 bars", "16 bars" }, 0));
    // page 4 FILTER
    F(ID::mode, "Mode", 0.0f, 3.0f, 0.0f, 0.0f, mode);
    F(ID::cutoff, "Cutoff", 0.0f, 1.0f, 1.0f, 0.0f, hz);
    F(ID::res, "Res", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    F(ID::drive, "Drive", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    // page 5 DEGRADE
    F(ID::codec, "Codec", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    F(ID::loss, "Loss", 0.0f, 1.0f, 0.0f, 0.0f, pct);
    params.add(std::make_unique<BaseChoiceParameter>(ID::rate, "Rate",
                                                     StringArray{ "48k", "24k", "16k", "12k", "8k" }, 0));
    F(ID::dmix, "Mix", 0.0f, 1.0f, 1.0f, 0.0f, pct);
    // soft buttons; momentary ones act in their callback (a press can be shorter than an audio
    // block) and the housekeeping thread releases them again
    params.add(std::make_unique<BaseBoolParameter>(ID::hold, "Hold", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::jump, "Jump", false, [this](const String&, bool on) {
        if (on) randomJump();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::scatter, "Scatter", false, [this](const String&, bool on) {
        if (on) engine_.scatter();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::filteron, "Filter", true));
    params.add(std::make_unique<BaseBoolParameter>(ID::degradeon, "Degrade", true));  // a bypass: on by default
    params.add(std::make_unique<BaseBoolParameter>(ID::prevpack, "< Pack", false, [this](const String&, bool on) {
        if (on) stepPack(-1);
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::nextpack, "Pack >", false, [this](const String&, bool on) {
        if (on) stepPack(1);
    }));
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    // MIDI page: both off by default, so other modules' notes on the same hub don't move the cursor
    params.add(std::make_unique<BaseBoolParameter>(ID::gridnotes, "Grid notes", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::progchange, "Prog change", false));
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "X",      "Y",    "Spread", "Speed",   "Rotate",    "Cutoff", "Res",
                                        "Codec",  "Loss", "Jump",   "Scatter", "Next pack", "Clock" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Front L", "Front R", "Rear L", "Rear R", "Mix L", "Mix R" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    cpuMeter_.prepare(newSampleRate);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
}

// ---------------------------------------------------------------- parameters from other threads

void PluginProcessor::setParam(RangedAudioParameter& p, float value) {
    const float normalised = jlimit(0.0f, 1.0f, p.convertTo0to1(value));
    if (std::fabs(p.getValue() - normalised) < 1e-6f) return;
    p.beginChangeGesture();
    p.setValueNotifyingHost(normalised);
    p.endChangeGesture();
}

void PluginProcessor::jumpToCell(int cell) {
    cell = jlimit(0, trip::kSlots - 1, cell);
    setParam(params_.x, float(cell % 4) / 3.0f);
    setParam(params_.y, float(cell / 4) / 3.0f);
}

void PluginProcessor::randomJump() {
    const int here = int(std::lround(val(params_.x) * 3.0f)) + 4 * int(std::lround(val(params_.y) * 3.0f));
    int cell = Random::getSystemRandom().nextInt(trip::kSlots - 1);
    if (cell >= here) ++cell;  // never the cell we are on
    jumpToCell(cell);
}

void PluginProcessor::releaseTriggers() {
    for (auto* p : { &params_.jump, &params_.scatter, &params_.prevPack, &params_.nextPack })
        if (p->getValue() > 0.5f) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(0.0f);
            p->endChangeGesture();
        }
}

// ---------------------------------------------------------------- MIDI

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    const bool ours = midiChannel() == 0 || message.getChannel() == midiChannel();
    const int ch = jlimit(0, 16, message.getChannel());
    if (message.isNoteOn() && message.getVelocity() > 0) {
        const int cell = message.getNoteNumber() - kGridNoteBase;
        if (cell >= 0 && cell < trip::kSlots) {
            gridNotesSeen_[size_t(ch)].fetch_add(1, std::memory_order_relaxed);
            // only when switched on (MIDI page): notes for other modules must not move the cursor
            if (ours && params_.gridNotes.getValue() > 0.5f) {
                jumpToCell(cell);
                gridJumps_.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    if (message.isProgramChange()) {
        progChangesSeen_[size_t(ch)].fetch_add(1, std::memory_order_relaxed);
        if (ours && params_.progChange.getValue() > 0.5f) {
            const StringArray folders = packFolders();
            const int n = message.getProgramChangeNumber();
            if (n < folders.size()) {
                loadPackAsync(folders[n]);
                packLoadsByMidi_.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    BaseProcessor::handleIncomingMidiMessage(source, message);  // clock, start, CCs (MIDI learn)
}

void PluginProcessor::onMidiClock(double) {
    midiClockTicks_.fetch_add(1, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStart(double) {
    midiStart_.store(true, std::memory_order_relaxed);
}

// ---------------------------------------------------------------- packs

String PluginProcessor::packsRoot() {
    return "/media/BOOT/trip/packs";
}

StringArray PluginProcessor::packFolders() const {
    StringArray out;
    for (const auto& d : File(packsRoot()).findChildFiles(File::findDirectories, false))
        if (d.getChildFile("pack.trip").existsAsFile()) out.add(d.getFullPathName());
    out.sortNatural();
    return out;
}

PluginProcessor::PackInfo PluginProcessor::packInfo() const {
    std::lock_guard<std::mutex> l(packMutex_);
    return info_;
}

void PluginProcessor::loadPackAsync(const String& folder) {
    std::lock_guard<std::mutex> l(packMutex_);
    packRequest_ = folder;
    packRequested_ = true;
    info_.loading = folder.isNotEmpty();
    info_.status = folder.isEmpty() ? String() : "loading " + File(folder).getFileName();
}

void PluginProcessor::stepPack(int delta) {
    const StringArray folders = packFolders();
    if (folders.isEmpty()) {
        std::lock_guard<std::mutex> l(packMutex_);
        info_.status = "no packs in " + packsRoot();
        return;
    }
    String current;
    {
        std::lock_guard<std::mutex> l(packMutex_);
        current = packRequested_ ? packRequest_ : info_.path;
    }
    const int n = folders.size();
    const int at = folders.indexOf(current);
    const int next = at < 0 ? (delta > 0 ? 0 : n - 1) : ((at + delta) % n + n) % n;
    loadPackAsync(folders[next]);
}

void PluginProcessor::worker() {
#if defined(__linux__)
    // the worker only keeps 3 s buffers topped up: let the audio thread and the screen go first
    setpriority(PRIO_PROCESS, int(syscall(SYS_gettid)), 10);
#endif
    const double started = nowMs();
    bool autoLoaded = false;
    while (!quit_.load()) {
        cardFrames_.fetch_add(uint32_t(engine_.service()), std::memory_order_relaxed);
        engine_.collect();

        if (int n = jumpReq_.exchange(0)) {
            (void)n;
            randomJump();
        }
        if (int n = nextPackReq_.exchange(0)) stepPack(n);

        String request;
        bool requested = false;
        {
            std::lock_guard<std::mutex> l(packMutex_);
            if (packRequested_) {
                request = packRequest_;
                requested = true;
                packRequested_ = false;
                autoLoaded = true;
            }
        }
        if (requested) startPackJob(request);
        // a fresh module (no saved state asked for a pack): play the first pack on the card
        if (!autoLoaded && nowMs() - started > 1500.0) {
            autoLoaded = true;
            if (!engineHasPack_ && !job_.active) stepPack(1);
        }
        if (job_.active) packJobStep();

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

void PluginProcessor::startPackJob(const String& folder) {
    job_.waiting.reset();
    job_.active = false;
    trip::Pack pack;
    std::string err;
    if (folder.isNotEmpty() && !trip::readPack(folder.toStdString(), pack, err)) {
        std::lock_guard<std::mutex> l(packMutex_);
        info_.loading = false;
        info_.status = String(err);
        fprintf(stderr, "trip: pack '%s': %s\n", folder.toRawUTF8(), err.c_str());
        return;  // the old pack keeps playing
    }
    job_.pack = pack;  // an empty folder name = an empty pack: every slot fades out
    job_.dir = folder.toStdString();
    job_.next = 0;
    job_.rolling = engineHasPack_;
    job_.lastOffer = 0.0;
    job_.active = true;
    startDice_.seed(pack.seed * 7919u + 1u);

    PackInfo info;
    info.path = folder;
    info.name = folder.isEmpty() ? String() : String(pack.name);
    info.loading = folder.isNotEmpty();
    info.status = folder.isEmpty() ? String() : "loading " + info.name;
    for (int k = 0; k < trip::kSlots; ++k) {
        const auto& s = pack.slots[size_t(k)];
        if (s.empty()) continue;
        ++info.loops;
        info.slotNames[size_t(k)] = File(String(s.source.empty() ? s.loop : s.source)).getFileNameWithoutExtension();
    }
    std::lock_guard<std::mutex> l(packMutex_);
    info_ = info;
}

void PluginProcessor::packJobStep() {
    const double now = nowMs();
    if (job_.rolling && now - job_.lastOffer < kRollMs) return;
    while (job_.next < trip::kSlots) {
        const int k = job_.next;
        const trip::PackSlot& slot = job_.pack.slots[size_t(k)];
        if (!slot.empty() && !job_.waiting) {
            std::string err;
            auto src = std::make_unique<trip::FileLoopSource>();
            if (src->open(job_.dir + "/" + slot.loop, err)) {
                // every loop starts somewhere else, so the grid doesn't open on 16 beginnings
                const int64_t start = int64_t(startDice_.next() % uint32_t(std::max<int64_t>(1, src->frames())));
                job_.waiting = std::make_unique<trip::SlotStream>(std::move(src), start);
                job_.waiting->gain = std::pow(10.0f, slot.gainDb / 20.0f);
                job_.waiting->angle = slot.angle;
                job_.waiting->distance = slot.distance;
            } else {
                fprintf(stderr, "trip: slot %d: %s\n", k + 1, err.c_str());
                std::lock_guard<std::mutex> l(packMutex_);
                info_.status = "slot " + String(k + 1) + ": " + String(err);
            }
        }
        const bool hasStream = job_.waiting != nullptr;
        if (!engine_.offer(k, job_.waiting.get())) return;  // that slot is still fading: next round
        if (hasStream) (void)job_.waiting.release();               // the engine owns it now
        ++job_.next;
        job_.lastOffer = now;
        if (job_.rolling && hasStream) return;  // pack change: a slow dissolve, slot by slot
    }
    job_.active = false;
    engineHasPack_ = !job_.dir.empty();
    {
        std::lock_guard<std::mutex> l(packMutex_);
        info_.loading = false;
        if (info_.status.startsWith("loading")) info_.status = String();
    }
    fprintf(stderr, "trip: pack '%s' playing\n", job_.dir.c_str());
    if (stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
}

// ---------------------------------------------------------------- making packs

String PluginProcessor::samplesRoot() {
    return "/media/BOOT/samples";
}

StringArray PluginProcessor::wavsIn(const String& folder) {
    StringArray out;
    for (const auto& f : File(folder).findChildFiles(File::findFiles, false, "*.wav;*.WAV"))
        if (!f.getFileName().startsWithChar('.')) out.add(f.getFullPathName());
    out.sortNatural();
    return out;
}

PluginProcessor::MakeInfo PluginProcessor::makeInfo() const {
    std::lock_guard<std::mutex> l(makeMutex_);
    MakeInfo m = make_;
    m.progress = makeProgress_.load();
    return m;
}

void PluginProcessor::startMake(const StringArray& wavs, const String& packName, float maxMinutes, float xfadeSeconds) {
    {
        std::lock_guard<std::mutex> l(makeMutex_);
        if (make_.running) return;
    }
    if (maker_.joinable()) maker_.join();
    if (wavs.isEmpty()) return;
    // an existing pack is never overwritten
    String name = packName.replaceCharacters(" /\\", "___");
    if (name.isEmpty()) name = "pack";
    File target = File(packsRoot()).getChildFile(name);
    for (int i = 2; target.exists(); ++i) target = File(packsRoot()).getChildFile(name + "-" + String(i));
    {
        std::lock_guard<std::mutex> l(makeMutex_);
        make_ = MakeInfo{};
        make_.running = true;
        make_.target = target.getFullPathName();
        make_.status = "making " + target.getFileName() + " from " + String(std::min(wavs.size(), trip::kSlots)) + " recordings";
    }
    makeCancel_.store(false);
    makeProgress_.store(0.0f);
    std::vector<std::string> files;
    for (const auto& w : wavs) files.push_back(w.toStdString());
    trip::MakeOptions o;
    o.loop.maxSec = double(maxMinutes) * 60.0;
    o.loop.xfadeSec = double(xfadeSeconds);
    o.maxReadSec = 8.0 * 60.0;  // a long take can't fill the RAM
    o.seed = uint32_t(Time::currentTimeMillis() & 0xffff) + 1u;
    const std::string dir = target.getFullPathName().toStdString();
    maker_ = std::thread([this, dir, files, o] {
        const trip::MakeResult r = trip::makePack(dir, files, o, &makeProgress_, &makeCancel_);
        {
            std::lock_guard<std::mutex> l(makeMutex_);
            make_.running = false;
            for (size_t k = 0; k < files.size() && k < size_t(trip::kSlots); ++k)
                make_.lines.add(String(int(k + 1)) + "  " + String(r.slotLines[k]));
            make_.status = r.ok ? "made " + File(String(dir)).getFileName() + ": " + String(r.loops) + " loops - loading it"
                                : "not made: " + String(r.error);
        }
        fprintf(stderr, "trip: make %s: %s\n", dir.c_str(), r.ok ? "ok" : r.error.c_str());
        if (r.ok && !quit_.load()) loadPackAsync(String(dir));
    });
}

// ---------------------------------------------------------------- state

void PluginProcessor::customToXml(XmlElement* xml) {
    const PackInfo info = packInfo();
    xml->setAttribute(kPackTag, info.path);
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    const String path = xml->getStringAttribute(kPackTag);
    if (path.isNotEmpty()) loadPackAsync(path);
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

// every 2 s: diagnostics; if the MIDI input's id has gone (USB re-enumerated), reconnect by name
void PluginProcessor::housekeeping() {
    if (File("/tmp/trip-debug").exists()) writeDebugState();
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

// From a shell on the SSP: touch /tmp/trip-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    const PackInfo info = packInfo();
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "audio blocks " << int(audioBlocks()) << "  cpu avg " << String(cpuMeter_.average() * 100.0f, 1)
      << " % peak " << String(cpuMeter_.peak() * 100.0f, 1) << " %\n";
    t << "pack '" << info.name << "' (" << info.path << ") loops " << info.loops
      << (info.loading ? "  loading" : "") << "  status '" << info.status << "'\n";
    const double mb = double(cardFrames_.exchange(0)) * 4.0 / (1024.0 * 1024.0) / 2.0;
    t << "card " << String(mb, 2) << " MB/s  underruns " << int(engine_.underruns()) << "  degrade frames lost "
      << int(engine_.packetsLost()) << "\n";
    t << "cursor " << String(engine_.cursorX(), 2) << " " << String(engine_.cursorY(), 2) << "  room "
      << String(engine_.rotation(), 1) << " deg  clock " << activeClock() << " (0 none 1 input 2 midi)\n";
    t << "slots (level / loop position):";
    for (int k = 0; k < trip::kSlots; ++k) {
        if (k % 4 == 0) t << "\n ";
        if (engine_.slotFilled(k))
            t << " " << String(engine_.slotLevel(k), 2) << "/" << String(engine_.slotPhase(k), 2);
        else
            t << "  ----/----";
    }
    t << "\ninputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiInName_ << ")  channel " << midiChannel()
      << "  grid notes " << (params_.gridNotes.getValue() > 0.5f ? "on" : "off") << "  prog change "
      << (params_.progChange.getValue() > 0.5f ? "on" : "off") << "\n";
    t << "notes C3-D#4 seen, by channel:";
    for (int c = 0; c <= 16; ++c)
        if (const uint32_t n = gridNotesSeen_[size_t(c)].load()) t << " ch" << c << "=" << int(n);
    t << "  -> cursor jumps " << int(gridJumps_.load()) << "\nprogram changes seen:";
    for (int c = 0; c <= 16; ++c)
        if (const uint32_t n = progChangesSeen_[size_t(c)].load()) t << " ch" << c << "=" << int(n);
    t << "  -> pack loads " << int(packLoadsByMidi_.load()) << "\n";
    File("/tmp/trip-state.txt").replaceWithText(t);
}

// ---------------------------------------------------------------- audio

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int sz = std::min(buffer.getNumSamples(), kMaxBlock);

    // CV, read once per block (±5 V = ±1.0)
    auto cv = [&](int ch) { return isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    const bool hold = val(params_.hold) > 0.5f;
    trip::Settings s;
    s.x = jlimit(0.0f, 1.0f, val(params_.x) + (hold ? 0.0f : cv(I_X)));
    s.y = jlimit(0.0f, 1.0f, val(params_.y) + (hold ? 0.0f : cv(I_Y)));
    s.spread = jlimit(0.0f, 1.0f, val(params_.spread) + cv(I_SPREAD));
    s.glide = val(params_.glide);
    s.speed = jlimit(0.25f, 2.0f, val(params_.speed) * std::exp2(cv(I_SPEED) * 5.0f));  // 1 V/oct
    s.drift = val(params_.drift);
    s.wander = val(params_.wander);
    s.level = val(params_.level);
    const float rotHz = jlimit(-1.0f, 1.0f, val(params_.rotate) + cv(I_ROTATE) * 0.5f);  // 5 V = +0.5 Hz
    s.width = val(params_.width);
    s.rear = val(params_.rear);
    s.filterOn = val(params_.filterOn) > 0.5f;
    s.mode = val(params_.mode);
    s.cutoff = jlimit(0.0f, 1.0f, val(params_.cutoff) + cv(I_CUTOFF) * 5.0f / 9.966f);  // 1 V/oct over 20 Hz..20 kHz
    s.res = jlimit(0.0f, 1.0f, val(params_.res) + cv(I_RES));
    s.drive = val(params_.drive);
    s.degrade.codec = jlimit(0.0f, 1.0f, val(params_.codec) + cv(I_CODEC));
    s.degrade.loss = jlimit(0.0f, 1.0f, val(params_.loss) + cv(I_LOSS));
    s.degrade.rate = jlimit(0, 4, int(val(params_.rate) + 0.5f));
    // runs whenever one of its knobs is up (all at 0: no latency, no CPU); the button bypasses it
    s.degrade.on = val(params_.degradeOn) > 0.5f &&
                   (s.degrade.codec > 0.001f || s.degrade.loss > 0.001f || s.degrade.rate > 0);
    s.degrade.mix = val(params_.dmix);

    // ---- clock for the room sync: Clock input (16ths) if patched, else MIDI clock if running
    if (midiStart_.exchange(false, std::memory_order_relaxed)) {
        clockSteps_ = 0.0;
        samplesSincePulse_ = 1e9;
        synced_ = false;  // re-anchor: a reset shouldn't make the room jump
    }
    const int ticks = midiClockTicks_.exchange(0, std::memory_order_relaxed);
    if (ticks > 0) samplesSinceMidiClock_ = 0;
    const bool midiRunning = samplesSinceMidiClock_ < int(sampleRate_ * 0.6f);
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);
    const int clock = isInputEnabled(I_CLOCK) ? 1 : midiRunning ? 2 : 0;
    activeClock_.store(clock, std::memory_order_relaxed);
    if (clock == 2 && ticks > 0) {
        if (samplesSincePulse_ < sampleRate_ * 4.0) pulseInterval_ = std::max(1.0, samplesSincePulse_ / ticks);
        clockSteps_ += ticks / 6.0;  // 24 ppqn -> 16ths
        samplesSincePulse_ = 0.0;
        pulseSteps_ = 1.0 / 6.0;
    }

    // ---- triggers and the clock input, sample by sample (before any output is written)
    const bool scan = isInputEnabled(I_JUMP) || isInputEnabled(I_SCATTER) || isInputEnabled(I_NEXTPACK) || clock == 1;
    if (scan) {
        for (int i = 0; i < sz; ++i) {
            if (isInputEnabled(I_JUMP) && edge(buffer.getSample(I_JUMP, i), jumpHigh_))
                jumpReq_.fetch_add(1, std::memory_order_relaxed);
            if (isInputEnabled(I_SCATTER) && edge(buffer.getSample(I_SCATTER, i), scatterHigh_)) engine_.scatter();
            if (isInputEnabled(I_NEXTPACK) && edge(buffer.getSample(I_NEXTPACK, i), nextHigh_))
                nextPackReq_.fetch_add(1, std::memory_order_relaxed);
            if (clock == 1 && edge(buffer.getSample(I_CLOCK, i), clockHigh_)) {
                if (samplesSincePulse_ < sampleRate_ * 4.0) pulseInterval_ = std::max(1.0, samplesSincePulse_);
                clockSteps_ += 1.0;
                samplesSincePulse_ = 0.0;
                pulseSteps_ = 1.0;
            }
            samplesSincePulse_ += 1.0;
        }
    } else {
        samplesSincePulse_ += sz;
    }

    // ---- room rotation: free (Rotate Hz) or one turn per N bars of the clock, Rotate's sign
    // giving the direction (0 = still)
    const int bars = kSyncBars[jlimit(0, 5, int(val(params_.sync) + 0.5f))];
    const float dir = std::fabs(rotHz) < 1e-4f ? 0.0f : (rotHz > 0.0f ? 1.0f : -1.0f);
    if (bars > 0 && clock != 0) {
        const double pos = clockSteps_ + pulseSteps_ * std::min(1.0, samplesSincePulse_ / pulseInterval_);
        const float raw = float(std::fmod(double(dir) * 360.0 * pos / (16.0 * bars), 360.0));
        if (!synced_ || bars != syncBars_ || dir != syncDir_) {  // start from where the room is
            syncOffset_ = engine_.rotation() - raw;
            synced_ = true;
            syncBars_ = bars;
            syncDir_ = dir;
        }
        engine_.setRotation(std::fmod(raw + syncOffset_ + 720.0f, 360.0f));
        s.rotate = 0.0f;
    } else {
        synced_ = false;
        s.rotate = rotHz;
    }

    engine_.set(s);
    float* outs[trip::kOuts] = { out_[0].data(), out_[1].data(), out_[2].data(), out_[3].data() };
    engine_.render(outs, sz);

    // ---- outputs (inputs are all read by now)
    for (int i = 0; i < sz; ++i) {
        const float fl = out_[0][size_t(i)], fr = out_[1][size_t(i)], rl = out_[2][size_t(i)],
                    rr = out_[3][size_t(i)];
        buffer.setSample(O_FL, i, fl);
        buffer.setSample(O_FR, i, fr);
        buffer.setSample(O_RL, i, rl);
        buffer.setSample(O_RR, i, rr);
        buffer.setSample(O_MIX_L, i, 0.7071f * (fl + rl));
        buffer.setSample(O_MIX_R, i, 0.7071f * (fr + rr));
    }
    for (int i = sz; i < buffer.getNumSamples(); ++i)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < O_MAX; ++o) buffer.setSample(o, i, 0.0f);
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
