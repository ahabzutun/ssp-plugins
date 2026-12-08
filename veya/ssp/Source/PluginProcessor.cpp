#include "PluginProcessor.h"

#include <algorithm>
#include <vector>

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "ssp/EditorHost.h"

namespace {

const char* kRootNames[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

StringArray scaleNames() {
    StringArray a;
    for (int i = 0; i < veya::builtinCount(); ++i) a.add(veya::builtinName(i));
    a.add("File");  // the tuning file loaded in the TUNINGS browser
    return a;
}

const char* noteName(float hz) {
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int n = int(std::lround(12.0f * std::log2(hz / 261.6256f))) % 12;
    return names[(n + 12) % 12];
}

String hzText(float hz) {
    return hz < 1000.0f ? String(int(std::lround(hz))) + " Hz" : String(hz / 1000.0f, hz < 10000.0f ? 2 : 1) + " kHz";
}

// curve presets: (in Hz, out Hz) pairs; the ends stay pinned to 20 Hz and 20 kHz
struct Preset {
    const char* name;
    int count;
    float in[4], out[4];
};
const Preset kPresetList[] = {
    { "straight", 0, {}, {} },
    { "octave up", 2, { 30.0f, 9000.0f }, { 60.0f, 18000.0f } },
    { "octave down", 2, { 40.0f, 18000.0f }, { 20.0f, 9000.0f } },
    { "squeeze to 1k", 4, { 50.0f, 200.0f, 5000.0f, 15000.0f }, { 223.6f, 447.2f, 2236.1f, 3873.0f } },
    { "stretch from 1k", 4, { 150.0f, 500.0f, 2000.0f, 4400.0f }, { 22.5f, 250.0f, 4000.0f, 19360.0f } },
    { "mirror", 4, { 50.0f, 200.0f, 2000.0f, 8000.0f }, { 8000.0f, 2000.0f, 200.0f, 50.0f } },
};
static_assert(sizeof(kPresetList) / sizeof(kPresetList[0]) == PluginProcessor::kPresets, "presets");

}  // namespace

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    init();

