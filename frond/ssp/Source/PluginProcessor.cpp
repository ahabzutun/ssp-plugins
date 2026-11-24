#include "PluginProcessor.h"
#include "FrondGL.h"

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "ssp/EditorHost.h"

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range (1.0 = 5 V)
constexpr float kTrigHysteresis = 0.1f;  // falls below this to re-arm

const char* kMidiInTag = "MIDI_IN";           // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";  // added here: reconnect by name
const char* kStateTag = "FROND_KIT";          // the loaded kit folder (outside the parameters)

// Span: note values, with triplets and dotted, in 16th steps
const StringArray kSpanNames{ "1/32", "1/16T", "1/16", "1/8T", "1/8", "3/16", "1/4T", "1/4", "3/8", "1/2", "1 bar", "2 bars" };
constexpr float kSpanSteps[] = { 0.5f, 2.0f / 3.0f, 1.0f, 4.0f / 3.0f, 2.0f, 3.0f, 8.0f / 3.0f, 4.0f, 6.0f, 8.0f, 16.0f, 32.0f };
constexpr int kSpanDefault = 7;
constexpr int kLockBars[] = { 0, 1, 2, 4, 8 };
// What one clock pulse is worth (MIDI clk, Clock in). Teletype's I2M.CLK sends one message per call.
const StringArray kUnitNames{ "24 ppqn", "1/32", "1/16", "1/8", "1/4" };
constexpr float kUnitSteps[] = { 1.0f / 6.0f, 0.5f, 1.0f, 2.0f, 4.0f };
// Snap grid
const StringArray kGridNames{ "1/32", "1/64", "1/16T", "1/32T" };
constexpr float kGridSteps[] = { 0.5f, 0.25f, 2.0f / 3.0f, 1.0f / 3.0f };

bool edge(float v, bool& high) {
    if (!high && v > kTrigThreshold) {
        high = true;
        return true;
    }
    if (high && v < kTrigHysteresis) high = false;
    return false;
}

// both edges: returns true when the level changed
bool level(float v, bool& high) {
    if (!high && v > kTrigThreshold) return high = true;
    if (high && v < kTrigHysteresis) {
        high = false;
        return true;
    }
    return false;
}

String slotId(int slot, const char* what) { return "sl" + String(slot + 1) + what; }

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    for (auto& o : out_) o.assign(kMaxBlock, 0.0f);
    events_.reserve(kMaxEvents);
    hits_.reserve(kMaxBlockHits);
    init();
    midiTransportInput(true);  // MIDI start / stop (off by default in the base class)

    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            if (mutateRequest_.exchange(false)) doMutate();
            if (undoRequest_.exchange(false)) doUndo();
            if (++tick % 5 == 0) releaseTriggers();
            if (tick % 100 == 0 && !quit_.load()) housekeeping();
        }
    });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h).
    // Kits arrive in milestone 5; until then there is nothing to load by name.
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
    hooks.skip = { "run", "gate", "spawn", "kickfire", "snarefire", "mutate", "undo" };  // transport and triggers
    stateLink_ = std::make_unique<StateLink>("frond", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    if (house_.joinable()) house_.join();
    if (maker_.joinable()) maker_.join();
    {
        std::lock_guard<std::mutex> l(loaderMutex_);
        if (loader_.joinable()) loader_.join();
    }
    delete pendingKit_.exchange(nullptr);
    for (auto& r : retired_) delete r.exchange(nullptr);
    delete activeKit_;
}

// ---- kits ----

String PluginProcessor::kitsRoot() { return "/media/BOOT/frond/kits"; }
String PluginProcessor::surgeKitsRoot() { return "/media/BOOT/surge/kits"; }
String PluginProcessor::samplesRoot() { return "/media/BOOT/samples"; }

PluginProcessor::KitInfo PluginProcessor::kitInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return info_;
}

PluginProcessor::MakeInfo PluginProcessor::makeInfo() {
    std::lock_guard<std::mutex> l(infoMutex_);
    return make_;
}

// A kit folder by name, directly in kitsRoot(); "" = built-in synths. False when there is no such kit.
bool PluginProcessor::loadKitByName(const String& name) {
    if (name.isEmpty()) {
        loadKitAsync({}, true);
        return true;
    }
    const File root(kitsRoot()), dir = root.getChildFile(name);
    if (!dir.isDirectory() || dir.getParentDirectory() != root) {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.status = "kit not found: " + name;
        return false;
    }
    loadKitAsync(dir.getFullPathName(), true);
    return true;
}

String PluginProcessor::uniqueKitName(String name) {
    name = name.retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 -_.()").trim();
    if (name.isEmpty() || name.startsWithChar('.')) name = "kit";
    const File root(kitsRoot());
    String unique = name;
    for (int k = 2; root.getChildFile(unique).exists(); ++k) unique = name + " " + String(k);
    return unique;
}

void PluginProcessor::loadKitAsync(const String& folder, bool setSources) {
    std::lock_guard<std::mutex> guard(loaderMutex_);
    if (loader_.joinable()) loader_.join();  // one load at a time; loads take well under a second
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.loading = true;
        info_.status = folder.isEmpty() ? String() : "loading " + File(folder).getFileName() + " ...";
    }
    loader_ = std::thread([this, folder, setSources] { loadKitJob(folder, setSources); });
}

void PluginProcessor::loadKitJob(String folder, bool setSources) {
    std::unique_ptr<kette::Kit> kit;
    std::string log;
    if (folder.isEmpty()) {
        kit = std::make_unique<kette::Kit>();
        kit->name = "built-in synths";
    } else {
        std::vector<std::string> names;
        for (const auto& f : File(folder).findChildFiles(File::findFiles, false, "*"))
            names.push_back(f.getFileName().toStdString());
        kit = kette::loadKit(folder.toStdString(), names, log);
        if (!File(folder).isDirectory()) log = "folder not found\n";
    }
    KitInfo done;
    done.name = String(kit->name);
    done.path = String(kit->path);
    bool has[frond::kSlots] = {};
    for (int s = 0; s < frond::kSlots; ++s) {
        has[s] = !kit->samples[size_t(s)].empty();
        done.sampleNames[s] = has[s] ? String(kit->samples[size_t(s)].name) : String("-");
    }
    done.status = String(log).trim();

    // free kits the audio thread has handed back, then publish the new one
    for (auto& slot : retired_) delete slot.exchange(nullptr, std::memory_order_acq_rel);
    delete pendingKit_.exchange(kit.release(), std::memory_order_acq_rel);  // one audio never picked up

    if (setSources) {
        const frond::Settings d;
        for (int s = 0; s < frond::kSlots; ++s) {
            auto& src = *params_.slots[size_t(s)].src;
            const int now = ival(src);
            int want = now;
            if (has[s]) want = frond::SRC_SAMPLE;
            else if (now == frond::SRC_SAMPLE) want = d.slots[size_t(s)].source;
            if (want != now) setParam(src, src.convertTo0to1(float(want)));
        }
    }
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_ = done;
    }
    if (stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
}

