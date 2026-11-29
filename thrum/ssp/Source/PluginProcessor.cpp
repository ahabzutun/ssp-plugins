#include "PluginProcessor.h"

#include <cmath>

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "GateClient.h"
#include "ssp/EditorHost.h"

namespace {

const char* kMidiInTag = "MIDI_IN";           // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";  // added here: reconnect by name

constexpr float kXLo = 30.0f, kXHi = 16000.0f;
constexpr float kAtkLo = 0.3f, kAtkHi = 200.0f;
constexpr float kRelLo = 10.0f, kRelHi = 2000.0f;
constexpr float kRatioInf = 20.95f;   // the ratio encoder's top step shows "inf"
constexpr float kThrCvDb = 24.0f;     // THR CV: +-5 V (+-1.0) = +-24 dB

float logMap(float v, float lo, float hi) { return lo * std::pow(hi / lo, jlimit(0.0f, 1.0f, v)); }
float logUnmap(float x, float lo, float hi) { return std::log(x / lo) / std::log(hi / lo); }

String hzText(float f) {
    return f < 1000.0f ? String(int(std::lround(f))) + " Hz" : String(f / 1000.0f, f < 10000.0f ? 2 : 1) + " kHz";
}
String msText(float ms) {
    return ms < 10.0f ? String(ms, 1) + " ms" : ms < 1000.0f ? String(int(std::lround(ms))) + " ms" : String(ms / 1000.0f, 2) + " s";
}

}  // namespace

