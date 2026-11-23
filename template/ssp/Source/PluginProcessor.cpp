#include "PluginProcessor.h"

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "ssp/EditorHost.h"

namespace {

constexpr float kTrigThreshold = 0.2f;   // ~1 V on the SSP's ±5 V range (1.0 = 5 V)
constexpr float kTrigHysteresis = 0.1f;  // falls below this to re-arm
constexpr int kMidiTicksPerStep = 6;     // 24 PPQN, 16th-note steps

const char* kMidiInTag = "MIDI_IN";           // written by ssp::BaseProcessor
const char* kMidiInNameTag = "MIDI_IN_NAME";  // added here: reconnect by name
const char* kStateTag = "TMPL_STATE";         // example of plugin state outside the parameters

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
    outR_.assign(kMaxBlock, 0.0f);
    events_.reserve(kMaxEvents);
    init();
    midiTransportInput(true);  // MIDI start resets (off by default in the base class)

    house_ = std::thread([this] {
        int tick = 0;
        while (!quit_.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            releaseTriggers();
            if (++tick % 20 == 0 && !quit_.load()) housekeeping();
        }
    });

    // State link: lets the grid macros on the Pi snapshot and recall this module (StateLink.h).
    // This template has nothing to load by name; a sample plugin returns its kit / pack here.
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
    hooks.skip = { "play" };  // triggers are not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("tmpl", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    if (house_.joinable()) house_.join();
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : decay(*apvt.getParameter(ID::decay)),
      pitch(*apvt.getParameter(ID::pitch)),
      level(*apvt.getParameter(ID::level)),
      velocity(*apvt.getParameter(ID::velocity)),
      chance(*apvt.getParameter(ID::chance)),
      seed(*apvt.getParameter(ID::seed)),
      clockSrc(*apvt.getParameter(ID::clocksrc)),
      bpm(*apvt.getParameter(ID::bpm)),
      play(*apvt.getParameter(ID::play)) {
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);

    params.add(std::make_unique<BaseFloatParameter>(ID::decay, "Decay s", 0.02f, 4.0f, 0.4f));
    params.add(std::make_unique<BaseFloatParameter>(ID::pitch, "Pitch", -24.0f, 24.0f, 0.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::level, "Output", 0.0f, 2.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::velocity, "Velocity", 0.0f, 1.0f, 0.8f));
    params.add(std::make_unique<BaseFloatParameter>(ID::chance, "Chance", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseIntParameter>(ID::seed, "Seed", 1, 9999, 1));
    params.add(std::make_unique<BaseChoiceParameter>(ID::clocksrc, "Clock",
                                                     StringArray{ "auto", "internal", "clock in", "midi" }, 0));
    params.add(std::make_unique<BaseFloatParameter>(ID::bpm, "Int BPM", 60.0f, 240.0f, 120.0f, 1.0f));
    // momentary soft button: the callback catches presses shorter than an audio block;
    // the housekeeping thread releases it again
    params.add(std::make_unique<BaseBoolParameter>(ID::play, "Play", false, [this](const String&, bool on) {
        if (on) play();
    }));
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "Clock", "Reset", "Trig", "Pitch", "Chance" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Mix L", "Mix R", "Hit" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    sampleRate_ = float(newSampleRate);
    engine_.prepare(sampleRate_);
    trigLength_ = std::max(1, int(sampleRate_ * 0.005f));  // 5 ms trigger pulses
}

// ---- from other threads (MIDI thread, UI) ----

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

void PluginProcessor::midiNoteInput(unsigned note, unsigned velocity) {
    if (velocity == 0) return;
    const uint32_t w = noteWrite_.load(std::memory_order_relaxed);
    noteFifo_[w % kNoteFifo].store((note << 8) | (velocity & 0x7f), std::memory_order_relaxed);
    noteWrite_.store(w + 1, std::memory_order_release);
}

void PluginProcessor::onMidiClock(double) {
    midiClockTicks_.fetch_add(1, std::memory_order_relaxed);
}

void PluginProcessor::onMidiStart(double) {
    midiStart_.store(true, std::memory_order_relaxed);
}

void PluginProcessor::releaseTriggers() {
    auto& p = params_.play;
    if (p.getValue() > 0.5f) {
        p.beginChangeGesture();
        p.setValueNotifyingHost(0.0f);
        p.endChangeGesture();
    }
}

// ---- state ----

void PluginProcessor::customToXml(XmlElement* xml) {
    xml->setAttribute(kStateTag, 1);  // e.g. the loaded kit / pack path, a pattern index, ...
}

void PluginProcessor::customFromXml(XmlElement* xml) {
    (void)xml->getIntAttribute(kStateTag, 1);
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
    if (File("/tmp/tmpl-debug").exists()) writeDebugState();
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

// From a shell on the SSP: touch /tmp/tmpl-debug -> this file every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "audio blocks " << int(audioBlocks()) << "\n";
    t << "clock source " << int(activeClock()) << " (0 auto 1 internal 2 clock in 3 midi)  step " << uiStep() << "\n";
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiInName_ << ")  channel " << midiChannel()
      << "  clock input " << int(midiClockInput()) << "\n";
    t << "hits since last dump " << int(hitsSeen_.exchange(0)) << "\n";
    File("/tmp/tmpl-state.txt").replaceWithText(t);
}

// ---- audio ----

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    const int sz = std::min(buffer.getNumSamples(), kMaxBlock);

    events_.clear();
    auto addEvent = [this](int offset, BlockEvent::Kind kind, float a = 0, float b = 0) {
        if (int(events_.size()) < kMaxEvents) events_.push_back(BlockEvent{ offset, kind, a, b });
    };