// audio thread
void PluginProcessor::applyPendingKit() {
    kette::Kit* k = pendingKit_.exchange(nullptr, std::memory_order_acq_rel);
    if (!k) return;
    engine_.stopSampleVoices();  // nothing may keep reading the old kit
    for (int s = 0; s < frond::kSlots; ++s)
        engine_.setSample(s, k->samples[size_t(s)].empty() ? nullptr : &k->samples[size_t(s)]);
    kette::Kit* old = activeKit_;
    activeKit_ = k;
    if (!old) return;
    // never free on the audio thread: park the old kit for the worker
    for (auto& slot : retired_) {
        kette::Kit* expected = nullptr;
        if (slot.compare_exchange_strong(expected, old, std::memory_order_acq_rel)) return;
    }
    // all slots full (several loads while audio was stalled): leak rather than block
}

bool PluginProcessor::importSurgeKitAsync(const String& surgeFolder) {
    if (surgeFolder.isEmpty() || making_.exchange(true)) return false;
    if (maker_.joinable()) maker_.join();
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ true, 0.0f, "importing " + File(surgeFolder).getFileName() + " ..." };
    }
    maker_ = std::thread([this, surgeFolder] { importJob(surgeFolder); });
    return true;
}

void PluginProcessor::importJob(String folder) {
    const File from(folder);
    std::vector<std::string> names;
    for (const auto& f : from.findChildFiles(File::findFiles, false, "*")) names.push_back(f.getFileName().toStdString());
    const auto plan = frond::planSurgeImport(names);
    const String name = uniqueKitName(from.getFileName());
    const File dest = File(kitsRoot()).getChildFile(name);
    bool ok = !plan.empty() && frond::makeDirs(dest.getFullPathName().toStdString());
    for (const auto& p : plan)
        ok = ok && frond::copyFile(from.getChildFile(String(p.from)).getFullPathName().toStdString(),
                                   dest.getChildFile(String(p.to)).getFullPathName().toStdString());
    finishMake(ok ? "imported " + name + " (" + String(int(plan.size())) + " samples)"
                  : "failed: could not import " + from.getFileName(),
               ok, dest.getFullPathName());
}

bool PluginProcessor::makeKitAsync(const StringArray& files, MakeMode mode) {
    if (files.isEmpty() || making_.exchange(true)) return false;
    if (maker_.joinable()) maker_.join();
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ true, 0.0f, "starting ..." };
    }
    maker_ = std::thread([this, files, mode] { makeKitJob(files, mode); });
    return true;
}

void PluginProcessor::makeKitJob(StringArray files, MakeMode mode) {
    // name: the folder the files came from, or the first file
    const File first(files[0]);
    bool sameFolder = true;
    for (const auto& f : files) sameFolder &= File(f).getParentDirectory() == first.getParentDirectory();
    String base = files.size() == 1 ? first.getFileNameWithoutExtension()
                  : sameFolder      ? first.getParentDirectory().getFileName()
                                    : first.getFileNameWithoutExtension() + " mix";
    const String name = uniqueKitName((mode == MAKE_MICRO ? "micro " : "") + base);
    const File dest = File(kitsRoot()).getChildFile(name);
    std::vector<std::string> paths;
    for (const auto& f : files) paths.push_back(f.toStdString());
    auto progress = [this](float p, const std::string& what) {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_.progress = p;
        make_.status = String(what);
    };

    if (mode == MAKE_MICRO) {
        const auto r = frond::microChop(paths, dest.getFullPathName().toStdString(), progress);
        if (!r.ok) {
            finishMake("failed: " + String(r.error), false, {});
            return;
        }
        // kick and snare: from the kit loaded now, if it has them
        const String cur = kitInfo().path;
        if (cur.isNotEmpty()) {
            std::vector<std::string> names;
            for (const auto& f : File(cur).findChildFiles(File::findFiles, false, "*"))
                names.push_back(f.getFileName().toStdString());
            const auto slots = kette::assignKitFiles(names);
            for (int s = 0; s < 2; ++s)
                if (!slots[size_t(s)].empty())
                    frond::copyFile(File(cur).getChildFile(String(slots[size_t(s)])).getFullPathName().toStdString(),
                                    dest.getChildFile(String(slots[size_t(s)])).getFullPathName().toStdString());
        }
        String status = "made " + name + ": 6 grains from " + String(r.candidates) + " attacks";
        if (!r.error.empty()) status << "  (" << String(r.error).trim() << ")";
        finishMake(status, true, dest.getFullPathName());
        return;
    }

    // drums: Surge's kit maker into a scratch folder, then reordered for Frond
    const File tmp = File(kitsRoot()).getChildFile(".make-tmp");
    tmp.deleteRecursively();
    const auto r = kette::buildKit(paths, tmp.getFullPathName().toStdString(), progress);
    if (!r.ok) {
        tmp.deleteRecursively();
        finishMake("failed: " + String(r.error).trim().replaceCharacters("\n", ";"), false, {});
        return;
    }
    std::vector<std::string> names;
    for (const auto& f : tmp.findChildFiles(File::findFiles, false, "*")) names.push_back(f.getFileName().toStdString());
    const auto plan = frond::planSurgeImport(names);
    bool ok = frond::makeDirs(dest.getFullPathName().toStdString());
    for (const auto& p : plan)
        ok = ok && frond::copyFile(tmp.getChildFile(String(p.from)).getFullPathName().toStdString(),
                                   dest.getChildFile(String(p.to)).getFullPathName().toStdString());
    tmp.deleteRecursively();
    String status = ok ? "made " + name + ": " + String(r.hits) + (r.hits == 1 ? " hit" : " hits") : "failed: could not write " + name;
    if (ok && r.candidates > r.hits) status << " chosen from " << r.candidates;
    finishMake(status, ok, dest.getFullPathName());
}