float PluginProcessor::xoverHz(float v) { return logMap(v, kXLo, kXHi); }
float PluginProcessor::attackMs(float v) { return logMap(v, kAtkLo, kAtkHi); }
float PluginProcessor::releaseMs(float v) { return logMap(v, kRelLo, kRelHi); }

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    init();
    for (auto* p : getParameters()) p->addListener(this);

    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            if (++tick % 20 == 0 && !quit_.load()) housekeeping();
        }
    });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h).
    // Thrum loads nothing by name: everything is in the parameters.
    StateLink::Hooks hooks;
    hooks.current = [] { return String(); };
    hooks.load = [](const String& name) { return name.isEmpty(); };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    stateLink_ = std::make_unique<StateLink>("thrum", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    if (house_.joinable()) house_.join();
    for (auto* p : getParameters()) p->removeListener(this);
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : input(*apvt.getParameter(ID::input)),
      output(*apvt.getParameter(ID::output)),
      mix(*apvt.getParameter(ID::mix)),
      link(*apvt.getParameter(ID::link)),
      bands(*apvt.getParameter(ID::bands)),
      x1(*apvt.getParameter(ID::x1)),
      x2(*apvt.getParameter(ID::x2)),
      x3(*apvt.getParameter(ID::x3)),
      thr{ apvt.getParameter(ID::thr1), apvt.getParameter(ID::thr2), apvt.getParameter(ID::thr3),
           apvt.getParameter(ID::thr4) },
      ratio{ apvt.getParameter(ID::ratio1), apvt.getParameter(ID::ratio2), apvt.getParameter(ID::ratio3),
             apvt.getParameter(ID::ratio4) },
      atk{ apvt.getParameter(ID::atk1), apvt.getParameter(ID::atk2), apvt.getParameter(ID::atk3),
           apvt.getParameter(ID::atk4) },
      rel{ apvt.getParameter(ID::rel1), apvt.getParameter(ID::rel2), apvt.getParameter(ID::rel3),
           apvt.getParameter(ID::rel4) },
      mk{ apvt.getParameter(ID::mk1), apvt.getParameter(ID::mk2), apvt.getParameter(ID::mk3),
          apvt.getParameter(ID::mk4) },
      byp{ apvt.getParameter(ID::byp1), apvt.getParameter(ID::byp2), apvt.getParameter(ID::byp3),
           apvt.getParameter(ID::byp4) },
      solo{ apvt.getParameter(ID::solo1), apvt.getParameter(ID::solo2), apvt.getParameter(ID::solo3),
            apvt.getParameter(ID::solo4) },
      detect(*apvt.getParameter(ID::detect)),
      knee(*apvt.getParameter(ID::knee)),
      range(*apvt.getParameter(ID::range)),
      linkAmt(*apvt.getParameter(ID::linkamt)),
      bypass(*apvt.getParameter(ID::bypass)),
      lift{ apvt.getParameter(ID::lift1), apvt.getParameter(ID::lift2), apvt.getParameter(ID::lift3),
            apvt.getParameter(ID::lift4) },
      bandRange{ apvt.getParameter(ID::range1), apvt.getParameter(ID::range2), apvt.getParameter(ID::range3),
                 apvt.getParameter(ID::range4) },
      autoRel(*apvt.getParameter(ID::autorel)) {
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);
    // float parameters with their own value text (what the encoder row shows)
    using ToText = std::function<String(float)>;
    auto F = [&](const char* id, const String& name, float lo, float hi, float def, float step, ToText text) {
        NormalisableRange<float> range(lo, hi, step);
        params.add(std::make_unique<AudioParameterFloat>(
            ParameterID(id), name, range, def,
            AudioParameterFloatAttributes().withStringFromValueFunction([text](float v, int) { return text(v); })));
    };
    const ToText dB = [](float v) { return (v > 0.05f ? "+" : "") + String(v, 1) + " dB"; };
    const ToText pct = [](float v) { return String(int(std::lround(v * 100.0f))) + " %"; };
    const ToText hz = [](float v) { return hzText(xoverHz(v)); };
    const ToText atk = [](float v) { return msText(attackMs(v)); };
    const ToText rel = [](float v) { return msText(releaseMs(v)); };
    const ToText ratio = [](float v) { return v >= kRatioInf ? String("inf : 1") : String(v, 1) + " : 1"; };
    const ToText range = [](float v) { return String(int(std::lround(v))) + " dB"; };

    // MAIN
    F(ID::input, "Input", -24.0f, 24.0f, 0.0f, 0.1f, dB);
    F(ID::output, "Output", -24.0f, 24.0f, 0.0f, 0.1f, dB);
    F(ID::mix, "Mix", 0.0f, 1.0f, 1.0f, 0.0f, pct);
    params.add(std::make_unique<BaseChoiceParameter>(ID::link, "Link",
                                                     StringArray{ "indep", "front/rear", "left/right", "all" }, 1));
    // SPLIT
    params.add(std::make_unique<BaseChoiceParameter>(ID::bands, "Bands", StringArray{ "2", "3", "4" }, 1));
    F(ID::x1, "X1", 0.0f, 1.0f, logUnmap(150.0f, kXLo, kXHi), 0.0f, hz);
    F(ID::x2, "X2", 0.0f, 1.0f, logUnmap(1500.0f, kXLo, kXHi), 0.0f, hz);
    F(ID::x3, "X3", 0.0f, 1.0f, logUnmap(6000.0f, kXLo, kXHi), 0.0f, hz);
    // BAND 1..4 (band 1 = lowest)
    const char* thrIds[] = { ID::thr1, ID::thr2, ID::thr3, ID::thr4 };
    const char* ratioIds[] = { ID::ratio1, ID::ratio2, ID::ratio3, ID::ratio4 };
    const char* atkIds[] = { ID::atk1, ID::atk2, ID::atk3, ID::atk4 };
    const char* relIds[] = { ID::rel1, ID::rel2, ID::rel3, ID::rel4 };
    for (int k = 0; k < 4; ++k) {
        const String b(k + 1);
        F(thrIds[k], "Thresh " + b, -60.0f, 0.0f, -18.0f, 0.1f, dB);
        F(ratioIds[k], "Ratio " + b, 1.0f, 21.0f, 3.0f, 0.1f, ratio);
        F(atkIds[k], "Attack " + b, 0.0f, 1.0f, logUnmap(10.0f, kAtkLo, kAtkHi), 0.0f, atk);
        F(relIds[k], "Release " + b, 0.0f, 1.0f, logUnmap(150.0f, kRelLo, kRelHi), 0.0f, rel);
    }
    // GAIN
    const char* mkIds[] = { ID::mk1, ID::mk2, ID::mk3, ID::mk4 };
    for (int k = 0; k < 4; ++k) F(mkIds[k], "Makeup " + String(k + 1), -12.0f, 24.0f, 0.0f, 0.1f, dB);
    // DETECT
    params.add(std::make_unique<BaseChoiceParameter>(ID::detect, "Detect", StringArray{ "peak", "rms" }, 0));
    F(ID::knee, "Knee", 0.0f, 24.0f, 6.0f, 0.1f, [](float v) { return String(v, 1) + " dB"; });
    F(ID::range, "Range", 0.0f, 48.0f, 48.0f, 1.0f, range);
    F(ID::linkamt, "Link amt", 0.0f, 1.0f, 1.0f, 0.0f, pct);
    // soft buttons (toggles) and the left arrow
    const char* bypIds[] = { ID::byp1, ID::byp2, ID::byp3, ID::byp4 };
    const char* soloIds[] = { ID::solo1, ID::solo2, ID::solo3, ID::solo4 };
    for (int k = 0; k < 4; ++k) params.add(std::make_unique<BaseBoolParameter>(bypIds[k], "Byp " + String(k + 1), false));
    for (int k = 0; k < 4; ++k) params.add(std::make_unique<BaseBoolParameter>(soloIds[k], "Solo " + String(k + 1), false));
    params.add(std::make_unique<BaseBoolParameter>(ID::bypass, "Bypass", false));
    // milestone 4: lift (upward compression), range per band, auto release
    const char* liftIds[] = { ID::lift1, ID::lift2, ID::lift3, ID::lift4 };
    const char* rangeIds[] = { ID::range1, ID::range2, ID::range3, ID::range4 };
    for (int k = 0; k < 4; ++k)
        F(liftIds[k], "Lift " + String(k + 1), 0.0f, 18.0f, 0.0f, 0.1f,
          [](float v) { return v < 0.05f ? String("off") : "+" + String(v, 1) + " dB"; });
    for (int k = 0; k < 4; ++k) F(rangeIds[k], "Range " + String(k + 1), 0.0f, 48.0f, 48.0f, 1.0f, range);
    F(ID::autorel, "Auto rel", 0.0f, 1.0f, 0.0f, 0.0f, [](float v) {
        return v < 0.005f ? String("off") : String(int(std::lround(v * 100.0f))) + " %";
    });
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "In FL", "In FR", "In RL", "In RR", "Thresh", "Mix", "Key" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Out FL", "Out FR", "Out RL", "Out RR", "GR 1", "GR 2", "GR 3", "GR 4" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    sampleRate_ = float(newSampleRate);
    comp_.prepare(sampleRate_);
    settingsValid_ = false;
    cpuMeter_.prepare(newSampleRate);
}

