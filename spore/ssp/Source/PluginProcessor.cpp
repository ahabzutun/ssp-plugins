#include "PluginProcessor.h"

#include "GateClient.h"

#include "ahz/Wav.h"

#include <chrono>

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "ssp/EditorHost.h"

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range (1.0 = 5 V)
constexpr float kTrigHysteresis = 0.1f;  // falls below this to re-arm

const char* kMapTag = "SPORE_MAP";            // path of the loaded .utu ("" = built-in)
const char* kFrozenTag = "SPORE_FROZEN";        // the frozen spectrum: 64 freqs, 64 amps, 64 bandwidths

bool edge(float v, bool& high) {
    if (!high && v > kTrigThreshold) {
        high = true;
        return true;
    }
    if (high && v < kTrigHysteresis) high = false;
    return false;
}

const StringArray kLoopNames{ "off", "on", "gate" };
const StringArray kOffOn{ "off", "on" };
const StringArray kFieldNames{ "rotate", "orbit", "drift", "wave", "gyre" };
const StringArray kHomeNames{ "ring", "line", "grid", "cluster", "random" };
const StringArray kModNames{ "FM", "Ring" };
const StringArray kNotesModes{ "gate+pitch", "pitch", "off" };
const StringArray kChordModes{ "snap", "split" };
const StringArray kFilterNames{ "off", "lowpass", "highpass", "bandpass" };
// pulse every n clock ticks (24 per quarter note): labels in note values, T = triplet
const StringArray kRateNames{ "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/1", "2/1" };
constexpr int kRateTicks[] = { 3, 4, 6, 8, 12, 16, 18, 24, 36, 48, 96, 192 };
// what one MIDI clock message / one Clock input trigger is worth, in ticks
const StringArray kClockUnits{ "24 ppqn", "16ths", "8ths", "quarters" };
constexpr int kUnitTicks[] = { 1, 6, 12, 24 };

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    for (auto& o : out_) o.assign(kMaxBlock, 0.0f);
    events_.reserve(kMaxEvents);
    init();
    midiTransportInput(true);  // MIDI start restarts the pulse clock

    // the built-in map, so Spore sounds before anything is loaded
    mapSlot_.setInitial(new spore::Map(spore::makeHarmonicMap()));
    engine_.setMap(mapSlot_.active());
    info_.lanes = mapSlot_.active()->lanes;
    info_.seconds = mapSlot_.active()->duration();
    info_.fundamental = mapSlot_.active()->fundamental;

    house_.start(100, [this](unsigned tick) {  // common/sspkit/Housekeeper.h
        perfDump_.write(cpuMeter_);  // touch /tmp/ssp-perf (PerfDump.h)
        releaseTriggers();
        if (tick % 20 == 0) housekeeping();
    });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h).
    StateLink::Hooks hooks;
    hooks.current = [this] { return mapInfo().path; };
    hooks.load = [this](const String& path) {
        if (path.isNotEmpty() && !File(path).existsAsFile()) return false;
        loadMapAsync(path);
        return true;
    };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    hooks.skip = { "gatebtn", "reset", "savebtn" };  // momentary buttons are not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("spore", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    house_.stop();
    {
        std::lock_guard<std::mutex> guard(makerMutex_);
        if (maker_.joinable()) maker_.join();  // the analysis sees quit_ and stops
    }
    {
        std::lock_guard<std::mutex> guard(saverMutex_);
        if (saver_.joinable()) saver_.join();
    }
    {
        std::lock_guard<std::mutex> guard(loaderMutex_);
        if (loader_.joinable()) loader_.join();
    }
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : pitch(*apvt.getParameter(ID::pitch)),
      fine(*apvt.getParameter(ID::fine)),
      time(*apvt.getParameter(ID::time)),
      position(*apvt.getParameter(ID::position)),
      tilt(*apvt.getParameter(ID::tilt)),
      oddEven(*apvt.getParameter(ID::oddeven)),
      count(*apvt.getParameter(ID::count)),
      stretch(*apvt.getParameter(ID::stretch)),
      loop(*apvt.getParameter(ID::loop)),
      slew(*apvt.getParameter(ID::slew)),
      skew(*apvt.getParameter(ID::skew)),
      noise(*apvt.getParameter(ID::noise)),
      attack(*apvt.getParameter(ID::attack)),
      decay(*apvt.getParameter(ID::decay)),
      spread(*apvt.getParameter(ID::spread)),
      lpg(*apvt.getParameter(ID::lpg)),
      field(*apvt.getParameter(ID::field)),
      speed(*apvt.getParameter(ID::speed)),
      theta(*apvt.getParameter(ID::theta)),
      scale(*apvt.getParameter(ID::scale)),
      home(*apvt.getParameter(ID::home)),
      distance(*apvt.getParameter(ID::distance)),
      doppler(*apvt.getParameter(ID::doppler)),
      air(*apvt.getParameter(ID::air)),
      level(*apvt.getParameter(ID::level)),
      drive(*apvt.getParameter(ID::drive)),
      seed(*apvt.getParameter(ID::seed)),
      gateBtn(*apvt.getParameter(ID::gatebtn)),
      hold(*apvt.getParameter(ID::hold)),
      reset(*apvt.getParameter(ID::reset)),
      freeze(*apvt.getParameter(ID::freeze)),
      quad(*apvt.getParameter(ID::quad)),
      pulse(*apvt.getParameter(ID::pulse)),
      pulseAmount(*apvt.getParameter(ID::pulseamt)),
      center(*apvt.getParameter(ID::center)),
      width(*apvt.getParameter(ID::width)),
      rate(*apvt.getParameter(ID::rate)),
      bpm(*apvt.getParameter(ID::bpm)),
      modMode(*apvt.getParameter(ID::modmode)),
      ratio(*apvt.getParameter(ID::ratio)),
      index(*apvt.getParameter(ID::index)),
      shimmer(*apvt.getParameter(ID::shimmer)),
      midiClk(*apvt.getParameter(ID::midiclk)),
      clockIn(*apvt.getParameter(ID::clockin)),
      filtMode(*apvt.getParameter(ID::filtmode)),
      cutoff(*apvt.getParameter(ID::cutoff)),
      slope(*apvt.getParameter(ID::slope)),
      reso(*apvt.getParameter(ID::reso)),
      saveBtn(*apvt.getParameter(ID::savebtn)),
      image(*apvt.getParameter(ID::image)),
      notes(*apvt.getParameter(ID::notes)),
      formant(*apvt.getParameter(ID::formant)),
      shift(*apvt.getParameter(ID::shift)),
      contrast(*apvt.getParameter(ID::contrast)),
      blur(*apvt.getParameter(ID::blur)),
      chord(*apvt.getParameter(ID::chord)),
      chordType(*apvt.getParameter(ID::chordtype)),
      chordMode(*apvt.getParameter(ID::chordmode)),
      chordRoot(*apvt.getParameter(ID::chordroot)),
      limiter(*apvt.getParameter(ID::limiter)),
      ceiling(*apvt.getParameter(ID::ceiling)) {
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    auto f = [&](const char* id, const char* name, float lo, float hi, float def, float step = 0.0f) {
        params.add(std::make_unique<BaseFloatParameter>(id, name, lo, hi, def, step));
    };
    auto choice = [&](const char* id, const char* name, const StringArray& names, int def) {
        params.add(std::make_unique<BaseChoiceParameter>(id, name, names, def));
    };
    // play
    f(ID::pitch, "Pitch", -48.0f, 48.0f, 0.0f, 1.0f);
    f(ID::fine, "Fine ct", -100.0f, 100.0f, 0.0f, 1.0f);
    f(ID::time, "Time", -4.0f, 4.0f, 1.0f, 0.01f);
    f(ID::position, "Position", 0.0f, 1.0f, 0.0f, 0.001f);
    // spectrum
    f(ID::tilt, "Tilt dB/oct", -12.0f, 12.0f, 0.0f, 0.1f);
    f(ID::oddeven, "Odd/Even", -1.0f, 1.0f, 0.0f, 0.01f);
    params.add(std::make_unique<BaseIntParameter>(ID::count, "Count", 1, spore::kLanes, spore::kLanes));
    f(ID::stretch, "Stretch", -1.0f, 1.0f, 0.0f, 0.01f);
    // map
    choice(ID::loop, "Loop", kLoopNames, 1);
    f(ID::slew, "Slew", 0.0f, 1.0f, 0.0f, 0.01f);
    f(ID::skew, "Skew", -1.0f, 1.0f, 0.0f, 0.01f);
    f(ID::noise, "Noise", 0.0f, 2.0f, 1.0f, 0.005f);
    // gate
    f(ID::attack, "Attack s", 0.001f, 4.0f, 0.01f, 0.001f);
    f(ID::decay, "Decay s", 0.01f, 10.0f, 0.8f, 0.01f);
    f(ID::spread, "Spread", -1.0f, 1.0f, 0.0f, 0.01f);
    choice(ID::lpg, "LPG", kOffOn, 1);
    // space
    choice(ID::field, "Field", kFieldNames, 0);
    f(ID::speed, "Speed", -1.0f, 1.0f, 0.1f, 0.001f);
    f(ID::theta, "Theta deg", -180.0f, 180.0f, 0.0f, 1.0f);
    f(ID::scale, "Scale", 0.0f, 2.0f, 1.0f, 0.01f);
    // room
    choice(ID::home, "Home", kHomeNames, 0);
    f(ID::distance, "Distance", 0.0f, 1.0f, 0.3f, 0.01f);
    f(ID::doppler, "Doppler", 0.0f, 1.0f, 0.3f, 0.01f);
    f(ID::air, "Air", 0.0f, 1.0f, 0.3f, 0.01f);
    // out
    f(ID::level, "Level", 0.0f, 1.0f, 0.5f, 0.01f);
    f(ID::drive, "Drive", 0.0f, 1.0f, 0.0f, 0.01f);
    params.add(std::make_unique<BaseIntParameter>(ID::seed, "Seed", 1, 9999, 1));
    // soft buttons
    params.add(std::make_unique<BaseBoolParameter>(ID::gatebtn, "Gate", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::hold, "Freeze", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::reset, "Reset", false, [this](const String&, bool on) {
        if (on) resetRequest_.store(true);
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::freeze, "Still", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::quad, "Quad", true));
    // milestone 3: pulses, clock, modulator
    params.add(std::make_unique<BaseBoolParameter>(ID::pulse, "Pulse", false));
    f(ID::pulseamt, "Amount", 0.0f, 1.0f, 0.5f, 0.01f);
    f(ID::center, "Center", 0.0f, 1.0f, 0.3f, 0.01f);
    f(ID::width, "Width", 0.02f, 1.0f, 0.3f, 0.01f);
    choice(ID::rate, "Rate", kRateNames, 4);
    f(ID::bpm, "Int BPM", 40.0f, 240.0f, 120.0f, 1.0f);
    choice(ID::modmode, "Mod", kModNames, 0);
    f(ID::ratio, "Ratio", 0.25f, 8.0f, 2.0f, 0.01f);
    f(ID::index, "Index", 0.0f, 1.0f, 0.0f, 0.01f);
    // after the first push (Nov 2026): shimmer, clock settings
    f(ID::shimmer, "Shimmer", 0.0f, 1.0f, 0.0f, 0.01f);
    choice(ID::midiclk, "MIDI clk", kClockUnits, 0);
    choice(ID::clockin, "Clock in", kClockUnits, 1);
    choice(ID::filtmode, "Filter", kFilterNames, 0);
    f(ID::cutoff, "Cutoff oct", -2.0f, 8.0f, 4.0f, 0.01f);
    f(ID::slope, "Slope dB", 6.0f, 48.0f, 24.0f, 6.0f);
    f(ID::reso, "Reso", 0.0f, 1.0f, 0.0f, 0.01f);
    params.add(std::make_unique<BaseBoolParameter>(ID::savebtn, "Save", false, [this](const String&, bool on) {
        if (on) saveFrozenAsync();
    }));
    f(ID::image, "Image", 0.0f, 1.0f, 0.5f, 0.01f);
    choice(ID::notes, "Notes", kNotesModes, 0);
    // SHAPE and CHORD pages
    f(ID::formant, "Formant oct", -2.0f, 2.0f, 0.0f, 0.01f);
    f(ID::shift, "Shift", -1.0f, 1.0f, 0.0f, 0.01f);
    f(ID::contrast, "Contrast", -1.0f, 1.0f, 0.0f, 0.01f);
    f(ID::blur, "Blur", 0.0f, 1.0f, 0.0f, 0.01f);
    f(ID::chord, "Chord", 0.0f, 1.0f, 0.0f, 0.01f);
    {
        StringArray names;
        for (int k = 0; k < spore::kChordTypes; ++k) names.add(spore::chordName(k));
        choice(ID::chordtype, "Type", names, 4);
    }
    choice(ID::chordmode, "Mode", kChordModes, 0);
    params.add(std::make_unique<BaseIntParameter>(ID::chordroot, "Root st", -12, 12, 0));
    choice(ID::limiter, "Limiter", kOffOn, 1);
    f(ID::ceiling, "Ceiling dB", -24.0f, 0.0f, -6.0f, 0.5f);
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "Gate", "V/Oct", "Time", "Position", "Tilt",
                                        "Center", "Speed", "Theta", "Reset", "Clock",
                                        "Freeze", "Cutoff", "Chord", "Formant" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Out 1", "Out 2", "Out 3", "Out 4", "Env",
                                        "Centroid", "Pulse", "Lo", "Hi" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

int PluginProcessor::rateTicks(int choice) {
    return kRateTicks[jlimit(0, 11, choice)];
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    cpuMeter_.prepare(newSampleRate);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));  // 5 ms trigger pulses
}