void PluginProcessor::finishMake(const String& status, bool ok, const String& dir) {
    fprintf(stderr, "frond: %s\n", status.toRawUTF8());
    if (ok) loadKitJob(dir, true);  // load it straight away, on this thread
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        make_ = MakeInfo{ false, 1.0f, status };
    }
    making_.store(false);
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& v)
    : run(*v.getParameter(ID::run)),
      gate(*v.getParameter(ID::gate)),
      spawn(*v.getParameter(ID::spawn)),
      kickFire(*v.getParameter(ID::kickfire)),
      snareFire(*v.getParameter(ID::snarefire)),
      kHits(*v.getParameter(ID::k_hits)),
      kRot(*v.getParameter(ID::k_rot)),
      kChance(*v.getParameter(ID::k_chance)),
      kDrift(*v.getParameter(ID::k_drift)),
      sHits(*v.getParameter(ID::s_hits)),
      sRot(*v.getParameter(ID::s_rot)),
      sChance(*v.getParameter(ID::s_chance)),
      sDrift(*v.getParameter(ID::s_drift)),
      kVel(*v.getParameter(ID::k_vel)),
      sVel(*v.getParameter(ID::s_vel)),
      kAnchor(*v.getParameter(ID::k_anchor)),
      sAnchor(*v.getParameter(ID::s_anchor)),
      spawnFrom(*v.getParameter(ID::spawnfrom)),
      span(*v.getParameter(ID::span)),
      split(*v.getParameter(ID::split)),
      depth(*v.getParameter(ID::depth)),
      branch(*v.getParameter(ID::branch)),
      bDecay(*v.getParameter(ID::bdecay)),
      lean(*v.getParameter(ID::lean)),
      jitter(*v.getParameter(ID::jitter)),
      ratio(*v.getParameter(ID::ratio)),
      swing(*v.getParameter(ID::swing)),
      pSpread(*v.getParameter(ID::pspread)),
      leaves(*v.getParameter(ID::leaves)),
      vMap(*v.getParameter(ID::vmap)),
      oneSlot(*v.getParameter(ID::oneslot)),
      bLevel(*v.getParameter(ID::blevel)),
      level(*v.getParameter(ID::level)),
      spread(*v.getParameter(ID::spread)),
      distance(*v.getParameter(ID::distance)),
      rotBars(*v.getParameter(ID::rotbars)),
      rotOffset(*v.getParameter(ID::rotoffset)),
      rotMode(*v.getParameter(ID::rotmode)),
      rotHz(*v.getParameter(ID::rothz)),
      rootAngle(*v.getParameter(ID::rootangle)),
      baseSpread(*v.getParameter(ID::basespread)),
      speed(*v.getParameter(ID::speed)),
      fine(*v.getParameter(ID::fine)),
      speedTarget(*v.getParameter(ID::speedtarget)),
      gateMode(*v.getParameter(ID::gatemode)),
      quantise(*v.getParameter(ID::quantise)),
      choke(*v.getParameter(ID::choke)),
      outMode(*v.getParameter(ID::outmode)),
      lock(*v.getParameter(ID::lock)),
      seed(*v.getParameter(ID::seed)),
      baseSeed(*v.getParameter(ID::baseseed)),
      clockSrc(*v.getParameter(ID::clocksrc)),
      bpm(*v.getParameter(ID::bpm)),
      clkIn(*v.getParameter(ID::clkin)),
      fixedCc(*v.getParameter(ID::fixedcc)),
      crush(*v.getParameter(ID::crush)),
      decimate(*v.getParameter(ID::decimate)),
      drive(*v.getParameter(ID::drive)),
      filter(*v.getParameter(ID::filter)),
      cCrush(*v.getParameter(ID::c_crush)),
      cDecim(*v.getParameter(ID::c_decim)),
      cDrive(*v.getParameter(ID::c_drive)),
      cFilter(*v.getParameter(ID::c_filter)),
      depthLink(*v.getParameter(ID::depthlink)),
      throwPct(*v.getParameter(ID::throwpct)),
      baseDrive(*v.getParameter(ID::basedrive)),
      baseCrush(*v.getParameter(ID::basecrush)),
      mutAmt(*v.getParameter(ID::mutamt)),
      mutate(*v.getParameter(ID::mutate)),
      undo(*v.getParameter(ID::undo)),
      sync(*v.getParameter(ID::sync)),
      midiClk(*v.getParameter(ID::midiclk)),
      kLen(*v.getParameter(ID::k_len)),
      sLen(*v.getParameter(ID::s_len)),
      bSwing(*v.getParameter(ID::bswing)),
      flam(*v.getParameter(ID::flam)),
      lDrag(*v.getParameter(ID::ldrag)),
      snap(*v.getParameter(ID::snap)),
      snapGrid(*v.getParameter(ID::snapgrid)),
      kNote(*v.getParameter(ID::knote)),
      sNote(*v.getParameter(ID::snote)) {
    for (int i = 0; i < frond::kSlots; ++i) {
        auto& sp = slots[size_t(i)];
        sp.src = v.getParameter(slotId(i, "src"));
        sp.pitch = v.getParameter(slotId(i, "pitch"));
        sp.decay = v.getParameter(slotId(i, "decay"));
        sp.ctrl = v.getParameter(slotId(i, "ctrl"));
        sp.level = v.getParameter(slotId(i, "level"));
    }
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    const frond::Settings d;  // the engine's defaults
    auto F = [&](const String& id, const String& name, float lo, float hi, float def, float inc = 0.0f) {
        if (inc > 0.0f)
            params.add(std::make_unique<BaseFloatParameter>(id, name, lo, hi, def, inc));
        else
            params.add(std::make_unique<BaseFloatParameter>(id, name, lo, hi, def));
    };
    auto I = [&](const String& id, const String& name, int lo, int hi, int def) {
        params.add(std::make_unique<BaseIntParameter>(id, name, float(lo), float(hi), float(def)));
    };
    auto C = [&](const String& id, const String& name, const StringArray& choices, int def) {
        params.add(std::make_unique<BaseChoiceParameter>(id, name, choices, def));
    };
    const StringArray offOn{ "off", "on" };

    // soft buttons; triggers set a request flag in their callback (a press can be shorter than a
    // block) and the housekeeping thread releases them
    // Triggers are 0..1 (not on/off): a MIDI-learned CC fires them on its rising edge with its
    // value as the velocity, however soft. The housekeeping thread sets them back to 0.
    auto trigger = [&](const char* id, const char* name, std::atomic<float>& last, std::atomic<float>* request,
                       std::atomic<bool>* flag) {
        params.add(std::make_unique<BaseFloatParameter>(id, name, 0.0f, 1.0f, 0.0f, [&last, request, flag](const String&, float v) {
            const float before = last.exchange(v);
            if (v > 0.01f && before <= 0.01f) {
                if (request) request->store(v);
                if (flag) flag->store(true);
            }
        }));
    };
    params.add(std::make_unique<BaseBoolParameter>(ID::run, "Run", false));
    params.add(std::make_unique<BaseFloatParameter>(ID::gate, "Gate", 0.0f, 1.0f, 0.0f));  // high above 0.01
    trigger(ID::spawn, "Spawn", lastSpawn_, &spawnRequest_, nullptr);
    trigger(ID::kickfire, "Kick", lastKick_, &kickRequest_, nullptr);
    trigger(ID::snarefire, "Snare", lastSnare_, &snareRequest_, nullptr);

    I(ID::k_hits, "Kick hits", 0, 16, d.kick.hits);
    I(ID::k_rot, "Kick rotate", 0, 15, d.kick.rotate);
    F(ID::k_chance, "Kick chance", 0.0f, 1.0f, d.kick.chance);
    F(ID::k_drift, "Kick drift ms", 0.0f, 30.0f, d.kick.driftMs, 0.5f);
    I(ID::s_hits, "Snare hits", 0, 16, d.snare.hits);
    I(ID::s_rot, "Snare rotate", 0, 15, d.snare.rotate);
    F(ID::s_chance, "Snare chance", 0.0f, 1.0f, d.snare.chance);
    F(ID::s_drift, "Snare drift ms", 0.0f, 30.0f, d.snare.driftMs, 0.5f);
    F(ID::k_vel, "Kick vel range", 0.0f, 1.0f, d.kick.velRange);
    F(ID::s_vel, "Snare vel range", 0.0f, 1.0f, d.snare.velRange);
    C(ID::k_anchor, "Kick anchor", offOn, d.kick.anchor ? 1 : 0);
    C(ID::s_anchor, "Snare anchor", offOn, d.snare.anchor ? 1 : 0);

    C(ID::spawnfrom, "Spawn from", { "kick+snare", "kick", "snare", "grid", "gate" }, int(d.spawn));
    C(ID::span, "Span", kSpanNames, kSpanDefault);
    C(ID::split, "Split", { "2", "3", "5", "mixed" }, int(d.split));
    I(ID::depth, "Depth", 1, frond::kMaxDepth, d.depth);
    F(ID::branch, "Branch", 0.0f, 1.0f, d.branch);
    F(ID::bdecay, "Decay", 0.3f, 1.0f, d.decay);
    F(ID::lean, "Lean", -1.0f, 1.0f, d.lean);
    F(ID::jitter, "Jitter ms", 0.0f, 20.0f, d.jitterMs, 0.1f);
    F(ID::ratio, "Ratio st", 0.0f, 12.0f, d.ratio, 0.5f);
    F(ID::swing, "Swing", 0.0f, 0.75f, d.swing);
    F(ID::pspread, "Pitch spread", 0.0f, 24.0f, d.pitchSpread, 0.5f);
    C(ID::leaves, "Leaves only", offOn, d.leavesOnly ? 1 : 0);
    C(ID::vmap, "Voice map", { "by level", "scatter", "one" }, int(d.voiceMap));
    I(ID::oneslot, "One slot", 3, frond::kSlots, d.oneSlot + 1);
    F(ID::blevel, "Burst level", 0.0f, 1.5f, d.burstLevel);
    F(ID::level, "Level", 0.0f, 1.5f, d.level);

    F(ID::spread, "Spread", 0.0f, 1.0f, d.spread);
    F(ID::distance, "Distance", -1.0f, 1.0f, d.distance);
    I(ID::rotbars, "Rotate bars", 1, 16, d.rotateBars);
    F(ID::rotoffset, "Room angle", 0.0f, 1.0f, d.rotateOffset);
    C(ID::rotmode, "Rotate", { "sync", "free" }, d.rotateSync ? 0 : 1);
    F(ID::rothz, "Rotate Hz", 0.0f, 2.0f, d.rotateHz, 0.01f);
    C(ID::rootangle, "Root angle", { "kick front", "random" }, int(d.rootAngle));
    F(ID::basespread, "Base spread", 0.0f, 1.0f, d.baseSpread);

    {
        StringArray speeds;
        for (const char* s : frond::kSpeedNames) speeds.add(s);
        C(ID::speed, "Speed", speeds, d.speedStep);
    }
    F(ID::fine, "Fine", -0.5f, 0.5f, d.fine);
    C(ID::speedtarget, "Speed acts on", { "both", "bursts" }, d.speedFractalOnly ? 1 : 0);
    C(ID::gatemode, "Gate mode", { "hold", "toggle", "spawn", "duck" }, int(d.gateMode));
    C(ID::quantise, "Stop at", { "now", "beat", "bar" }, int(d.quantise));
    C(ID::choke, "Choke", offOn, d.choke ? 1 : 0);
    C(ID::outmode, "Output", { "quad", "stereo" }, d.stereo ? 1 : 0);
    C(ID::lock, "Lock", { "off", "1 bar", "2 bars", "4 bars", "8 bars" }, 0);
    I(ID::seed, "Seed", 1, 9999, int(d.seed));
    I(ID::baseseed, "Base seed", 1, 9999, int(d.baseSeed));
    C(ID::clocksrc, "Clock", { "auto", "internal", "clock in", "midi" }, 0);
    F(ID::bpm, "Int BPM", 40.0f, 300.0f, 120.0f, 0.5f);
    C(ID::clkin, "Clock in", kUnitNames, 2);
    C(ID::fixedcc, "Fixed CC", offOn, 1);

    StringArray sources;
    for (int s = 0; s < frond::SRC_COUNT; ++s) sources.add(frond::sourceName(frond::Source(s)));
    for (int i = 0; i < frond::kSlots; ++i) {
        const auto& sl = d.slots[size_t(i)];
        const String n = "S" + String(i + 1) + " ";
        C(slotId(i, "src"), n + "source", sources, int(sl.source));
        F(slotId(i, "pitch"), n + "pitch", -24.0f, 24.0f, sl.pitch, 0.5f);
        F(slotId(i, "decay"), n + "decay s", 0.005f, 2.0f, sl.decay, 0.005f);
        F(slotId(i, "ctrl"), n + "ctrl", 0.0f, 1.0f, sl.ctrl);
        F(slotId(i, "level"), n + "level", 0.0f, 1.5f, sl.level);
    }
    F(ID::crush, "Crush", 0.0f, 1.0f, d.crush);
    F(ID::decimate, "Decimate", 0.0f, 1.0f, d.decimate);
    F(ID::drive, "Drive", 0.0f, 1.0f, d.drive);
    F(ID::filter, "Filter", 0.0f, 1.0f, d.filter);
    F(ID::c_crush, "Crush %", 0.0f, 1.0f, d.crushChance);
    F(ID::c_decim, "Decimate %", 0.0f, 1.0f, d.decimateChance);
    F(ID::c_drive, "Drive %", 0.0f, 1.0f, d.driveChance);
    F(ID::c_filter, "Filter %", 0.0f, 1.0f, d.filterChance);
    F(ID::depthlink, "Depth link", 0.0f, 1.0f, d.depthLink);
    F(ID::throwpct, "Throw %", 0.0f, 1.0f, d.throwChance);
    F(ID::basedrive, "Base drive", 0.0f, 1.0f, d.baseDrive);
    F(ID::basecrush, "Base crush", 0.0f, 1.0f, d.baseCrush);
    F(ID::mutamt, "Mutate amount", 0.0f, 1.0f, 0.3f);
    trigger(ID::mutate, "Mutate", lastMutate_, nullptr, &mutateRequest_);
    trigger(ID::undo, "Undo", lastUndo_, nullptr, &undoRequest_);

    C(ID::sync, "Sync", { "locked", "free" }, SYNC_LOCKED);
    C(ID::midiclk, "MIDI clk", kUnitNames, 0);
    I(ID::k_len, "Kick length", 1, frond::kMaxPatternLength, d.kick.length);
    I(ID::s_len, "Snare length", 1, frond::kMaxPatternLength, d.snare.length);
    F(ID::bswing, "Swing", 0.0f, 0.6f, d.baseSwing, 0.01f);
    F(ID::flam, "Flam ms", -30.0f, 30.0f, d.flamMs, 0.5f);
    F(ID::ldrag, "Level drag ms", -10.0f, 10.0f, d.levelDragMs, 0.1f);
    F(ID::snap, "Snap", 0.0f, 1.0f, d.snap, 0.01f);
    C(ID::snapgrid, "Snap grid", kGridNames, 0);
    I(ID::knote, "Kick note", 0, 127, N_KICK);
    I(ID::snote, "Snare note", 0, 127, N_SNARE);
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "Clock", "Reset", "Run", "Gate", "Spawn", "Kick", "Snare",
                                        "Speed CV", "Branch CV", "Depth CV", "Rotate CV", "Mutate", "FX CV" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Mix FL", "Mix FR", "Mix RL", "Mix RR", "Kick", "Snare",
                                        "Frac FL", "Frac FR", "Frac RL", "Frac RR", "Throw L", "Throw R",
                                        "Trig kick", "Trig snare", "Trig frac", "Activity" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    cpuMeter_.prepare(newSampleRate);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));  // 5 ms trigger pulses
    activityMul_ = std::exp(-1.0f / (0.3f * sampleRate_));  // 300 ms fall
}