// ---- from other threads ----

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

PluginProcessor::UiMeters PluginProcessor::uiMeters() {
    UiMeters m{};
    m.bands = activeBands_.load(std::memory_order_relaxed);
    for (int k = 0; k < thrum::kMaxBands; ++k)
        for (int l = 0; l < thrum::kLanes; ++l)
            m.grDb[k][l] = uiGr_[size_t(k * thrum::kLanes + l)].exchange(0.0f, std::memory_order_relaxed);
    for (int k = 0; k < thrum::kMaxBands; ++k) {
        m.levelDb[k] = uiLevel_[size_t(k)].load(std::memory_order_relaxed);
        m.liftDb[k] = uiLift_[size_t(k)].load(std::memory_order_relaxed);
    }
    for (int l = 0; l < thrum::kLanes; ++l) {
        const float i = uiIn_[size_t(l)].exchange(0.0f, std::memory_order_relaxed);
        const float o = uiOut_[size_t(l)].exchange(0.0f, std::memory_order_relaxed);
        m.in[l] = i > 1e-6f ? 20.0f * std::log10(i) : -120.0f;
        m.out[l] = o > 1e-6f ? 20.0f * std::log10(o) : -120.0f;
    }
    return m;
}

// ---- state: everything is in the parameters ----

void PluginProcessor::customToXml(XmlElement*) {
}

void PluginProcessor::customFromXml(XmlElement*) {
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
    if (File("/tmp/thrum-debug").exists()) writeDebugState();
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

// From a shell on the SSP: touch /tmp/thrum-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "sample rate " << int(sampleRate_) << "  block " << lastBlockSize_.load() << "  tick " << comp_.tickLength()
      << "  audio blocks " << int(audioBlocks()) << "\n";
    t << "cpu " << String(cpuMeter_.average() * 100.0f, 2) << " %  peak " << String(cpuMeter_.peak() * 100.0f, 1)
      << " %\n";
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nbands " << activeBands() << "  GR dB (FL FR RL RR):\n";
    for (int k = 0; k < activeBands(); ++k) {
        t << "  band " << (k + 1) << ":";
        for (int l = 0; l < thrum::kLanes; ++l)
            t << " " << String(uiGr_[size_t(k * thrum::kLanes + l)].load(std::memory_order_relaxed), 1);
        t << "\n";
    }
    {
        auto& st = sspkit::frameStats();  // the screen (all Thrum instances together), since the last dump
        t << "screen: frames " << st.calls.exchange(0) << " painted " << st.painted.exchange(0) << " bar overlays "
          << st.overlays.exchange(0) << "\n";
    }
    t << "MIDI in '" << String(getMidiInId()) << "' (" << midiInName_ << ")  channel " << midiChannel() << "\n";
    File("/tmp/thrum-state.txt").replaceWithText(t);
}

// ---- audio ----