// ---- from other threads (MIDI thread, UI) ----

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    // notes are read here, on Spore's channel (0 = all), whatever the system menu's "note input"
    // says (the base class only passes them on when that is on, and it is off by default)
    if (message.isNoteOnOrOff() && (midiChannel() == 0 || message.getChannel() == int(midiChannel())))
        pushNote(unsigned(message.getNoteNumber()), message.isNoteOn() ? unsigned(message.getVelocity()) : 0u);
    BaseProcessor::handleIncomingMidiMessage(source, message);  // MIDI learn, clock, transport
}

void PluginProcessor::midiNoteInput(unsigned, unsigned) {
    // notes are taken in handleIncomingMidiMessage; this would count them twice
}

void PluginProcessor::pushNote(unsigned note, unsigned velocity) {  // velocity 0 = note off
    const uint32_t w = noteWrite_.load(std::memory_order_relaxed);
    noteFifo_[w % kNoteFifo].store(((note & 0x7f) << 8) | (velocity & 0x7f), std::memory_order_relaxed);
    noteWrite_.store(w + 1, std::memory_order_release);
}

void PluginProcessor::onMidiClock(double) {
    midiClockTicks_.fetch_add(1, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStart(double) {
    midiStart_.store(true, std::memory_order_relaxed);
    midiStopped_.store(false, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStop(double) {
    midiStopped_.store(true, std::memory_order_relaxed);
}

void PluginProcessor::onMidiContinue(double) {
    midiStopped_.store(false, std::memory_order_relaxed);
}

void PluginProcessor::releaseTriggers() {
    auto& p = params_.reset;
    if (p.getValue() > 0.5f) {
        p.beginChangeGesture();
        p.setValueNotifyingHost(0.0f);
        p.endChangeGesture();
    }
}

// ---- maps ----

String PluginProcessor::mapsRoot() {
#if TARGET_SSP
    return "/media/BOOT/spore/maps";
#else
    return File::getSpecialLocation(File::userMusicDirectory).getChildFile("spore/maps").getFullPathName();
#endif
}

StringArray PluginProcessor::mapFiles() const {
    StringArray out;
    const File root(mapsRoot());
    if (!root.isDirectory()) return out;
    for (const auto& f : root.findChildFiles(File::findFiles, true, "*.utu")) out.add(f.getFullPathName());
    out.sortNatural();
    return out;
}

void PluginProcessor::loadMapAsync(const String& path) {
    std::lock_guard<std::mutex> guard(loaderMutex_);
    if (loader_.joinable()) loader_.join();  // one load at a time
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        info_.loading = true;
        info_.status = path.isEmpty() ? String() : "loading " + File(path).getFileNameWithoutExtension() + " ...";
    }
    loader_ = std::thread([this, path] { loadMapJob(path); });
}

void PluginProcessor::loadMapJob(String path) {
    auto map = std::make_unique<spore::Map>();
    std::string err;
    bool ok = true;
    if (path.isEmpty()) *map = spore::makeHarmonicMap();
    else ok = spore::loadUtu(path.toStdString(), *map, err);

    MapInfo done;
    if (ok) {
        done.name = path.isEmpty() ? String("harmonic") : String(map->name);
        done.path = path;
        done.lanes = map->lanes;
        done.dropped = map->tracksDropped;
        done.seconds = map->duration();
        done.fundamental = map->fundamental;
        if (map->tracksDropped > 0) done.status = String(map->tracksDropped) + " partials over 64 left out";
    } else {
        // keep what plays now; say why the new one didn't load
        done = mapInfo();
        done.status = String(err);
        map.reset();
    }

    // free maps the audio thread has handed back, then publish
    mapSlot_.offer(map.release());  // frees what came back, then publishes

    fprintf(stderr, "spore: map '%s': %d lanes, %.1f s%s%s\n", path.toRawUTF8(), done.lanes, done.seconds,
            done.status.isEmpty() ? "" : ", ", done.status.toRawUTF8());
    {
        std::lock_guard<std::mutex> l(infoMutex_);
        done.loading = false;
        info_ = done;
    }
    if (ok && stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
}

void PluginProcessor::applyPendingMap() {
    mapSlot_.apply([this](spore::Map* m) {  // then the old one is parked, never freed here
        engine_.setMap(m);  // the engine stops reading the old map here
    });
}

PluginProcessor::MapInfo PluginProcessor::mapInfo() const {
    std::lock_guard<std::mutex> l(infoMutex_);
    return info_;
}

// ---- making maps ----

String PluginProcessor::samplesRoot() {
#if TARGET_SSP
    return "/media/BOOT/samples";
#else
    return File::getSpecialLocation(File::userMusicDirectory).getChildFile("spore/samples").getFullPathName();
#endif
}

PluginProcessor::MakeInfo PluginProcessor::makeInfo() const {
    std::lock_guard<std::mutex> l(makeMutex_);
    MakeInfo m = make_;
    m.progress = makeProgress_.load(std::memory_order_relaxed);
    return m;
}

bool PluginProcessor::makeMapAsync(const String& wav, const spore::AnalyseSettings& settings) {
    std::lock_guard<std::mutex> guard(makerMutex_);
    {
        std::lock_guard<std::mutex> l(makeMutex_);
        if (make_.busy) return false;
        make_.busy = true;
        make_.status = "analysing " + File(wav).getFileName() + " ...";
    }
    makeProgress_.store(0.0f);
    if (maker_.joinable()) maker_.join();
    maker_ = std::thread([this, wav, settings] { makeMapJob(wav, settings); });
    return true;
}

void PluginProcessor::makeMapJob(String wav, spore::AnalyseSettings settings) {
    spore::Analysis an;
    std::string err;
    const bool ok = spore::analyseWav(wav.toStdString(), settings, an, err, [this](float p) {
        makeProgress_.store(p, std::memory_order_relaxed);
        return !quit_.load();  // cancelled when the module goes away
    });
    String status;
    String path;
    if (ok) {
        // <maps>/<wav name>.utu, numbered if it exists: a new map never replaces an old one
        const File dir(mapsRoot());
        dir.createDirectory();
        const String base = File(wav).getFileNameWithoutExtension();
        File out = dir.getChildFile(base + ".utu");
        for (int k = 2; out.exists() && k < 1000; ++k) out = dir.getChildFile(base + "-" + String(k) + ".utu");
        if (spore::writeUtu(out.getFullPathName().toStdString(), an, base.toStdString(), settings, err)) {
            path = out.getFullPathName();
            status = "made " + out.getFileNameWithoutExtension() + ": " + String(int(an.tracks.size())) + " partial tracks, " +
                     String(an.seconds, 1) + " s, fundamental " + String(an.fundamental, 1) + " Hz";
        } else {
            status = "failed: " + String(err);
        }
    } else {
        status = "failed: " + String(err);
    }
    fprintf(stderr, "spore: make map from %s: %s\n", wav.toRawUTF8(), status.toRawUTF8());
    if (path.isNotEmpty() && !quit_.load()) loadMapAsync(path);
    std::lock_guard<std::mutex> l(makeMutex_);
    make_.busy = false;
    make_.status = status;
}

// ---- saving a freeze ----

String PluginProcessor::saveStatus() const {
    std::lock_guard<std::mutex> l(saveMutex_);
    if (saving_.load()) return saveStatus_;
    return Time::getMillisecondCounterHiRes() - saveStatusAt_ < 8000.0 ? saveStatus_ : String();
}

void PluginProcessor::saveFrozenAsync() {
    Snapshot snap;
    uiSnapshot(snap);
    auto say = [this](const String& text) {
        std::lock_guard<std::mutex> l(saveMutex_);
        saveStatus_ = text;
        saveStatusAt_ = Time::getMillisecondCounterHiRes();
    };
    bool any = false;
    for (float a : snap.fzA) any = any || a > 0.0f;
    if (!snap.frozen || !any) {
        say("nothing frozen - press FREEZE while it sounds, then SAVE");
        return;
    }
    std::lock_guard<std::mutex> guard(saverMutex_);
    if (saving_.exchange(true)) return;  // one at a time
    say("saving ...");
    if (saver_.joinable()) saver_.join();
    saver_ = std::thread([this, snap, name = mapInfo().name] { saveFrozenJob(snap, name); });
}

// <maps>/frozen/<map>-frozen-<n>.utu (load it from MAPS: a steady sound) and
// <samples>/spore/<map>-frozen-<n>.wav (4 s with the gate held, then the decay; stereo, 24 bit)
void PluginProcessor::saveFrozenJob(Snapshot snap, String mapName) {
    String status;
    const File mapsDir = File(mapsRoot()).getChildFile("frozen");
    const File wavDir = File(samplesRoot()).getChildFile("spore");
    mapsDir.createDirectory();
    wavDir.createDirectory();
    String base = File::createLegalFileName(mapName.isEmpty() ? String("spore") : mapName).replaceCharacter(' ', '-');
    int k = 1;
    while (k < 10000 && (mapsDir.getChildFile(base + "-frozen-" + String(k) + ".utu").exists() ||
                         wavDir.getChildFile(base + "-frozen-" + String(k) + ".wav").exists()))
        ++k;
    const String name = base + "-frozen-" + String(k);

    spore::Analysis an;
    an.tracks = spore::frozenTracks(snap.fzF.data(), snap.fzA.data(), snap.fzB.data(), 2.0f);
    an.fundamental = snap.fundamental;
    an.seconds = 2.0f;
    std::string err;
    const File utu = mapsDir.getChildFile(name + ".utu");
    const File wav = wavDir.getChildFile(name + ".wav");
    spore::Map map;
    if (!spore::writeUtu(utu.getFullPathName().toStdString(), an, name.toStdString(), spore::AnalyseSettings{}, err) ||
        !spore::buildMap(an.tracks, an.fundamental, name.toStdString(), map, err)) {
        status = "save failed: " + String(err);
    } else {
        std::vector<float> l, r;
        spore::renderSteady(map, snap.settings, 4.0f, jlimit(0.2f, 4.0f, snap.settings.decay), sampleRate_, l, r);
        if (ahz::writeWav(wav.getFullPathName().toStdString(), { l, r }, int(sampleRate_ + 0.5f), ahz::WavFormat::Pcm24,
                          err, true))
            status = "saved " + name + ": map in MAPS > frozen, WAV in " + wavDir.getFullPathName();
        else
            status = "map saved (" + name + "), WAV failed: " + String(err);
    }
    fprintf(stderr, "spore: %s\n", status.toRawUTF8());
    std::lock_guard<std::mutex> l(saveMutex_);
    saveStatus_ = status;
    saveStatusAt_ = Time::getMillisecondCounterHiRes();
    saving_.store(false);
}

// ---- state ----

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute(kMapTag, mapInfo().path);
    // the frozen spectrum, so a saved patch comes back with the same freeze
    Snapshot snap;
    uiSnapshot(snap);
    if (snap.frozen) {
        String text;
        for (const auto* arr : { &snap.fzF, &snap.fzA, &snap.fzB })
            for (float v : *arr) text << String(v, 6) << " ";
        xml->setAttribute(kFrozenTag, text.trim());
    }
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    loadMapAsync(xml->getStringAttribute(kMapTag));
    StringArray parts;
    parts.addTokens(xml->getStringAttribute(kFrozenTag), " ", "");
    if (parts.size() == 3 * spore::kLanes) {
        for (int l = 0; l < spore::kLanes; ++l) {
            restoreF_[size_t(l)] = parts[l].getFloatValue();
            restoreA_[size_t(l)] = parts[spore::kLanes + l].getFloatValue();
            restoreB_[size_t(l)] = parts[2 * spore::kLanes + l].getFloatValue();
        }
        restorePending_.store(true);
    }
}

void PluginProcessor::midiToXml(XmlElement* xml) {
    BaseProcessor::midiToXml(xml);
    midiIn_.toXml(xml, String(getMidiInId()));
}

void PluginProcessor::midiFromXml(XmlElement* xml) {
    midiIn_.fromXml(xml);  // points MIDI_IN at the id the remembered device has now
    BaseProcessor::midiFromXml(xml);
}

// every 2 s: diagnostics; if the MIDI input's id has gone (USB re-enumerated), reconnect by name
void PluginProcessor::housekeeping() {
    if (File("/tmp/spore-debug").exists()) writeDebugState();
    const String to = midiIn_.reconnect(String(getMidiInId()));
    if (to.isNotEmpty()) setMidiInDevice(to.toStdString());
}

// From a shell on the SSP: touch /tmp/spore-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    const MapInfo m = mapInfo();
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "audio blocks " << int(audioBlocks()) << "  cpu " << String(cpuLoad() * 100.0f, 1) << "% of the block time\n";
    t << "map '" << m.name << "' " << m.path << "  lanes " << m.lanes << "  " << String(m.seconds, 2) << " s  fundamental "
      << String(m.fundamental, 1) << " Hz  " << m.status << "\n";
    {
        auto& f = sspkit::frameStats();  // the screen, since the last dump (2 s)
        t << "screen per 2 s: frames " << f.calls.exchange(0) << ", repainted " << f.painted.exchange(0) << " ("
          << String(renderMs_.load(), 1) << " ms each), overlays " << f.overlays.exchange(0) << " ("
          << String(overlayMs_.load(), 1) << " ms each)\n";
        f.draws.exchange(0), f.forced.exchange(0), f.visCalls.exchange(0), f.passed.exchange(0);
    }
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiIn_.name() << ")  channel " << midiChannel() << "\n";
    t << "pulse clock " << int(activeClock()) << " (0 internal 1 clock in 2 midi)  pulses fired " << int(pulsesFired_.load()) << "\n";
    {
        Snapshot sn;
        uiSnapshot(sn);
        const int rate = jlimit(0, 11, int(val(params_.rate) + 0.5f));
        t << "gate " << (sn.gate ? "high" : "low") << "  pulses " << (sn.pulses ? "on" : "off") << " every " << kRateNames[rate]
          << "  frozen " << (sn.frozen ? "yes" : "no") << "  MIDI transport " << (midiStopped() ? "stopped" : "running (or never stopped)")
          << "\n";
        t << "notes " << kNotesModes[jlimit(0, 2, int(val(params_.notes) + 0.5f))] << "  last note " << pitchNote_ << " (60 = the map's own pitch)\n";
    }
    File("/tmp/spore-state.txt").replaceWithText(t);
}

void PluginProcessor::uiSnapshot(Snapshot& s) {
    const SpinLock::ScopedLockType sl(snapLock_);
    s = snap_;
}

// ---- audio ----

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int sz = std::min(buffer.getNumSamples(), kMaxBlock);
    applyPendingMap();
    if (restorePending_.exchange(false)) engine_.restoreFrozen(restoreF_.data(), restoreA_.data(), restoreB_.data());

    // MIDI notes, at the start of the block. gate + pitch: last-note priority, the held note opens
    // the gate; pitch: a note only sets the pitch; off: ignored. The pitch stays after release.
    const int mode = jlimit(0, 2, int(val(params_.notes) + 0.5f));
    if (mode != notesMode_) {
        held_.fill(0);
        midiNote_ = -1;
        notesMode_ = mode;
    }
    const uint32_t w = noteWrite_.load(std::memory_order_acquire);
    if (w - noteRead_ > uint32_t(kNoteFifo)) noteRead_ = w - kNoteFifo;
    for (; noteRead_ != w; ++noteRead_) {
        const uint32_t v = noteFifo_[noteRead_ % kNoteFifo].load(std::memory_order_relaxed);
        const int note = int(v >> 8), vel = int(v & 0x7f);
        if (mode == 2) continue;
        if (vel > 0) pitchNote_ = note;
        if (mode == 1) continue;
        if (vel > 0) {
            held_[size_t(note)] = 1;
            heldOrder_[size_t(note)] = ++heldCounter_;
            midiNote_ = note;
            midiVelocity_ = float(vel) / 127.0f;
        } else {
            held_[size_t(note)] = 0;
            if (note == midiNote_) {  // fall back to the latest key still down
                midiNote_ = -1;
                uint32_t latest = 0;
                for (int k = 0; k < 128; ++k)
                    if (held_[size_t(k)] && heldOrder_[size_t(k)] > latest) {
                        latest = heldOrder_[size_t(k)];
                        midiNote_ = k;
                    }
            }
        }
    }

    // CV, read once per block (±5 V = ±1.0)
    auto cv = [&](int ch) { return isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    auto on = [](RangedAudioParameter& p) { return p.getValue() > 0.5f; };
    spore::Settings s;
    s.pitch = val(params_.pitch);
    s.fine = val(params_.fine);
    s.time = val(params_.time) + cv(I_TIME) * 4.0f;  // 5 V = +4
    s.position = jlimit(0.0f, 1.0f, val(params_.position) + cv(I_POSITION));
    s.tilt = val(params_.tilt) + cv(I_TILT) * 12.0f;
    s.oddEven = val(params_.oddEven);
    s.count = int(val(params_.count) + 0.5f);
    s.stretch = val(params_.stretch);
    s.loop = spore::Loop(jlimit(0, 2, int(val(params_.loop) + 0.5f)));
    // FREEZE: the button or the Freeze input (gate, with hysteresis)
    if (isInputEnabled(I_FREEZE)) {
        const float v = buffer.getSample(I_FREEZE, 0);
        if (!freezeHigh_ && v > kTrigThreshold) freezeHigh_ = true;
        else if (freezeHigh_ && v < kTrigHysteresis) freezeHigh_ = false;
    } else {
        freezeHigh_ = false;
    }
    s.hold = on(params_.hold) || freezeHigh_;
    s.slew = val(params_.slew);
    s.skew = val(params_.skew);
    s.noise = val(params_.noise);
    s.attack = val(params_.attack);
    s.decay = val(params_.decay);
    s.spread = val(params_.spread);
    s.lpg = val(params_.lpg) > 0.5f;
    s.field = spore::Field(jlimit(0, int(spore::Field::Count) - 1, int(val(params_.field) + 0.5f)));
    s.freeze = on(params_.freeze);
    s.speed = val(params_.speed) + cv(I_SPEED);
    s.theta = degreesToRadians(val(params_.theta)) + cv(I_THETA) * MathConstants<float>::pi;  // 5 V = 180 deg
    s.scale = val(params_.scale);
    s.home = spore::Home(jlimit(0, int(spore::Home::Count) - 1, int(val(params_.home) + 0.5f)));
    s.distance = val(params_.distance);
    s.doppler = val(params_.doppler);
    s.air = val(params_.air);
    s.level = val(params_.level) * (midiNote_ >= 0 ? 0.2f + 0.8f * midiVelocity_ : 1.0f);
    s.drive = val(params_.drive);
    s.quad = on(params_.quad);
    s.seed = uint32_t(val(params_.seed) + 0.5f);
    s.pulses = on(params_.pulse);
    s.pulseAmount = val(params_.pulseAmount);
    s.pulseCenter = jlimit(0.0f, 1.0f, val(params_.center) + cv(I_CENTER));  // 5 V = the whole range
    s.pulseWidth = val(params_.width);
    s.mod = val(params_.modMode) > 0.5f ? spore::Mod::Ring : spore::Mod::Fm;
    s.modRatio = val(params_.ratio);
    s.modIndex = val(params_.index);
    s.shimmer = val(params_.shimmer);
    s.image = val(params_.image);
    s.formant = val(params_.formant) + cv(I_FORMANT) * 5.0f;  // 1 V/oct
    s.shift = val(params_.shift);
    s.contrast = val(params_.contrast);
    s.blur = val(params_.blur);
    s.chord = jlimit(0.0f, 1.0f, val(params_.chord) + cv(I_CHORD));  // +5 V = the whole way
    s.chordType = jlimit(0, spore::kChordTypes - 1, int(val(params_.chordType) + 0.5f));
    s.chordMode = val(params_.chordMode) > 0.5f ? spore::ChordMode::Split : spore::ChordMode::Snap;
    s.chordRoot = int(std::lround(val(params_.chordRoot)));
    s.limiter = val(params_.limiter) > 0.5f;
    s.ceilingDb = val(params_.ceiling);
    s.filter = spore::Filter(jlimit(0, int(spore::Filter::Count) - 1, int(val(params_.filtMode) + 0.5f)));
    s.cutoff = val(params_.cutoff);
    s.slope = val(params_.slope);
    s.resonance = val(params_.reso);
    engine_.setCutoffCv(cv(I_CUTOFF) * 5.0f);  // 1 V/oct
    // the filter's cutoff in Hz, for the screen (CV read now: the outputs overwrite the buffer later)
    const float cutoffHz = engine_.fundamental() *
                           std::exp2((s.pitch + 0.01f * s.fine) / 12.0f + cv(I_VOCT) * 5.0f +
                                     (pitchNote_ >= 0 && notesMode_ != 2 ? float(pitchNote_ - 60) / 12.0f : 0.0f) +
                                     jlimit(-2.0f, 8.0f, s.cutoff) + cv(I_CUTOFF) * 5.0f);
    engine_.set(s);
    engine_.setVoct(cv(I_VOCT) * 60.0f + (pitchNote_ >= 0 && mode != 2 ? float(pitchNote_ - 60) : 0.0f));  // 1 V/oct, C4 = as set

    events_.clear();
    auto addEvent = [this](int offset, BlockEvent::Kind kind, int n = 1) {
        if (int(events_.size()) < kMaxEvents) events_.push_back(BlockEvent{ offset, kind, n });
    };

    // clock for the pulses: the Clock input if patched, else MIDI clock if it ran in the last
    // 0.6 s, else the internal BPM. Counted in ticks, 24 per quarter note; MIDI clk / Clock in say
    // what one MIDI clock message / one trigger is worth (Teletype I2M.CLK sends one per call).
    if (midiStart_.exchange(false)) addEvent(0, BlockEvent::RESTART);
    const int ticks = midiClockTicks_.exchange(0);
    if (ticks > 0) samplesSinceMidiClock_ = 0;
    const int midiUnit = kUnitTicks[jlimit(0, 3, int(val(params_.midiClk) + 0.5f))];
    const int inUnit = kUnitTicks[jlimit(0, 3, int(val(params_.clockIn) + 0.5f))];
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * 0.6f);
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);
    const int clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);
    if (clock == CLK_MIDI && !midiStopped_.load(std::memory_order_relaxed))  // stopped: clock runs, music does not
        for (int k = 0; k < ticks; ++k) addEvent(0, BlockEvent::TICKS, midiUnit);
    const double ticksPerSample = val(params_.bpm) * 24.0 / 60.0 / sampleRate_;

    // gate: Gate input OR a MIDI key OR the GATE button; edges from the input are sample-accurate
    const bool otherGate = midiNote_ >= 0 || on(params_.gateBtn);
    bool gate = cvGate_ || otherGate;
    if (gate != engine_.gateHigh()) addEvent(0, gate ? BlockEvent::GATE_ON : BlockEvent::GATE_OFF);
    const bool gateIn = isInputEnabled(I_GATE);
    if (!gateIn) cvGate_ = false;
    bool resetEdge = false;
    for (int i = 0; i < sz; ++i) {
        if (gateIn) {
            const float v = buffer.getSample(I_GATE, i);
            const bool was = cvGate_;
            if (!cvGate_ && v > kTrigThreshold) cvGate_ = true;
            else if (cvGate_ && v < kTrigHysteresis) cvGate_ = false;
            if (cvGate_ != was && (cvGate_ || otherGate) != gate) {
                gate = cvGate_ || otherGate;
                addEvent(i, gate ? BlockEvent::GATE_ON : BlockEvent::GATE_OFF);
            }
        }
        if (clock == CLK_INPUT) {
            if (edge(buffer.getSample(I_CLOCK, i), clockHigh_)) addEvent(i, BlockEvent::TICKS, inUnit);
        } else if (clock == CLK_INTERNAL) {
            internalPhase_ += ticksPerSample;
            if (internalPhase_ >= 1.0) {
                internalPhase_ -= 1.0;
                addEvent(i, BlockEvent::TICKS);
            }
        }
        if (isInputEnabled(I_RESET) && edge(buffer.getSample(I_RESET, i), resetHigh_)) resetEdge = true;
    }
    if (resetRequest_.exchange(false) || resetEdge) engine_.resetSpace();

    // render in segments between events (events_ is in time order: block-start events first)
    const int every = rateTicks(int(val(params_.rate) + 0.5f));
    int pos = 0;
    float* outs[spore::kOutputs];
    auto renderTo = [&](int end) {
        if (end <= pos) return;
        for (int o = 0; o < spore::kOutputs; ++o) outs[o] = out_[size_t(o)].data() + pos;
        engine_.render(outs, end - pos);
        pos = end;
    };
    int pulseOffsets[16];
    int nPulses = 0;
    for (const auto& e : events_) {
        renderTo(e.offset);
        switch (e.kind) {
            case BlockEvent::GATE_ON: engine_.gate(true); break;
            case BlockEvent::GATE_OFF: engine_.gate(false); break;
            case BlockEvent::RESTART:
                tickCount_ = 0;
                internalPhase_ = 1.0;  // the next sample is a tick
                break;
            case BlockEvent::TICKS: {
                // a pulse when the count passes a multiple of the rate (once per event: a coarse
                // clock cannot be divided finer than it ticks)
                bool due = false;
                for (int k = 0; k < e.n; ++k) {
                    if (tickCount_ % every == 0) due = true;
                    ++tickCount_;
                }
                tickCount_ %= 576;  // a multiple of every rate
                if (due && engine_.pulse() > 0 && nPulses < 16) pulseOffsets[nPulses++] = e.offset;
                break;
            }
        }
    }
    renderTo(sz);
    pulsesFired_.fetch_add(uint32_t(nPulses), std::memory_order_relaxed);

    // CV outputs, once per block: loudness 0..5 V, centroid 1 V/oct around the map's fundamental
    auto amount = [](float a) { return a / (1.0f + a); };
    const float env = amount(engine_.envelope()), lo = amount(engine_.lower()), hi = amount(engine_.upper());
    const float fund = engine_.fundamental(), c = engine_.centroid();
    const float centroid = (c > 0.0f && fund > 0.0f) ? jlimit(-1.0f, 1.0f, std::log2(c / fund) / 5.0f) : 0.0f;

    // outputs (inputs are all read by now)
    int p = 0;
    for (int i = 0; i < sz; ++i) {
        while (p < nPulses && pulseOffsets[p] <= i) {
            pulseTrig_ = trigLength_;
            ++p;
        }
        for (int o = 0; o < spore::kOutputs; ++o) buffer.setSample(O_OUT1 + o, i, out_[size_t(o)][size_t(i)]);
        buffer.setSample(O_ENV, i, env);
        buffer.setSample(O_CENTROID, i, centroid);
        buffer.setSample(O_PULSE, i, pulseTrig_ > 0 ? 1.0f : 0.0f);
        if (pulseTrig_ > 0) --pulseTrig_;
        buffer.setSample(O_LO, i, lo);
        buffer.setSample(O_HI, i, hi);
    }
    for (int i = sz; i < buffer.getNumSamples(); ++i)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < O_MAX; ++o) buffer.setSample(o, i, 0.0f);

    // for the screen: skip a frame rather than wait for the UI
    {
        const SpinLock::ScopedTryLockType tl(snapLock_);
        if (tl.isLocked()) {
            snap_.lanes = engine_.lanes();
            snap_.playhead = engine_.playhead();
            snap_.duration = mapSlot_.active() ? mapSlot_.active()->duration() : 0.0f;
            snap_.envelope = engine_.envelope();
            snap_.gate = engine_.gateHigh();
            snap_.quad = s.quad;
            snap_.pulses = s.pulses;
            snap_.frozen = engine_.frozen();
            snap_.filter = int(s.filter);
            snap_.chord = s.chord;
            snap_.chordType = s.chordType;
            snap_.chordSplit = s.chordMode == spore::ChordMode::Split;
            // the readout holds the most reduction for a moment, then follows the limiter back
            snap_.limiterDb = std::min(engine_.limiterDb(), snap_.limiterDb * 0.97f);
            snap_.cutoffHz = cutoffHz;
            engine_.frozenSpectrum(snap_.fzF.data(), snap_.fzA.data(), snap_.fzB.data());
            snap_.fundamental = engine_.fundamental();
            snap_.settings = s;
            for (int l = 0; l < spore::kLanes; ++l) snap_.chance[size_t(l)] = s.pulses ? engine_.pulseChance(l) : 0.0f;
            snap_.pulseCount = pulsesFired_.load(std::memory_order_relaxed);
        }
    }
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