// ---- from other threads (MIDI thread, UI) ----

void PluginProcessor::setParam(RangedAudioParameter& p, float normalised) {
    normalised = jlimit(0.0f, 1.0f, normalised);
    if (std::fabs(p.getValue() - normalised) < 1e-6f) return;
    p.beginChangeGesture();
    p.setValueNotifyingHost(normalised);
    p.endChangeGesture();
}

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    const bool ours = midiChannel() == 0 || message.getChannel() == midiChannel();
    if (ours && message.isController() && ival(params_.fixedCc) == 1)
        handleCc(message.getControllerNumber(), message.getControllerValue());
    if (ours && message.isNoteOnOrOff())
        queueNote(message.getNoteNumber(), message.isNoteOn() ? message.getVelocity() : 0);
    BaseProcessor::handleIncomingMidiMessage(source, message);  // MIDI learn, notes, clock
}

// The fixed CCs set the parameters themselves, so the screen and saved state follow.
void PluginProcessor::handleCc(int cc, int value) {
    auto& p = params_;
    const float n = float(value) / 127.0f;
    auto choice = [](RangedAudioParameter& param, int count, int v) {
        return param.convertTo0to1(float(std::min(count - 1, v * count / 128)));
    };
    switch (cc) {
        case CC_SPEED: setParam(p.speed, choice(p.speed, frond::kSpeedCount, value)); break;
        case CC_FINE: setParam(p.fine, n); break;
        case CC_BRANCH: setParam(p.branch, n); break;
        case CC_DEPTH: setParam(p.depth, p.depth.convertTo0to1(float(1 + std::min(5, value * 6 / 128)))); break;
        case CC_CHANCE:
            setParam(p.kChance, n);
            setParam(p.sChance, n);
            break;
        case CC_ROTATE: setParam(p.rotOffset, n); break;
        case CC_CRUSH: setParam(p.crush, n); break;
        case CC_DRIVE: setParam(p.drive, n); break;
        default: break;
    }
}