    // CV, read once per block (±5 V = ±1.0)
    auto cv = [&](int ch) { return isInputEnabled(unsigned(ch)) ? buffer.getSample(ch, 0) : 0.0f; };
    tmpl::Settings s;
    s.decay = val(params_.decay);
    s.pitch = val(params_.pitch) + cv(I_PITCH) * 60.0f;  // 1 V/oct: 0.2 per volt -> 12 semitones
    s.chance = jlimit(0.0f, 1.0f, val(params_.chance) + cv(I_CHANCE));
    s.level = val(params_.level);
    s.seed = uint32_t(val(params_.seed) + 0.5f);
    engine_.set(s);
    const float vel = val(params_.velocity);

    if (stopRequest_.exchange(false)) engine_.stop();
    if (midiStart_.exchange(false)) {
        addEvent(0, BlockEvent::RESET);
        midiTickCount_ = 0;
    }

    // MIDI clock (24 ppqn -> 16ths), at the start of the block
    int midiSteps = 0;
    const int ticks = midiClockTicks_.exchange(0);
    if (ticks > 0) samplesSinceMidiClock_ = 0;
    for (int t = 0; t < ticks; ++t)
        if (midiTickCount_++ % kMidiTicksPerStep == 0) ++midiSteps;
    const bool midiClockRunning = samplesSinceMidiClock_ < int(sampleRate_ * 0.6f);
    samplesSinceMidiClock_ = std::min(samplesSinceMidiClock_ + sz, 1 << 30);

    // MIDI notes and the PLAY button, at the start of the block
    const uint32_t w = noteWrite_.load(std::memory_order_acquire);
    if (w - noteRead_ > uint32_t(kNoteFifo)) noteRead_ = w - kNoteFifo;
    for (; noteRead_ != w; ++noteRead_) {
        const uint32_t v = noteFifo_[noteRead_ % kNoteFifo].load(std::memory_order_relaxed);
        addEvent(0, BlockEvent::TRIG, float(v & 0x7f) / 127.0f, float(int(v >> 8) - 60));  // C4 = as set
    }
    if (playRequest_.exchange(false)) addEvent(0, BlockEvent::TRIG, vel);

    int clock = jlimit(0, 3, int(val(params_.clockSrc) + 0.5f));
    if (clock == CLK_AUTO) clock = isInputEnabled(I_CLOCK) ? CLK_INPUT : midiClockRunning ? CLK_MIDI : CLK_INTERNAL;
    activeClock_.store(clock, std::memory_order_relaxed);
    if (clock == CLK_MIDI)
        for (int i = 0; i < midiSteps; ++i) addEvent(0, BlockEvent::STEP);
    const double stepsPerSample = val(params_.bpm) * 4.0 / 60.0 / sampleRate_;

    // scan every input sample before anything is written to the shared buffer
    for (int i = 0; i < sz; ++i) {
        if (clock == CLK_INPUT) {
            if (edge(buffer.getSample(I_CLOCK, i), clockHigh_)) addEvent(i, BlockEvent::STEP);
        } else if (clock == CLK_INTERNAL) {
            internalPhase_ += stepsPerSample;
            if (internalPhase_ >= 1.0) {
                internalPhase_ -= 1.0;
                addEvent(i, BlockEvent::STEP);
            }
        }
        if (isInputEnabled(I_RESET) && edge(buffer.getSample(I_RESET, i), resetHigh_)) {
            addEvent(i, BlockEvent::RESET);
            internalPhase_ = 1.0;  // the next sample is step 1
        }
        if (isInputEnabled(I_TRIG)) {
            const float v = buffer.getSample(I_TRIG, i);
            if (edge(v, trigHigh_)) addEvent(i, BlockEvent::TRIG, jlimit(0.3f, 1.0f, v));
        }
    }

    // render in segments between events (events_ is in time order: block-start events first)
    int pos = 0;
    int hitOffsets[16];
    int nHits = 0;
    for (const auto& e : events_) {
        if (e.offset > pos) {
            engine_.render(outL_.data() + pos, outR_.data() + pos, e.offset - pos);
            pos = e.offset;
        }
        const uint32_t before = engine_.hits();
        switch (e.kind) {
            case BlockEvent::STEP: engine_.step(); break;
            case BlockEvent::RESET: engine_.reset(); break;
            case BlockEvent::TRIG: engine_.trigger(e.a, e.b); break;
        }
        if (engine_.hits() != before && nHits < 16) hitOffsets[nHits++] = e.offset;
    }
    if (pos < sz) engine_.render(outL_.data() + pos, outR_.data() + pos, sz - pos);
    hitsSeen_.fetch_add(uint32_t(nHits), std::memory_order_relaxed);

    // outputs (inputs are all read by now)
    int h = 0;
    for (int i = 0; i < sz; ++i) {
        while (h < nHits && hitOffsets[h] <= i) {
            hitTrig_ = trigLength_;
            ++h;
        }
        buffer.setSample(O_MIX_L, i, outL_[size_t(i)]);
        buffer.setSample(O_MIX_R, i, outR_[size_t(i)]);
        buffer.setSample(O_HIT, i, hitTrig_ > 0 ? 1.0f : 0.0f);
        if (hitTrig_ > 0) --hitTrig_;
    }
    for (int i = sz; i < buffer.getNumSamples(); ++i)  // only if the host sent more than kMaxBlock
        for (int o = 0; o < O_MAX; ++o) buffer.setSample(o, i, 0.0f);

    // for the screen
    uint32_t pattern = 0;
    for (int k = 0; k < tmpl::kSteps; ++k)
        if (engine_.stepFires(k)) pattern |= 1u << k;
    uiPattern_.store(pattern, std::memory_order_relaxed);
    uiStep_.store(engine_.currentStep(), std::memory_order_relaxed);
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}