    house_.start(100, [this](unsigned tick) {  // common/sspkit/Housekeeper.h
        perfDump_.write(cpuMeter_);  // touch /tmp/ssp-perf (PerfDump.h)
        releaseButtons();
        if (tick % 20 == 0) housekeeping();
    });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h): its
    // parameters (the curve's points too) and the tuning file.
    StateLink::Hooks hooks;
    // the content a snapshot carries is the tuning file (its path)
    hooks.current = [this] { return tuningFile(); };
    hooks.load = [this](const String& path) {
        String error;
        return path.isEmpty() || loadTuningFile(path, error, false);
    };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.skip = { "addpoint", "delpoint", "curves" };  // buttons are not part of a snapshot
    hooks.processor = this;
    stateLink_ = std::make_unique<StateLink>("veya", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    house_.stop();
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : attraction(*apvt.getParameter(ID::attraction)),
      root(*apvt.getParameter(ID::root)),
      scale(*apvt.getParameter(ID::scale)),
      speed(*apvt.getParameter(ID::speed)),
      mix(*apvt.getParameter(ID::mix)),
      output(*apvt.getParameter(ID::output)),
      focus(*apvt.getParameter(ID::focus)),
      ring(*apvt.getParameter(ID::ring)),
      edge(*apvt.getParameter(ID::edge)),
      sensitivity(*apvt.getParameter(ID::sensitivity)),
      hold(*apvt.getParameter(ID::hold)),
      fade(*apvt.getParameter(ID::fade)),
      warp(*apvt.getParameter(ID::warp)),
      shift(*apvt.getParameter(ID::shift)),
      bend(*apvt.getParameter(ID::bend)),
      pivot(*apvt.getParameter(ID::pivot)),
      smooth(*apvt.getParameter(ID::smooth)),
      points(*apvt.getParameter(ID::points)),
      point(*apvt.getParameter(ID::point)),
      addPoint(*apvt.getParameter(ID::addpoint)),
      delPoint(*apvt.getParameter(ID::delpoint)),
      curves(*apvt.getParameter(ID::curves)),
      source(*apvt.getParameter(ID::source)),
      glide(*apvt.getParameter(ID::glide)),
      purity(*apvt.getParameter(ID::purity)),
      time(*apvt.getParameter(ID::time)),
      energy(*apvt.getParameter(ID::energy)),
      shapeCv(*apvt.getParameter(ID::shapecv)),
      modRate(*apvt.getParameter(ID::modrate)),
      modShape(*apvt.getParameter(ID::modshape)),
      modTarget(*apvt.getParameter(ID::modtarget)),
      modAmount(*apvt.getParameter(ID::modamount)),
      folAmount(*apvt.getParameter(ID::folamount)),
      folTarget(*apvt.getParameter(ID::foltarget)),
      life(*apvt.getParameter(ID::life)),
      folTime(*apvt.getParameter(ID::foltime)) {
    for (int i = 0; i < veya::kMaxPoints; ++i) {
        in[size_t(i)] = apvt.getParameter(pointId(i, "in"));
        out[size_t(i)] = apvt.getParameter(pointId(i, "out"));
        size[size_t(i)] = apvt.getParameter(pointId(i, "size"));
    }
    const char* chIds[veya::kLanes] = { ID::ch1, ID::ch2, ID::ch3, ID::ch4 };
    for (int l = 0; l < veya::kLanes; ++l) ch[size_t(l)] = apvt.getParameter(chIds[l]);
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);

    StringArray roots;
    for (auto* r : kRootNames) roots.add(r);
    params.add(std::make_unique<BaseFloatParameter>(ID::attraction, "Attract %", 0.0f, 200.0f, 100.0f, 1.0f));
    params.add(std::make_unique<BaseChoiceParameter>(ID::root, "Root", roots, 9));  // A
    params.add(std::make_unique<BaseChoiceParameter>(ID::scale, "Scale", scaleNames(), 4));  // Pent. minor
    // Tight (5 ms) is gone (CPU: a frame every 64 samples); the choice keeps its three positions so
    // stored patches keep their meaning, and an old Tight plays as Normal
    params.add(std::make_unique<BaseChoiceParameter>(ID::speed, "Speed",
                                                     StringArray{ "Normal 7ms", "Normal 7ms", "Wide 11ms" }, 1));
    params.add(std::make_unique<BaseFloatParameter>(ID::mix, "Mix", 0.0f, 1.0f, 1.0f, 0.01f));
    params.add(std::make_unique<BaseFloatParameter>(ID::output, "Output dB", -24.0f, 12.0f, 0.0f, 0.5f));
    // Focus: share of the pulled sound that plays as pure tones on the notes; Ring: how long they sound
    params.add(std::make_unique<BaseFloatParameter>(ID::focus, "Focus %", 0.0f, 100.0f, 50.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::ring, "Ring s", 0.02f, 4.0f, 0.3f, 0.01f));
    // attack pass: each hit's attack plays at once, the engine's own late copy of it is muted
    params.add(std::make_unique<BaseFloatParameter>(ID::edge, "Edge %", 0.0f, 100.0f, 100.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::sensitivity, "Sens %", 0.0f, 100.0f, 50.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::hold, "Hold ms", 1.0f, 30.0f, 6.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::fade, "Fade ms", 5.0f, 100.0f, 25.0f, 1.0f));

    // ---- milestone 3: the warp curve ----
    // float parameters with their own value text (In / Out / Pivot run 0..1 = 20 Hz .. 20 kHz, log)
    using ToText = std::function<String(float)>;
    auto F = [&](const String& id, const String& name, float lo, float hi, float def, float step, ToText text) {
        NormalisableRange<float> range(lo, hi, step);
        params.add(std::make_unique<AudioParameterFloat>(
            ParameterID(id, 1), name, range, def,
            AudioParameterFloatAttributes().withStringFromValueFunction([text](float v, int) { return text(v); })));
    };
    const ToText pct = [](float v) { return String(int(std::lround(v))) + " %"; };
    const ToText signedPct = [](float v) { return (v > 0.5f ? "+" : "") + String(int(std::lround(v))) + " %"; };
    const ToText hz = [](float v) { return hzText(hzOf(v)); };
    const ToText st = [](float v) { return (v > 0.05f ? "+" : "") + String(v, 1) + " st"; };
    const ToText count = [](float v) { return String(int(std::lround(v))); };
    F(ID::warp, "Warp", 0.0f, 100.0f, 100.0f, 1.0f, pct);
    F(ID::shift, "Shift", -24.0f, 24.0f, 0.0f, 0.1f, st);
    F(ID::bend, "Bend", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    F(ID::pivot, "Pivot", 0.0f, 1.0f, vOfHz(1000.0f), 0.0f, hz);
    F(ID::smooth, "Smooth", 0.0f, 100.0f, 100.0f, 1.0f, pct);
    F(ID::points, "Points", 0.0f, float(veya::kMaxPoints), 0.0f, 1.0f, count);
    F(ID::point, "Point", 1.0f, float(veya::kMaxPoints), 1.0f, 1.0f, count);
    for (int i = 0; i < veya::kMaxPoints; ++i) {
        // unused points sit spread over the range, on the straight line
        const float v = float(i + 1) / float(veya::kMaxPoints + 1);
        F(pointId(i, "in"), "In " + String(i + 1), 0.0f, 1.0f, v, 0.0f, hz);
        F(pointId(i, "out"), "Out " + String(i + 1), 0.0f, 1.0f, v, 0.0f, hz);
        F(pointId(i, "size"), "Size " + String(i + 1), -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    }
    // soft buttons; ADD / DEL / CURVES act in their callbacks (a press can be shorter than an audio
    // block) and the housekeeping thread releases them again
    params.add(std::make_unique<BaseBoolParameter>(ID::addpoint, "Add", false, [this](const String&, bool on) {
        if (on) addPoint();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::delpoint, "Del", false, [this](const String&, bool on) {
        if (on) deletePoint();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::curves, "Curves", false, [this](const String&, bool on) {
        if (on) nextPreset();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::ch1, "Ch 1", true));
    params.add(std::make_unique<BaseBoolParameter>(ID::ch2, "Ch 2", true));
    params.add(std::make_unique<BaseBoolParameter>(ID::ch3, "Ch 3", true));
    params.add(std::make_unique<BaseBoolParameter>(ID::ch4, "Ch 4", true));
    // ---- milestone 4: tunings ----
    params.add(std::make_unique<BaseChoiceParameter>(ID::source, "Source",
                                                     StringArray{ "Scale", "Chord", "Scale+Chord" }, 0));
    F(ID::glide, "Glide", 0.0f, 200.0f, 0.0f, 1.0f, [](float v) { return String(int(std::lround(v))) + " ms"; });
    // ---- milestone 5: shaping ----
    F(ID::purity, "Purity", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    // Time and Energy are gone (CPU: a pass over the whole spectrum each, every frame of every lane;
    // a spectral sustain / transient keeper and a tilt + squeeze are other modules' work). Their
    // parameters stay, unused, so the parameters after them keep their positions (MIDI mappings).
    F(ID::time, "Unused 1", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    F(ID::energy, "Unused 2", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    params.add(std::make_unique<BaseChoiceParameter>(ID::shapecv, "Unused 3",
                                                     StringArray{ "Purity", "-", "-" }, 0));
    // ---- milestone 6: modulation ----
    F(ID::modrate, "Rate", 0.0f, 100.0f, 57.0f, 0.5f, [](float v) {
        const float hz = modRateHz(v);
        return String(hz, hz < 1.0f ? 2 : 1) + " Hz";
    });
    params.add(std::make_unique<BaseChoiceParameter>(ID::modshape, "Shape",
                                                     StringArray{ "Sine", "Triangle", "S&H", "Perlin", "8-Step" }, 0));
    params.add(std::make_unique<BaseChoiceParameter>(ID::modtarget, "Target", modTargetNames(), int(T_WARP)));
    F(ID::modamount, "Amount", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    F(ID::folamount, "Follow", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    params.add(std::make_unique<BaseChoiceParameter>(ID::foltarget, "F Target", modTargetNames(), int(T_ATTRACT)));
    F(ID::life, "Life", -100.0f, 100.0f, 0.0f, 1.0f, signedPct);
    F(ID::foltime, "F Time", 0.0f, 100.0f, 50.0f, 0.5f,
      [](float v) { return String(int(std::lround(1000.0f * followSec(v)))) + " ms"; });
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "In 1",   "In 2",   "In 3",       "In 4",     "Note 1",  "Note 2",
                                        "Note 3", "Note 4", "Attract CV", "Warp CV", "Shift CV", "Shape CV" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Out 1",   "Out 2",   "Out 3",   "Out 4",  "Onset",
                                        "Pitch 1", "Pitch 2", "Level 1", "Level 2" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));  // 5 ms trigger pulses
    onsetTrig_ = 0;
    mods_.prepare(sampleRate_);
    cpuMeter_.prepare(newSampleRate);
}

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    // held notes on the module's channel (0 = all) make the chord, whatever the system menu's
    // "note input" says (the base class only passes notes on when that is on)
    if (message.isNoteOnOrOff() && (midiChannel() == 0 || message.getChannel() == int(midiChannel()))) {
        const int n = message.getNoteNumber() & 127;
        const uint32_t bit = 1u << (n & 31);
        if (message.isNoteOn())
            held_[size_t(n >> 5)].fetch_or(bit, std::memory_order_relaxed);
        else
            held_[size_t(n >> 5)].fetch_and(~bit, std::memory_order_relaxed);
    }
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

void PluginProcessor::midiToXml(XmlElement* xml) {
    BaseProcessor::midiToXml(xml);
    midiIn_.toXml(xml, String(getMidiInId()));
}

void PluginProcessor::midiFromXml(XmlElement* xml) {
    midiIn_.fromXml(xml);  // points MIDI_IN at the id the remembered device has now
    BaseProcessor::midiFromXml(xml);
}

float PluginProcessor::laneGate(int l) {
    return uiGate_[size_t(l)].exchange(0.0f, std::memory_order_relaxed);
}

float PluginProcessor::laneLevel(int l) {
    return uiLevel_[size_t(l)].exchange(0.0f, std::memory_order_relaxed);
}

String PluginProcessor::tuningName() {
    const int r = jlimit(0, 11, int(val(params_.root) + 0.5f));
    const int s = jlimit(0, fileScale(), int(val(params_.scale) + 0.5f));
    String name;
    if (s == fileScale()) {
        const String path = tuningFile();
        bool kbm;
        {
            const ScopedLock l(fileLock_);
            kbm = fileKbm_[fileSlot_.load()];
        }
        name = path.isEmpty() ? String("no file") : File(path).getFileNameWithoutExtension();
        if (path.isNotEmpty() && !kbm) name = String(kRootNames[r]) + " " + name;
    } else {
        name = String(kRootNames[r]) + " " + veya::builtinName(s);
    }
    const int src = jlimit(0, 2, int(val(params_.source) + 0.5f));
    if (src == 1) return chordCount_.load() > 0 ? String("chord") : name + " (no chord)";
    if (src == 2) return name + " & chord";
    return name;
}

veya::Tuning PluginProcessor::tuning() {
    return uiTuning_[uiTuningSlot_.load(std::memory_order_acquire)];
}

String PluginProcessor::chordText() {
    String t;
    const int n = std::min(chordCount_.load(std::memory_order_relaxed), kMaxChord);
    for (int i = 0; i < n; ++i) t << (i ? " " : "") << noteName(chordHz_[size_t(i)].load(std::memory_order_relaxed));
    return t;
}

// ---- tunings ----

bool PluginProcessor::readTuningFile(const String& path, veya::Tuning& t, bool& kbm, String& description,
                                     String& error) {
    const File f(path);
    if (!f.existsAsFile()) {
        error = "not found";
        return false;
    }
    if (f.getSize() > 256 * 1024) {
        error = "too big for a .scl";
        return false;
    }
    veya::ScalaFile scl;
    std::string err;
    if (!veya::parseScl(f.loadFileAsString().toStdString(), scl, err)) {
        error = err;
        return false;
    }
    t = scl.tuning;
    description = String(scl.description).trim();
    kbm = false;
    const File k = f.withFileExtension(".kbm");
    if (k.existsAsFile() && k.getSize() < 64 * 1024) {
        veya::Kbm map;
        if (!veya::parseKbm(k.loadFileAsString().toStdString(), map, err)) {
            error = ".kbm: " + String(err);
            return false;
        }
        t = veya::applyKbm(t, map);
        kbm = true;
    }
    return true;
}

bool PluginProcessor::loadTuningFile(const String& path, String& error, bool select) {
    veya::Tuning t;
    bool kbm = false;
    String description;
    if (!readTuningFile(path, t, kbm, description, error)) return false;
    {
        const ScopedLock l(fileLock_);
        const int slot = 1 - fileSlot_.load();
        fileTuning_[slot] = t;
        fileKbm_[slot] = kbm;
        fileSlot_.store(slot, std::memory_order_release);
        fileGen_.fetch_add(1, std::memory_order_release);
        filePath_ = path;
    }
    if (select) set(params_.scale, float(fileScale()));
    if (stateLink_) stateLink_->announce();  // the grid macros remember what is loaded now
    return true;
}

String PluginProcessor::tuningFile() const {
    const ScopedLock l(fileLock_);
    return filePath_;
}

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute("tuningfile", tuningFile());
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    const String path = xml->getStringAttribute("tuningfile");
    String error;
    if (path.isNotEmpty() && !loadTuningFile(path, error, false))
        fprintf(stderr, "veya: tuning %s: %s\n", path.toRawUTF8(), error.toRawUTF8());
}

bool PluginProcessor::TuningKey::operator==(const TuningKey& o) const {
    if (scale != o.scale || root != o.root || source != o.source || fileGen != o.fileGen) return false;
    for (int i = 0; i < 4; ++i)
        if (held[i] != o.held[i] || patched[i] != o.patched[i] || (patched[i] && cents[i] != o.cents[i])) return false;
    return true;
}

// noteCv: the four Note inputs' first samples (1.0 = 5 V); NaN when not patched
void PluginProcessor::updateTuning(const float* noteCv) {
    TuningKey k;
    k.scale = jlimit(0, fileScale(), int(val(params_.scale) + 0.5f));
    k.root = jlimit(0, 11, int(val(params_.root) + 0.5f));
    k.source = jlimit(0, 2, int(val(params_.source) + 0.5f));
    k.fileGen = fileGen_.load(std::memory_order_acquire);
    for (int i = 0; i < 4; ++i) {
        k.held[i] = held_[size_t(i)].load(std::memory_order_relaxed);
        k.patched[i] = !std::isnan(noteCv[i]);
        if (!k.patched[i]) continue;
        // 1 V/oct, 0 V = C4; a CV that wobbles by less than 3 cents does not rebuild the tuning
        const int c = int(std::lround(noteCv[i] * 5.0f * 1200.0f));
        k.cents[i] = key_.patched[i] && std::abs(c - key_.cents[i]) <= 3 ? key_.cents[i] : c;
    }
    if (k == key_ && tuningId_ != 0) return;
    key_ = k;

    if (k.fileGen != fileCopyGen_) {
        const int slot = fileSlot_.load(std::memory_order_acquire);
        fileCopy_ = fileTuning_[slot];
        fileCopyKbm_ = fileKbm_[slot];
        fileCopyGen_ = k.fileGen;
    }
    veya::Tuning base;
    if (k.scale == fileScale() && fileCopyGen_ != 0) {
        base = fileCopy_;
        if (!fileCopyKbm_) base.rootHz = 440.0f * std::exp2(float(k.root - 9) / 12.0f);  // degree 0 on Root (C4 octave)
    } else {
        base = veya::builtin(std::min(k.scale, veya::builtinCount() - 1), k.root);
    }
    // the chord: the patched Note inputs, then held MIDI notes
    float hz[kMaxChord];
    int n = 0;
    for (int i = 0; i < 4 && n < kMaxChord; ++i)
        if (k.patched[i]) hz[n++] = 261.6256f * std::exp2(float(k.cents[i]) / 1200.0f);
    for (int note = 0; note < 128 && n < kMaxChord; ++note)
        if (k.held[note >> 5] & (1u << (note & 31))) hz[n++] = 440.0f * std::exp2(float(note - 69) / 12.0f);
    for (int i = 0; i < n; ++i) chordHz_[size_t(i)].store(hz[i], std::memory_order_relaxed);
    chordCount_.store(n, std::memory_order_relaxed);

    if (k.source == 1 && n > 0)
        tuning_ = veya::chordTuning(hz, n);
    else if (k.source == 2 && n > 0)
        tuning_ = veya::scaleAndChord(base, hz, n);
    else
        tuning_ = base;  // Scale, or no chord to follow
    ++tuningId_;
    const int ui = 1 - uiTuningSlot_.load(std::memory_order_relaxed);
    uiTuning_[ui] = tuning_;
    uiTuningSlot_.store(ui, std::memory_order_release);
}

// ---- the curve ----

void PluginProcessor::set(RangedAudioParameter& p, float plain) {
    p.beginChangeGesture();
    p.setValueNotifyingHost(p.convertTo0to1(plain));
    p.endChangeGesture();
}

int PluginProcessor::pointCount() const {
    return jlimit(0, veya::kMaxPoints, int(std::lround(val(params_.points))));
}

int PluginProcessor::selectedPoint() const {
    const int n = pointCount();
    return n == 0 ? -1 : jlimit(0, n - 1, int(std::lround(val(params_.point))) - 1);
}

const char* PluginProcessor::presetName(int i) {
    return i >= 0 && i < kPresets ? kPresetList[i].name : "";
}

veya::WarpSettings PluginProcessor::warpSettings() const {
    veya::WarpSettings w;
    w.count = pointCount();
    for (int i = 0; i < w.count; ++i) {
        w.points[i].inHz = hzOf(val(*params_.in[size_t(i)]));
        w.points[i].outHz = hzOf(val(*params_.out[size_t(i)]));
        w.points[i].size = val(*params_.size[size_t(i)]) / 100.0f;
    }
    w.warp = val(params_.warp) / 100.0f;
    w.shift = val(params_.shift);
    w.bend = val(params_.bend) / 100.0f;
    w.pivotHz = hzOf(val(params_.pivot));
    w.smooth = val(params_.smooth) / 100.0f;
    return w;
}

// a new point goes in the middle of the widest gap between the points (in octaves), on the
// curve as it is, so adding one changes nothing until it is moved
void PluginProcessor::addPoint() {
    const int n = pointCount();
    if (n >= veya::kMaxPoints) return;
    std::vector<float> u{ 0.0f, 1.0f };
    for (int i = 0; i < n; ++i) u.push_back(val(*params_.in[size_t(i)]));
    std::sort(u.begin(), u.end());
    float best = -1.0f, at = 0.5f;
    for (size_t i = 0; i + 1 < u.size(); ++i)
        if (u[i + 1] - u[i] > best) {
            best = u[i + 1] - u[i];
            at = 0.5f * (u[i] + u[i + 1]);
        }
    const float outHz = veya::curveHz(warpSettings(), hzOf(at));
    set(*params_.in[size_t(n)], at);
    set(*params_.out[size_t(n)], vOfHz(outHz));
    set(*params_.size[size_t(n)], 0.0f);
    set(params_.points, float(n + 1));
    set(params_.point, float(n + 1));
}

void PluginProcessor::deletePoint() {
    const int n = pointCount(), sel = selectedPoint();
    if (sel < 0) return;
    for (int i = sel; i + 1 < n; ++i) {
        set(*params_.in[size_t(i)], val(*params_.in[size_t(i + 1)]));
        set(*params_.out[size_t(i)], val(*params_.out[size_t(i + 1)]));
        set(*params_.size[size_t(i)], val(*params_.size[size_t(i + 1)]));
    }
    set(params_.points, float(n - 1));
    set(params_.point, float(jlimit(1, std::max(1, n - 1), sel + 1)));
}

void PluginProcessor::nextPreset() {
    const int p = (lastPreset_.load(std::memory_order_relaxed) + 1) % kPresets;
    lastPreset_.store(p, std::memory_order_relaxed);
    const Preset& pr = kPresetList[p];
    for (int i = 0; i < pr.count; ++i) {
        set(*params_.in[size_t(i)], vOfHz(pr.in[i]));
        set(*params_.out[size_t(i)], vOfHz(pr.out[i]));
        set(*params_.size[size_t(i)], 0.0f);
    }
    set(params_.points, float(pr.count));
    set(params_.point, 1.0f);
}

void PluginProcessor::releaseButtons() {
    for (auto* p : { &params_.addPoint, &params_.delPoint, &params_.curves })
        if (p->getValue() > 0.5f) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(0.0f);
            p->endChangeGesture();
        }
}

// every 2 s: diagnostics; if the MIDI input's id has gone (USB re-enumerated), reconnect by name
void PluginProcessor::housekeeping() {
    if (File("/tmp/veya-debug").exists()) writeDebugState();
    const String to = midiIn_.reconnect(String(getMidiInId()));
    if (to.isNotEmpty()) setMidiInDevice(to.toStdString());
}

// From a shell on the SSP: touch /tmp/veya-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "cpu " << String(cpuMeter_.average() * 100.0f, 1) << " %  peak " << String(cpuMeter_.peak() * 100.0f, 1)
      << " %\n";
    t << "audio blocks " << int(audioBlocks()) << "  rate " << sampleRate_ << "  delay " << latencyMs() << " ms\n";
    t << "tuning " << tuningName() << "  attraction " << val(params_.attraction) << " %  focus " << val(params_.focus)
      << " %  ring " << val(params_.ring) << " s\n";
    t << "edge " << val(params_.edge) << " %  sensitivity " << val(params_.sensitivity) << " %  hold " << val(params_.hold)
      << " ms  fade " << val(params_.fade) << " ms\n";
    t << "tuning file " << tuningFile() << "  source " << int(val(params_.source)) << "  glide " << val(params_.glide)
      << " ms  chord " << chordText() << "\n";
    t << "purity " << val(params_.purity) << " %\n";
    t << "mod: lfo " << String(mods_.lfo(), 2) << " at " << String(mods_.rate(), 2) << " Hz (shape "
      << int(val(params_.modShape)) << ", " << val(params_.modAmount) << " % -> " << int(val(params_.modTarget))
      << ")  follower " << String(mods_.follower(), 2) << " (" << val(params_.folAmount) << " % -> "
      << int(val(params_.folTarget)) << ")  life " << val(params_.life) << " %\n";
    for (int q = 0; q < 2; ++q)
      t << "pitch " << (q + 1) << " " << String(5.0f * pitchOut_[q], 3) << " V  level " << String(5.0f * levelOut_[q], 2) << " V  ";
    t << "\n";
    const auto w = warpSettings();
    t << "warp " << int(w.warp * 100) << " %  shift " << w.shift << " st  bend " << int(w.bend * 100) << " %  pivot "
      << hzText(w.pivotHz) << "  smooth " << int(w.smooth * 100) << " %  points " << w.count << "\n";
    for (int i = 0; i < w.count; ++i)
        t << "  point " << (i + 1) << "  " << hzText(w.points[i].inHz) << " -> " << hzText(w.points[i].outHz)
          << "  size " << int(w.points[i].size * 100) << " %\n";
    for (int l = 0; l < veya::kLanes; ++l)
        t << "lane " << (l + 1) << (laneActive(l) ? " on " : " off") << "  peaks " << lanePeaks(l) << "  pulled "
          << lanePulled(l) << "\n";
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiIn_.name() << ")  channel " << midiChannel() << "\n";
    File("/tmp/veya-state.txt").replaceWithText(t);
}

// ---- audio ----

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int n = std::min(buffer.getNumSamples(), kMaxBlock);
    const int chans = buffer.getNumChannels();
    if (chans < veya::kLanes || n <= 0) return;

    // a lane runs while its input is patched and its CH button is on; an unpatched input is silence
    // (its channel may hold anything), a lane switched off passes its input straight through
    bool active[veya::kLanes];
    float* io[veya::kLanes];
    int view = -1;
    for (int l = 0; l < veya::kLanes; ++l) {
        const bool patched = isInputEnabled(unsigned(l));
        active[l] = patched && params_.ch[size_t(l)]->getValue() > 0.5f;
        if (!patched) buffer.clear(l, 0, n);
        io[l] = buffer.getWritePointer(l);
        if (view < 0 && active[l]) view = l;
    }
    viewLane_.store(std::max(view, 0), std::memory_order_relaxed);

    // CV inputs, once per block (their first sample; 1.0 = 5 V); read before any output is written
    // (Note 1 shares its channel with the Onset output)
    auto cv = [&](int ch) { return chans > ch && isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    float noteCv[4];
    for (int i = 0; i < 4; ++i)
        noteCv[i] = chans > I_NOTE1 + i && isInputEnabled(unsigned(I_NOTE1 + i)) ? buffer.getSample(I_NOTE1 + i, 0)
                                                                                : std::nanf("");
    updateTuning(noteCv);

    // modulation: the LFO and the follower of the active lanes' input level (read before the engine
    // writes over it); each adds to its target
    float inPeak = 0.0f;
    for (int l = 0; l < veya::kLanes; ++l)
        if (active[l]) inPeak = std::max(inPeak, buffer.getMagnitude(l, 0, n));
    mods_.process(n, inPeak, modRateHz(val(params_.modRate)), veya::LfoShape(jlimit(0, 4, int(val(params_.modShape) + 0.5f))),
                  val(params_.life) / 100.0f, followSec(val(params_.folTime)));
    float mod[T_COUNT] = {};
    mod[jlimit(0, int(T_COUNT) - 1, int(val(params_.modTarget) + 0.5f))] += mods_.lfo() * val(params_.modAmount) / 100.0f;
    mod[jlimit(0, int(T_COUNT) - 1, int(val(params_.folTarget) + 0.5f))] +=
        mods_.follower() * val(params_.folAmount) / 100.0f;
    if (audioBlocks_.load(std::memory_order_relaxed) % 4 == 0) {
        modWarp_[0] = mod[T_WARP];
        modWarp_[1] = 12.0f * mod[T_SHIFT];
        modWarp_[2] = mod[T_BEND];
    }

    veya::Settings s;
    s.attraction = jlimit(0.0f, 2.0f, (val(params_.attraction) + cv(I_ATTRACT) * 100.0f) / 100.0f + mod[T_ATTRACT]);
    s.root = jlimit(0, 11, int(val(params_.root) + 0.5f));
    s.scale = jlimit(0, veya::builtinCount() - 1, int(val(params_.scale) + 0.5f));
    s.speed = veya::Speed(jlimit(int(veya::kNormal), 2, int(val(params_.speed) + 0.5f)));  // no Tight
    s.mix = jlimit(0.0f, 1.0f, val(params_.mix) + mod[T_MIX]);
    s.focus = jlimit(0.0f, 1.0f, val(params_.focus) / 100.0f + mod[T_FOCUS]);
    s.ring = val(params_.ring);
    s.edge = jlimit(0.0f, 1.0f, val(params_.edge) / 100.0f + mod[T_EDGE]);
    s.sensitivity = val(params_.sensitivity) / 100.0f;
    s.hold = val(params_.hold) / 1000.0f;
    s.fade = val(params_.fade) / 1000.0f;
    s.warp = warpSettings();
    // Warp and Shift CV and their modulation, in steps (0.5 %, 0.01 st) so a still CV does not
    // rebuild the warp table
    s.warp.warp = jlimit(0.0f, 1.0f, std::round((s.warp.warp + cv(I_WARP) + modWarp_[0]) * 200.0f) / 200.0f);
    s.warp.shift += std::round((cv(I_SHIFT) * 60.0f + modWarp_[1]) * 100.0f) / 100.0f;  // 1 V/oct
    s.warp.bend = jlimit(-1.0f, 1.0f, std::round((s.warp.bend + modWarp_[2]) * 200.0f) / 200.0f);
    s.tuning = &tuning_;
    s.tuningId = tuningId_;
    s.glide = val(params_.glide) / 1000.0f;
    // Purity; the Shape CV (+-5 V = +-100 %, in 0.5 % steps) adds to it. Time and Energy are gone
    // (s.time, s.energy stay 0: the engine skips its shaping pass)
    float purity = val(params_.purity) / 100.0f;
    if (isInputEnabled(I_SHAPE)) purity = jlimit(-1.0f, 1.0f, std::round((purity + cv(I_SHAPE)) * 200.0f) / 200.0f);
    s.purity = jlimit(-1.0f, 1.0f, purity + mod[T_PURITY]);
    s.viewLane = std::max(view, 0);
    engine_.set(s);
    latencyMs_.store(1000.0f * float(engine_.latency()) / sampleRate_, std::memory_order_relaxed);

    engine_.process(io, active, n);

    const float gain = Decibels::decibelsToGain(val(params_.output));
    for (int l = 0; l < veya::kLanes; ++l) {
        float peak = 0.0f;
        if (active[l]) {
            if (gain != 1.0f) buffer.applyGain(l, 0, n, gain);
            peak = buffer.getMagnitude(l, 0, n);
        }
        uiActive_[size_t(l)].store(active[l], std::memory_order_relaxed);
        uiPeaks_[size_t(l)].store(engine_.lane(l).peaks(), std::memory_order_relaxed);
        uiPulled_[size_t(l)].store(engine_.lane(l).moved(), std::memory_order_relaxed);
        auto& gt = uiGate_[size_t(l)];
        const float gv = !active[l] ? 0.0f : engine_.lane(l).onsetAt() >= 0 ? 1.0f : engine_.lane(l).gate();
        gt.store(std::max(gt.load(std::memory_order_relaxed), gv), std::memory_order_relaxed);
        auto& u = uiLevel_[size_t(l)];
        u.store(std::max(u.load(std::memory_order_relaxed), peak), std::memory_order_relaxed);
    }
    // Onset: a 5 ms trigger from the sample lane 1's gate opened on
    if (chans > O_ONSET) {
        const int at = active[0] ? engine_.lane(0).onsetAt() : -1;
        float* t = buffer.getWritePointer(O_ONSET);
        for (int i = 0; i < n; ++i) {
            if (i == at) onsetTrig_ = trigLength_;
            t[i] = onsetTrig_ > 0 ? 1.0f : 0.0f;
            if (onsetTrig_ > 0) --onsetTrig_;
        }
    }
    // Pitch 1-2 / Level 1-2: the two loudest notes lane 1's tuning snaps to. A pitch holds while its
    // note is gone; a level jumps up and falls over 30 ms, ramped across the block.
    {
        const auto& l0 = engine_.lane(0);
        const float fall = std::exp(-float(n) / (sampleRate_ * 0.03f));
        for (int q = 0; q < 2; ++q) {
            float target = 0.0f;
            if (active[0] && q < l0.snapNotes()) {
                pitchOut_[q] = std::log2(l0.snapHz(q) / 261.6256f) / 5.0f;
                const float a = l0.snapAmp(q);
                target = a > 0.001f ? jlimit(0.0f, 1.0f, 1.0f + std::log10(a) / 3.0f) : 0.0f;
            }
            const float from = levelOut_[q];
            levelOut_[q] = target >= from ? target : target + (from - target) * fall;
            if (chans > O_PITCH1 + q) FloatVectorOperations::fill(buffer.getWritePointer(O_PITCH1 + q), pitchOut_[q], n);
            if (chans > O_LEVEL1 + q) {
                float* lv = buffer.getWritePointer(O_LEVEL1 + q);
                const float step = (levelOut_[q] - from) / float(n);
                for (int i = 0; i < n; ++i) lv[i] = from + step * float(i + 1);
            }
        }
    }
    for (int i = n; i < buffer.getNumSamples(); ++i)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < std::min(chans, int(O_MAX)); ++o) buffer.setSample(o, i, 0.0f);
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