// Notes are taken in handleIncomingMidiMessage, whether or not the SSP's "note input" is on
// (it is off by default); this hook would see them a second time.
void PluginProcessor::midiNoteInput(unsigned, unsigned) {}

void PluginProcessor::queueNote(int note, int velocity) {
    // note offs too (velocity 0): the gate note is held
    const uint32_t w = noteWrite_.load(std::memory_order_relaxed);
    noteFifo_[w % kNoteFifo].store((uint32_t(note & 0x7f) << 8) | uint32_t(velocity & 0x7f), std::memory_order_relaxed);
    noteWrite_.store(w + 1, std::memory_order_release);
}

void PluginProcessor::onMidiClock(double) { midiClockTicks_.fetch_add(1, std::memory_order_relaxed); }
void PluginProcessor::onMidiStart(double) { midiStart_.store(true, std::memory_order_relaxed); }
void PluginProcessor::onMidiStop(double) { midiStop_.store(true, std::memory_order_relaxed); }

void PluginProcessor::releaseTriggers() {
    for (auto* p : { &params_.spawn, &params_.kickFire, &params_.snareFire, &params_.mutate, &params_.undo })
        if (p->getValue() > 0.0f) setParam(*p, 0.0f);
    // RUN mirrors the transport, which notes, inputs and MIDI start/stop also change
    const bool want = uiWantRun_.load(std::memory_order_relaxed);
    if ((params_.run.getValue() > 0.5f) != want) setParam(params_.run, want ? 1.0f : 0.0f);
}

PluginProcessor::UiState PluginProcessor::uiState() const {
    UiState u;
    u.running = uiRunning_.load(std::memory_order_relaxed);
    u.fractalOn = uiFractalOn_.load(std::memory_order_relaxed);
    u.gate = uiGate_.load(std::memory_order_relaxed);
    u.waiting = uiWaiting_.load(std::memory_order_relaxed);
    u.locked = uiLocked_.load(std::memory_order_relaxed);
    u.pos = uiPos_.load(std::memory_order_relaxed);
    u.rotation = uiRotation_.load(std::memory_order_relaxed);
    u.speed = uiSpeed_.load(std::memory_order_relaxed);
    u.bpm = uiBpm_.load(std::memory_order_relaxed);
    u.voices = uiVoices_.load(std::memory_order_relaxed);
    u.clock = activeClock_.load(std::memory_order_relaxed);
    u.kicks = uiKicks_.load(std::memory_order_relaxed);
    u.snares = uiSnares_.load(std::memory_order_relaxed);
    u.fractal = uiFractal_.load(std::memory_order_relaxed);
    u.undo = uiUndo_.load(std::memory_order_relaxed);
    u.lockBars = uiLock_.load(std::memory_order_relaxed);
    u.seed = uiSeed_.load(std::memory_order_relaxed);
    u.speedStep = uiSpeedStep_.load(std::memory_order_relaxed);
    u.seconds = uiSeconds_.load(std::memory_order_relaxed);
    return u;
}

int PluginProcessor::copyUiHits(UiHit* out, int max) const {
    const uint32_t w = uiHitWrite_.load(std::memory_order_acquire);
    const int n = int(std::min<uint32_t>({ uint32_t(max), w, uint32_t(kUiHits) }));
    for (int i = 0; i < n; ++i) out[i] = uiHits_[(w - uint32_t(n) + uint32_t(i)) % kUiHits];
    return n;
}

// ---- mutate / undo (housekeeping thread) ----

frond::Genome PluginProcessor::readGenome() {
    auto& p = params_;
    frond::Genome g;
    g.seed = uint32_t(ival(p.seed));
    g.split = ival(p.split);
    g.depth = ival(p.depth);
    g.branch = val(p.branch);
    g.lean = val(p.lean);
    g.ratio = val(p.ratio);
    g.crushChance = val(p.cCrush);
    g.decimateChance = val(p.cDecim);
    g.driveChance = val(p.cDrive);
    g.filterChance = val(p.cFilter);
    return g;
}

void PluginProcessor::writeGenome(const frond::Genome& g) {
    auto& p = params_;
    auto set = [](RangedAudioParameter& param, float v) { setParam(param, param.convertTo0to1(v)); };
    set(p.seed, float(g.seed));
    set(p.split, float(g.split));
    set(p.depth, float(g.depth));
    set(p.branch, g.branch);
    set(p.lean, g.lean);
    set(p.ratio, g.ratio);
    set(p.cCrush, g.crushChance);
    set(p.cDecim, g.decimateChance);
    set(p.cDrive, g.driveChance);
    set(p.cFilter, g.filterChance);
}

void PluginProcessor::doMutate() {
    std::lock_guard<std::mutex> l(undoLock_);
    const frond::Genome now = readGenome();
    undo_.push(now);
    writeGenome(frond::mutate(now, val(params_.mutAmt), frond::mixKey(now.seed, ++mutations_, uint32_t(Time::getMillisecondCounter()))));
    uiUndo_.store(undo_.size());
}

void PluginProcessor::doUndo() {
    std::lock_guard<std::mutex> l(undoLock_);
    frond::Genome g;
    if (undo_.pop(g)) writeGenome(g);
    uiUndo_.store(undo_.size());
}