thrum::Settings PluginProcessor::readSettings(float thrCv, float mixCv) {
    auto& p = params_;
    thrum::Settings s;
    s.bands = 2 + jlimit(0, 2, int(val(p.bands) + 0.5f));
    s.xover = { { xoverHz(val(p.x1)), xoverHz(val(p.x2)), xoverHz(val(p.x3)) } };
    for (size_t k = 0; k < 4; ++k) {
        auto& b = s.band[k];
        b.thresholdDb = val(*p.thr[k]);
        const float r = val(*p.ratio[k]);
        b.ratio = r >= kRatioInf ? 1000.0f : r;
        b.attackMs = attackMs(val(*p.atk[k]));
        b.releaseMs = releaseMs(val(*p.rel[k]));
        b.makeupDb = val(*p.mk[k]);
        b.bypass = val(*p.byp[k]) > 0.5f;
        b.solo = val(*p.solo[k]) > 0.5f;
        b.liftDb = val(*p.lift[k]);
        b.rangeDb = val(*p.bandRange[k]);
    }
    s.autoRelease = val(p.autoRel);
    s.inputDb = val(p.input);
    s.outputDb = val(p.output);
    s.mix = jlimit(0.0f, 1.0f, val(p.mix) + mixCv);  // +5 V = +100 %
    s.link = thrum::Link(jlimit(0, 3, int(val(p.link) + 0.5f)));
    s.linkAmount = val(p.linkAmt);
    s.detect = val(p.detect) > 0.5f ? thrum::Detect::Rms : thrum::Detect::Peak;
    s.kneeDb = val(p.knee);
    s.rangeDb = val(p.range);
    s.thresholdOffsetDb = thrCv * kThrCvDb;
    s.bypass = val(p.bypass) > 0.5f;
    return s;
}

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    BaseProcessor::processBlock(buffer, midiMessages);
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int n = std::min(buffer.getNumSamples(), kMaxBlock);
    const int chans = buffer.getNumChannels();
    lastBlockSize_.store(n, std::memory_order_relaxed);
    if (chans < thrum::kLanes || n <= 0) return;

    // CV, read once per block, before any output is written (GR outputs share channels 4..7).
    // The settings are rebuilt only when a parameter or a CV value changed.
    auto cv = [&](int ch) { return ch < chans && isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    const float thrCv = cv(I_THR), mixCv = cv(I_MIX);
    const uint32_t serial = paramSerial_.load(std::memory_order_relaxed);
    if (!settingsValid_ || serial != settingsSerial_ || thrCv != lastThrCv_ || mixCv != lastMixCv_) {
        settingsSerial_ = serial;  // read before the values: a change during the read comes again
        lastThrCv_ = thrCv;
        lastMixCv_ = mixCv;
        settingsValid_ = true;
        comp_.set(readSettings(thrCv, mixCv));
        activeBands_.store(comp_.settings().bands, std::memory_order_relaxed);
    }

    // an unpatched audio input is silence (its channel may hold anything)
    for (int c = 0; c < thrum::kLanes; ++c)
        if (!isInputEnabled(unsigned(c))) buffer.clear(c, 0, n);

    float* ch[thrum::kLanes];
    for (int c = 0; c < thrum::kLanes; ++c) ch[c] = buffer.getWritePointer(c);
    float* gr[thrum::kMaxBands];
    for (int k = 0; k < thrum::kMaxBands; ++k) {
        const int o = O_GR1 + k;
        gr[k] = o < chans && isOutputEnabled(unsigned(o)) ? buffer.getWritePointer(o) : nullptr;
    }
    // KEY: an external sidechain through its own crossover (the engine reads each tick of it before
    // writing that tick of GR 3, which shares its channel)
    const bool key = I_KEY < chans && isInputEnabled(I_KEY);
    keyActive_.store(key, std::memory_order_relaxed);
    comp_.process(ch, n, gr, key ? buffer.getReadPointer(I_KEY) : nullptr);
    for (int i = n; i < buffer.getNumSamples(); ++i)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < std::min(chans, int(O_MAX)); ++o) buffer.setSample(o, i, 0.0f);

    // for the screen
    const auto& m = comp_.meters();
    for (int k = 0; k < thrum::kMaxBands; ++k)
        for (int l = 0; l < thrum::kLanes; ++l) {  // the most since the UI last looked
            auto& u = uiGr_[size_t(k * thrum::kLanes + l)];
            u.store(std::max(u.load(std::memory_order_relaxed), m.grMaxDb[size_t(k)][size_t(l)]),
                    std::memory_order_relaxed);
        }
    for (int k = 0; k < thrum::kMaxBands; ++k) {
        uiLevel_[size_t(k)].store(m.levelDb[size_t(k)], std::memory_order_relaxed);
        uiLift_[size_t(k)].store(m.liftDb[size_t(k)], std::memory_order_relaxed);
    }
    for (int l = 0; l < thrum::kLanes; ++l) {
        auto& in = uiIn_[size_t(l)];
        auto& out = uiOut_[size_t(l)];
        in.store(std::max(in.load(std::memory_order_relaxed), m.inPeak[size_t(l)]), std::memory_order_relaxed);
        out.store(std::max(out.load(std::memory_order_relaxed), m.outPeak[size_t(l)]), std::memory_order_relaxed);
    }
    comp_.clearPeaks();
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