// ---- state ----

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute(kStateTag, kitInfo().path);  // the loaded kit's folder, "" = built-in synths
    std::lock_guard<std::mutex> l(undoLock_);
    xml->setAttribute("FROND_UNDO", String(undo_.serialise()));
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    loadKitAsync(xml->getStringAttribute(kStateTag), false);  // the preset's sources stay as saved
    std::lock_guard<std::mutex> l(undoLock_);
    undo_.deserialise(xml->getStringAttribute("FROND_UNDO").toStdString());
    uiUndo_.store(undo_.size());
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
    noGl_.store(File("/tmp/frond-nogl").exists(), std::memory_order_relaxed);
    if (File("/tmp/frond-debug").exists()) writeDebugState();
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

// From a shell on the SSP: touch /tmp/frond-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    static const char* clocks[] = { "auto", "internal", "clock in", "midi" };
    const UiState u = uiState();
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "audio blocks " << int(audioBlocks()) << "\n";
    t << "running " << int(u.running) << "  want run " << int(uiWantRun_.load()) << "  bar "
      << int(u.pos / frond::kStepsPerBar) + 1 << " step " << int(std::fmod(u.pos, 16.0)) + 1 << "\n";
    t << "clock " << clocks[jlimit(0, 3, u.clock)] << "  bpm " << String(u.bpm, 1) << "  speed x"
      << String(u.speed, 2) << "\n";
    t << "gate " << int(u.gate) << "  bursts on " << int(u.fractalOn) << "  voices " << u.voices
      << "  room " << String(u.rotation, 3) << " turn\n";
    t << "screen: " << int(uiFrames_.exchange(0) / 2) << " frames/s, " << (uiGpu_.load() ? "GPU" : "CPU") << ", "
      << String(uiDrawMs_.load(), 2) << " ms Frond, " << String(uiRenderMs_.load(), 2) << " ms whole repaint\n";
    {
        auto& f = frameStats();
        t << "host per 2 s: renderToImage " << f.calls.exchange(0) << " (painted " << f.painted.exchange(0)
          << ", forced " << f.forced.exchange(0) << ")  visibilityChanged " << f.visCalls.exchange(0)
          << "  draw " << f.draws.exchange(0) << " (to Frond " << f.passed.exchange(0) << ")\n";
    }
    t << "hits total: kick " << int(u.kicks) << " snare " << int(u.snares) << " fractal " << int(u.fractal) << "\n";
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiInName_ << ")  channel " << midiChannel()
      << "  clock input " << int(midiClockInput()) << "  fixed CC " << ival(params_.fixedCc) << "\n";
    File("/tmp/frond-state.txt").replaceWithText(t);
}

// ---- audio ----

frond::Settings PluginProcessor::buildSettings(float speedCv, float branchCv, float depthCv, float rotateCv,
                                               float fxCv) {
    auto& p = params_;
    frond::Settings s;
    s.kick = { ival(p.kHits), ival(p.kRot), val(p.kChance), ival(p.kAnchor) == 1, val(p.kDrift), val(p.kVel), ival(p.kLen) };
    s.snare = { ival(p.sHits), ival(p.sRot), val(p.sChance), ival(p.sAnchor) == 1, val(p.sDrift), val(p.sVel), ival(p.sLen) };
    s.baseSwing = val(p.bSwing);
    s.flamMs = val(p.flam);
    s.levelDragMs = val(p.lDrag);
    s.snap = val(p.snap);
    s.snapGrid = kGridSteps[jlimit(0, 3, ival(p.snapGrid))];
    s.spawn = frond::Spawn(jlimit(0, 4, ival(p.spawnFrom)));
    s.span = kSpanSteps[jlimit(0, kSpanNames.size() - 1, ival(p.span))];
    s.split = frond::Split(jlimit(0, 3, ival(p.split)));
    s.depth = jlimit(1, frond::kMaxDepth, ival(p.depth) + int(std::lround(depthCv * 5.0f)));  // 1 V per level
    s.branch = jlimit(0.0f, 1.0f, val(p.branch) + branchCv);                                // 5 V = full
    s.leavesOnly = ival(p.leaves) == 1;
    s.decay = val(p.bDecay);
    s.ratio = val(p.ratio);
    s.lean = val(p.lean);
    s.jitterMs = val(p.jitter);
    s.swing = val(p.swing);
    s.voiceMap = frond::VoiceMap(jlimit(0, 2, ival(p.vMap)));
    s.oneSlot = ival(p.oneSlot) - 1;
    s.pitchSpread = val(p.pSpread);
    s.burstLevel = val(p.bLevel);
    s.rootAngle = frond::RootAngle(jlimit(0, 1, ival(p.rootAngle)));
    s.spread = val(p.spread);
    s.distance = val(p.distance);
    s.rotateSync = ival(p.rotMode) == 0;
    s.rotateBars = ival(p.rotBars);
    s.rotateHz = val(p.rotHz);
    s.rotateOffset = val(p.rotOffset) + rotateCv;  // 5 V = one turn
    s.baseSpread = val(p.baseSpread);
    s.stereo = ival(p.outMode) == 1;
    s.speedStep = jlimit(0, frond::kSpeedCount - 1, ival(p.speed) + int(std::lround(speedCv * 5.0f)));  // 1 V per step
    s.fine = val(p.fine);
    s.speedFractalOnly = ival(p.speedTarget) == 1;
    s.gateMode = frond::GateMode(jlimit(0, 3, ival(p.gateMode)));
    s.choke = ival(p.choke) == 1;
    s.quantise = frond::Quantise(jlimit(0, 2, ival(p.quantise)));
    s.lockBars = kLockBars[jlimit(0, 4, ival(p.lock))];
    s.seed = uint32_t(ival(p.seed));
    s.baseSeed = uint32_t(ival(p.baseSeed));
    s.level = val(p.level);
    const float fxScale = jlimit(0.0f, 2.0f, 1.0f + fxCv);  // +5 V doubles every amount, -5 V turns them off
    s.crush = jlimit(0.0f, 1.0f, val(p.crush) * fxScale);
    s.decimate = jlimit(0.0f, 1.0f, val(p.decimate) * fxScale);
    s.drive = jlimit(0.0f, 1.0f, val(p.drive) * fxScale);
    s.filter = jlimit(0.0f, 1.0f, val(p.filter) * fxScale);
    s.crushChance = val(p.cCrush);
    s.decimateChance = val(p.cDecim);
    s.driveChance = val(p.cDrive);
    s.filterChance = val(p.cFilter);
    s.depthLink = val(p.depthLink);
    s.throwChance = val(p.throwPct);
    s.baseDrive = val(p.baseDrive);
    s.baseCrush = val(p.baseCrush);
    for (int i = 0; i < frond::kSlots; ++i) {
        const auto& sp = p.slots[size_t(i)];
        auto& sl = s.slots[size_t(i)];
        sl.source = frond::Source(jlimit(0, int(frond::SRC_COUNT) - 1, ival(*sp.src)));
        sl.pitch = val(*sp.pitch);
        sl.decay = val(*sp.decay);
        sl.ctrl = val(*sp.ctrl);
        sl.level = val(*sp.level);
    }
    return s;
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int sz = std::min(buffer.getNumSamples(), kMaxBlock);

    events_.clear();
    hits_.clear();
    auto addEvent = [this](int offset, BlockEvent::Kind kind, float a = 0.0f, double b = 0.0) {
        if (int(events_.size()) < kMaxEvents) events_.push_back(BlockEvent{ offset, kind, a, b });
    };
    auto setGate = [this] {
        const bool g = gateInHigh_ || gateNote_ || params_.gate.getValue() > 0.01f;
        if (g == gateAll_) return;
        gateAll_ = g;
        engine_.gate(g);
    };

    // CV, read once per block (±5 V = ±1.0)
    auto cv = [&](int ch) { return isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    applyPendingKit();
    if (const int a = auditionSlot_.exchange(0)) engine_.audition(a - 1, 0.9f);
    const frond::Settings settings = buildSettings(cv(I_SPEED), cv(I_BRANCH), cv(I_DEPTH), cv(I_ROTATE), cv(I_FX));
    engine_.set(settings);

    // transport: STOP, the RUN button, MIDI start / stop
    if (stopRequest_.exchange(false)) {
        wantRun_ = false;
        engine_.stopNow();
    }
    const bool runParam = params_.run.getValue() > 0.5f;
    if (runParam != lastRunParam_) {
        lastRunParam_ = runParam;
        if (runParam != wantRun_) {
            wantRun_ = runParam;
            engine_.setRunning(wantRun_);
        }
    }
    if (midiStart_.exchange(false)) {
        engine_.reset();  // locked: starts on the first tick that follows
        wantRun_ = true;
        engine_.setRunning(true);
        midiHaveFirst_ = false;
        midiAccSamples_ = midiAccSteps_ = 0.0;
    }
    if (midiStop_.exchange(false)) {
        wantRun_ = false;
        engine_.setRunning(false);
    }

    // MIDI notes, at the start of the block
    const uint32_t w = noteWrite_.load(std::memory_order_acquire);
    if (w - noteRead_ > uint32_t(kNoteFifo)) noteRead_ = w - kNoteFifo;
    for (; noteRead_ != w; ++noteRead_) {
        const uint32_t v = noteFifo_[noteRead_ % kNoteFifo].load(std::memory_order_relaxed);
        const int note = int(v >> 8), vel = int(v & 0x7f);
        const float fv = float(vel) / 127.0f;
        if (note == ival(params_.kNote)) {
            if (vel) addEvent(0, BlockEvent::KICK, fv);
            continue;
        }
        if (note == ival(params_.sNote)) {
            if (vel) addEvent(0, BlockEvent::SNARE, fv);
            continue;
        }
        switch (note) {
            case N_RUN: if (vel) addEvent(0, BlockEvent::RUN_TOGGLE); break;
            case N_GATE: gateNote_ = vel > 0; break;
            case N_SPAWN: if (vel) addEvent(0, BlockEvent::SPAWN, fv); break;
            case N_MUTATE: if (vel) mutateRequest_.store(true); break;
            case N_UNDO: if (vel) undoRequest_.store(true); break;
            default: break;
        }
    }
    if (const float v = spawnRequest_.exchange(0.0f)) addEvent(0, BlockEvent::SPAWN, v);
    if (const float v = kickRequest_.exchange(0.0f)) addEvent(0, BlockEvent::KICK, v);
    if (const float v = snareRequest_.exchange(0.0f)) addEvent(0, BlockEvent::SNARE, v);
    setGate();

    // clock. Free: always the internal BPM, pulses ignored. Locked: the Clock input if patched,
    // else MIDI clock if it ticked within 0.6 s, else internal; with an outside clock the engine
    // is hard-locked to its pulses (it halts when they stop, RUN waits for the bar line).
    const int ticks = midiClockTicks_.exchange(0);
    if (ticks > 0 && samplesSinceMidiClock_ > int(sampleRate_ * 0.6f)) {  // (re)starting: new estimate
        midiHaveFirst_ = false;
        midiAccSamples_ = midiAccSteps_ = 0.0;
    }
    if (ticks > 0) samplesSinceMidiClock_ = 0;
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * 0.6f);
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);

    const bool free = ival(params_.sync) == SYNC_FREE;
    int clock = jlimit(0, 3, ival(params_.clockSrc));
    if (clock == CLK_AUTO) clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    if (free) clock = CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);
    engine_.setLocked(clock != CLK_INTERNAL);
    const double internalStep = sampleRate_ * 60.0 / val(params_.bpm) / 4.0;
    const double midiSpp = kUnitSteps[jlimit(0, kUnitNames.size() - 1, ival(params_.midiClk))];

    if (clock == CLK_INTERNAL) {
        engine_.setSamplesPerStep(internalStep);
    } else if (clock == CLK_MIDI) {
        // tempo: samples between tick-bearing blocks over the steps their ticks are worth,
        // averaged over at least two steps (MIDI arrives per block, not per sample)
        midiSamples_ += sz;
        if (ticks > 0) {
            if (midiHaveFirst_) {
                midiAccSamples_ += midiSamples_;
                midiAccSteps_ += ticks * midiSpp;
            }
            midiHaveFirst_ = true;
            midiSamples_ = 0;
            if (midiAccSteps_ >= 2.0) {
                const double est = midiAccSamples_ / midiAccSteps_;
                const bool jump = midiStepEst_ <= 0.0 || std::fabs(est - midiStepEst_) > 0.25 * midiStepEst_;
                midiStepEst_ = jump ? est : 0.6 * midiStepEst_ + 0.4 * est;
                midiAccSamples_ = midiAccSteps_ = 0.0;
            }
        }
        engine_.setSamplesPerStep(midiStepEst_ > 0.0 ? midiStepEst_ : internalStep);
        for (int k = 0; k < ticks; ++k) addEvent(0, BlockEvent::PULSE, float(midiSpp));
    } else if (pulsePeriod_ <= 0.0) {
        engine_.setSamplesPerStep(internalStep);  // clock input: until two pulses have come
    }

    // scan every input sample before anything is written to the shared buffer
    const float spp = kUnitSteps[jlimit(0, kUnitNames.size() - 1, ival(params_.clkIn))];
    const bool inClock = clock == CLK_INPUT && isInputEnabled(I_CLOCK);
    const bool inReset = isInputEnabled(I_RESET), inRun = isInputEnabled(I_RUN), inGate = isInputEnabled(I_GATE);
    const bool inMutate = isInputEnabled(I_MUTATE);
    const bool inSpawn = isInputEnabled(I_SPAWN), inKick = isInputEnabled(I_KICK), inSnare = isInputEnabled(I_SNARE);
    if (!inGate && gateInHigh_) {  // unpatched while high
        gateInHigh_ = false;
        setGate();
    }
    for (int i = 0; i < sz; ++i) {
        if (inClock) {
            ++samplesSincePulse_;
            if (edge(buffer.getSample(I_CLOCK, i), clockHigh_)) {
                const double p = double(samplesSincePulse_);
                if (p < sampleRate_ * 4.0) {  // a gap over 4 s is a restart, not a tempo
                    const bool jump = pulsePeriod_ <= 0.0 || std::fabs(p - pulsePeriod_) > 0.25 * pulsePeriod_;
                    pulsePeriod_ = jump ? p : 0.7 * pulsePeriod_ + 0.3 * p;
                }
                samplesSincePulse_ = 0;
                addEvent(i, BlockEvent::PULSE, spp, pulsePeriod_ > 0.0 ? pulsePeriod_ / spp : 0.0);
            }
        }
        if (inReset && edge(buffer.getSample(I_RESET, i), resetHigh_)) addEvent(i, BlockEvent::RESET);
        if (inRun && edge(buffer.getSample(I_RUN, i), runHigh_)) addEvent(i, BlockEvent::RUN_TOGGLE);
        if (inGate && level(buffer.getSample(I_GATE, i), gateInHigh_)) addEvent(i, BlockEvent::GATE_IN);
        if (inMutate && edge(buffer.getSample(I_MUTATE, i), mutateHigh_)) mutateRequest_.store(true);
        if (inSpawn) {
            const float v = buffer.getSample(I_SPAWN, i);
            if (edge(v, spawnHigh_)) addEvent(i, BlockEvent::SPAWN, jlimit(0.3f, 1.0f, v));
        }
        if (inKick) {
            const float v = buffer.getSample(I_KICK, i);
            if (edge(v, kickHigh_)) addEvent(i, BlockEvent::KICK, jlimit(0.3f, 1.0f, v));
        }
        if (inSnare) {
            const float v = buffer.getSample(I_SNARE, i);
            if (edge(v, snareHigh_)) addEvent(i, BlockEvent::SNARE, jlimit(0.3f, 1.0f, v));
        }
    }

    // render in segments between events (events_ is in time order: block-start events first)
    float* ptrs[frond::OUT_COUNT];
    auto renderTo = [&](int from, int to) {
        if (to <= from) return;
        for (int o = 0; o < frond::OUT_COUNT; ++o) ptrs[o] = out_[size_t(o)].data() + from;
        engine_.render(ptrs, to - from);
        const double end = engine_.seconds();
        uint32_t uw = uiHitWrite_.load(std::memory_order_relaxed);
        for (int h = 0; h < engine_.hitCount(); ++h) {
            const frond::Hit& hit = engine_.hits()[h];
            if (int(hits_.size()) < kMaxBlockHits) hits_.push_back({ from + hit.offset, hit.kind, hit.velocity });
            UiHit& u = uiHits_[uw++ % kUiHits];
            u.pos = hit.pos;
            u.nodePos = hit.nodePos;
            u.parentPos = hit.parentPos;
            u.t = end - double(to - from - hit.offset) / sampleRate_;
            u.velocity = hit.velocity;
            u.angle = hit.angle;
            u.dist = hit.dist;
            u.kind = uint8_t(hit.kind);
            u.level = hit.level;
            u.fx = hit.fx;
            u.slot = hit.slot;
        }
        uiHitWrite_.store(uw, std::memory_order_release);
    };
    int pos = 0;
    for (const auto& e : events_) {
        renderTo(pos, e.offset);
        pos = std::max(pos, e.offset);
        switch (e.kind) {
            case BlockEvent::PULSE:
                if (e.b > 0.0) engine_.setSamplesPerStep(e.b);
                engine_.clockPulse(e.a);
                break;
            case BlockEvent::RESET: engine_.reset(); break;
            case BlockEvent::RUN_TOGGLE:
                wantRun_ = !wantRun_;
                engine_.setRunning(wantRun_);
                break;
            case BlockEvent::SPAWN: engine_.spawnNow(e.a); break;
            case BlockEvent::KICK: engine_.fireKick(e.a); break;
            case BlockEvent::SNARE: engine_.fireSnare(e.a); break;
            case BlockEvent::GATE_IN: setGate(); break;
        }
    }
    renderTo(pos, sz);

    // outputs (inputs are all read by now). The first ten match the engine's Out order.
    static_assert(int(O_MIX_FL) == int(frond::OUT_MIX_FL) && int(O_THROW_R) == int(frond::OUT_THROW_R)
                      && int(O_THROW_R) + 1 == int(frond::OUT_COUNT),
                  "plugin outputs 0..11 mirror the engine buffers");
    const int channels = buffer.getNumChannels();
    for (int o = 0; o < frond::OUT_COUNT && o < channels; ++o)
        std::copy(out_[size_t(o)].begin(), out_[size_t(o)].begin() + sz, buffer.getWritePointer(o));
    float* tk = channels > O_TRIG_KICK ? buffer.getWritePointer(O_TRIG_KICK) : nullptr;
    float* ts = channels > O_TRIG_SNARE ? buffer.getWritePointer(O_TRIG_SNARE) : nullptr;
    float* tf = channels > O_TRIG_FRAC ? buffer.getWritePointer(O_TRIG_FRAC) : nullptr;
    float* act = channels > O_ACTIVITY ? buffer.getWritePointer(O_ACTIVITY) : nullptr;
    size_t h = 0;
    for (int i = 0; i < sz; ++i) {
        for (; h < hits_.size() && hits_[h].offset <= i; ++h) {
            switch (hits_[h].kind) {
                case frond::HIT_KICK: trigK_ = trigLength_; break;
                case frond::HIT_SNARE: trigS_ = trigLength_; break;
                case frond::HIT_FRACTAL:
                    trigF_ = trigLength_;
                    activity_ += 0.15f * hits_[h].velocity;
                    break;
            }
        }
        activity_ *= activityMul_;
        if (tk) tk[i] = trigK_ > 0 ? 1.0f : 0.0f;
        if (ts) ts[i] = trigS_ > 0 ? 1.0f : 0.0f;
        if (tf) tf[i] = trigF_ > 0 ? 1.0f : 0.0f;
        if (act) act[i] = std::min(activity_, 1.0f);  // 0..5 V
        trigK_ = std::max(0, trigK_ - 1);
        trigS_ = std::max(0, trigS_ - 1);
        trigF_ = std::max(0, trigF_ - 1);
    }
    for (int o = 0; o < O_MAX && o < channels; ++o)  // only if the host sent more than kMaxBlock
        for (int i = sz; i < buffer.getNumSamples(); ++i) buffer.setSample(o, i, 0.0f);

    // for the screen and diagnostics
    uiSpeed_.store(settings.speed(), std::memory_order_relaxed);
    uiLock_.store(settings.lockBars, std::memory_order_relaxed);
    uiSeed_.store(int(settings.seed), std::memory_order_relaxed);
    uiSpeedStep_.store(settings.speedStep, std::memory_order_relaxed);
    uiSeconds_.store(engine_.seconds(), std::memory_order_relaxed);
    uiBpm_.store(float(sampleRate_ * 60.0 / (engine_.samplesPerStep() * 4.0)), std::memory_order_relaxed);
    uiRunning_.store(engine_.running(), std::memory_order_relaxed);
    uiWaiting_.store(engine_.waitingForBar(), std::memory_order_relaxed);
    uiLocked_.store(engine_.locked(), std::memory_order_relaxed);
    uiWantRun_.store(wantRun_, std::memory_order_relaxed);
    uiFractalOn_.store(engine_.fractalOn(), std::memory_order_relaxed);
    uiGate_.store(gateAll_, std::memory_order_relaxed);
    uiPos_.store(engine_.position(), std::memory_order_relaxed);
    uiRotation_.store(engine_.rotation(), std::memory_order_relaxed);
    uiVoices_.store(engine_.activeFractalVoices(), std::memory_order_relaxed);
    uiKicks_.store(uint32_t(engine_.totalHits(frond::HIT_KICK)), std::memory_order_relaxed);
    uiSnares_.store(uint32_t(engine_.totalHits(frond::HIT_SNARE)), std::memory_order_relaxed);
    uiFractal_.store(uint32_t(engine_.totalHits(frond::HIT_FRACTAL)), std::memory_order_relaxed);
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
