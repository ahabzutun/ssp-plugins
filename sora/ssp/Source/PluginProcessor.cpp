#include "PluginProcessor.h"

#include <chrono>
#include <cmath>

#include "ahz/Wav.h"

#include "PluginEditor.h"
#include "PluginMiniEditor.h"
#include "ssp/EditorHost.h"

namespace {

constexpr float kGateOn = 0.2f;   // ~1 V on the SSP's +-5 V range (1.0 = 5 V)
constexpr float kGateOff = 0.1f;  // falls below this to re-arm

bool edge(float v, bool& high) {
    if (!high && v > kGateOn) {
        high = true;
        return true;
    }
    if (high && v < kGateOff) high = false;
    return false;
}

}  // namespace

constexpr int PluginProcessor::kSizes[5];
constexpr int PluginProcessor::kOverlaps[3];

PluginProcessor::PluginProcessor() : PluginProcessor(getBusesProperties(), createParameterLayout()) {
}

PluginProcessor::PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                                 AudioProcessorValueTreeState::ParameterLayout layout)
    : BaseProcessor(ioLayouts, std::move(layout)), params_(vts()) {
    init();

    instanceId_ = String::toHexString(Random::getSystemRandom().nextInt()).paddedLeft('0', 8);
    frostThread_ = std::thread([this] { frostLoop(); });
    house_.start(100, [this](unsigned tick) {  // common/sspkit/Housekeeper.h
        perfDump_.write(cpuMeter_);  // touch /tmp/ssp-perf (PerfDump.h)
        housekeeping(tick);
    });

    // State link: lets the grid macros on the Pi snapshot and recall the parameters (StateLink.h).
    // Sora's content is per layer (frosts, the patch's layer files): nothing single is reported as loaded.
    StateLink::Hooks hooks;
    hooks.current = [] { return String(); };
    hooks.load = [](const String&) { return false; };
    hooks.channel = [this] { return midiChannel(); };
    hooks.sendMidi = [this](const MidiMessage& m) {
        if (!isConnectedMidiOut(getMidiOutId())) return;
        MidiBuffer b;
        b.addEvent(m, 0);
        sendMidiMessagesNow(b);
    };
    hooks.processor = this;
    hooks.skip = { "grab", "clear" };  // triggers are not part of a snapshot
    stateLink_ = std::make_unique<StateLink>("sora", std::move(hooks));
}

PluginProcessor::~PluginProcessor() {
    if (stateLink_) stateLink_->stop();
    quit_.store(true);
    house_.stop();
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        taskQuit_ = true;
    }
    taskCv_.notify_all();
    if (frostThread_.joinable()) frostThread_.join();
    // audio has stopped by now: engineSlot_ frees the engines
}

PluginProcessor::PluginParams::PluginParams(AudioProcessorValueTreeState& apvt)
    : morph(*apvt.getParameter(ID::morph)),
      front(*apvt.getParameter(ID::front)),
      flow(*apvt.getParameter(ID::flow)),
      glide(*apvt.getParameter(ID::glide)),
      fade(*apvt.getParameter(ID::fade)),
      drift(*apvt.getParameter(ID::drift)),
      capture(*apvt.getParameter(ID::capture)),
      mix(*apvt.getParameter(ID::mix)),
      target(*apvt.getParameter(ID::target)),
      grabs(*apvt.getParameter(ID::grabs)),
      direction(*apvt.getParameter(ID::direction)),
      level(*apvt.getParameter(ID::level)),
      size(*apvt.getParameter(ID::size)),
      overlap(*apvt.getParameter(ID::overlap)),
      frz{ apvt.getParameter(ID::frz1), apvt.getParameter(ID::frz2), apvt.getParameter(ID::frz3),
           apvt.getParameter(ID::frz4) },
      frzAll(*apvt.getParameter(ID::frzall)),
      grab(*apvt.getParameter(ID::grab)),
      clear(*apvt.getParameter(ID::clear)),
      blur(*apvt.getParameter(ID::blur)),
      thin(*apvt.getParameter(ID::thin)),
      tilt(*apvt.getParameter(ID::tilt)),
      shift(*apvt.getParameter(ID::shift)),
      notes(*apvt.getParameter(ID::notes)),
      shapeOn(*apvt.getParameter(ID::shapeon)),
      room(*apvt.getParameter(ID::room)),
      spread(*apvt.getParameter(ID::spread)),
      rotate(*apvt.getParameter(ID::rotate)) {
}

AudioProcessorValueTreeState::ParameterLayout PluginProcessor::createParameterLayout() {
    using namespace ssp;
    AudioProcessorValueTreeState::ParameterLayout params;
    BaseProcessor::addBaseParameters(params);

    // MORPH
    params.add(std::make_unique<BaseFloatParameter>(ID::morph, "Morph", 0.0f, 3.0f, 0.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::front, "Front", 0.0f, 1.0f, 0.3f));
    params.add(std::make_unique<BaseFloatParameter>(ID::flow, "Flow", 0.0f, 1.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::glide, "Glide s", 0.0f, 5.0f, 0.3f));
    // FREEZE
    params.add(std::make_unique<BaseFloatParameter>(ID::fade, "Fade s", 0.01f, 10.0f, 0.3f));
    params.add(std::make_unique<BaseFloatParameter>(ID::drift, "Drift", 0.0f, 1.0f, 0.1f));
    params.add(std::make_unique<BaseFloatParameter>(ID::capture, "Capture", 1.0f, 16.0f, 4.0f, 1.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::mix, "Mix", 0.0f, 1.0f, 1.0f));
    // LAYERS
    params.add(std::make_unique<BaseChoiceParameter>(ID::target, "Target",
                                                     StringArray{ "next", "A", "B", "C", "D" }, 0));
    params.add(std::make_unique<BaseChoiceParameter>(ID::grabs, "Freeze", StringArray{ "captures", "holds" }, 0));
    params.add(std::make_unique<BaseChoiceParameter>(ID::direction, "Front dir", StringArray{ "up", "down" }, 0));
    params.add(std::make_unique<BaseFloatParameter>(ID::level, "Output", 0.0f, 2.0f, 1.0f));
    // SETUP
    params.add(std::make_unique<BaseChoiceParameter>(ID::size, "FFT size",
                                                     StringArray{ "1024", "2048", "4096", "8192", "16384" }, 3));
    params.add(std::make_unique<BaseChoiceParameter>(ID::overlap, "Overlap", StringArray{ "4", "8", "16" }, 1));
    // buttons: freeze per channel and all (toggles), capture and clear (momentary: the callback
    // catches presses shorter than a block, the housekeeping thread releases them)
    params.add(std::make_unique<BaseBoolParameter>(ID::frz1, "Frz FL", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::frz2, "Frz FR", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::frz3, "Frz RL", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::frz4, "Frz RR", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::frzall, "Frz all", false));
    params.add(std::make_unique<BaseBoolParameter>(ID::grab, "Capture", false, [this](const String&, bool on) {
        if (on) requestCapture();
    }));
    params.add(std::make_unique<BaseBoolParameter>(ID::clear, "Clear", false, [this](const String&, bool on) {
        if (on) requestClear();
    }));
    // SHAPE (milestone 4)
    params.add(std::make_unique<BaseFloatParameter>(ID::blur, "Blur", 0.0f, 1.0f, 0.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::thin, "Thin", 0.0f, 1.0f, 0.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::tilt, "Tilt", -1.0f, 1.0f, 0.0f));
    params.add(std::make_unique<BaseFloatParameter>(ID::shift, "Shift st", -24.0f, 24.0f, 0.0f, 0.1f));
    params.add(std::make_unique<BaseChoiceParameter>(ID::notes, "Notes", StringArray{ "off", "shift" }, 1));
    // frozen only: live channels pass through with no inverse FFT (about half a live channel's CPU)
    params.add(std::make_unique<BaseChoiceParameter>(ID::shapeon, "Shape", StringArray{ "all", "frozen" }, 0));
    // ROOM (milestone 5a): frozen partials placed around the quad ring of outputs
    params.add(std::make_unique<BaseChoiceParameter>(ID::room, "Room", StringArray{ "off", "on" }, 0));
    params.add(std::make_unique<BaseFloatParameter>(ID::spread, "Spread", 0.0f, 1.0f, 0.5f));
    params.add(std::make_unique<BaseFloatParameter>(ID::rotate, "Rotate", -1.0f, 1.0f, 0.0f));
    // Parameters added after the first release go HERE, at the end: the SSP stores MIDI mappings
    // by parameter position, so inserting one earlier moves every mapping after it.
    return params;
}

const String PluginProcessor::getInputBusName(int i) {
    static const char* names[I_MAX] = { "In FL",  "In FR",  "In RL",   "In RR", "Frz FL", "Frz FR",
                                        "Frz RL", "Frz RR", "Capture", "Morph", "Shift" };
    return i >= 0 && i < I_MAX ? String(names[i]) : "ZZIn-" + String(i);
}

const String PluginProcessor::getOutputBusName(int i) {
    static const char* names[O_MAX] = { "Out FL", "Out FR", "Out RL", "Out RR" };
    return i >= 0 && i < O_MAX ? String(names[i]) : "ZZOut-" + String(i);
}

void PluginProcessor::prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) {
    BaseProcessor::prepareToPlay(newSampleRate, estimatedSamplesPerBlock);
    sampleRate_.store(float(newSampleRate));
    cpuMeter_.prepare(newSampleRate);
    rebuildEngineIfNeeded();  // the first engine is built here, later ones by housekeeping
}

float PluginProcessor::latencyMs() const {
    const int n = fftSize(), o = fftOverlap();
    const float sr = curRate_.load(std::memory_order_relaxed);
    if (n <= 0 || o <= 0 || sr <= 0.0f) return 0.0f;
    return 1000.0f * float(n + n / o / 2) / sr;
}

PluginProcessor::ChannelView PluginProcessor::channelView(int ch) const {
    ChannelView v;
    if (ch < 0 || ch >= 4) return v;
    const auto& a = view_[size_t(ch)];
    v.freeze = a.freeze.load(std::memory_order_relaxed);
    v.morph = a.morph.load(std::memory_order_relaxed);
    v.active = a.active.load(std::memory_order_relaxed);
    v.frozen = a.frozen.load(std::memory_order_relaxed);
    for (int l = 0; l < sora::kLayers; ++l) v.partials[size_t(l)] = a.partials[size_t(l)].load(std::memory_order_relaxed);
    return v;
}

// ---- from other threads ----

void PluginProcessor::handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) {
    if (quit_.load()) return;
    if (stateLink_ && stateLink_->handleMidi(message)) return;
    // notes on our channel (0 = omni) retune the frozen sound: C3 (60) = no shift, latched
    const bool ours = midiChannel() == 0 || message.getChannel() == midiChannel();
    if (ours && message.isNoteOn() && val(params_.notes) > 0.5f)
        noteShift_.store(message.getNoteNumber() - 60, std::memory_order_relaxed);
    BaseProcessor::handleIncomingMidiMessage(source, message);
}

void PluginProcessor::releaseTriggers() {
    for (auto* p : { &params_.grab, &params_.clear })
        if (p->getValue() > 0.5f) {
            p->beginChangeGesture();
            p->setValueNotifyingHost(0.0f);
            p->endChangeGesture();
        }
}

// FFT size, overlap or sample rate changed: prepare a new engine here (allocation is fine on this
// thread) and hand it to the audio thread. It starts empty; once the audio thread has switched, the
// old engine comes back here and its layers are analysed again into the new one (carryLayers).
// Changing size twice within 100 ms carries the layers of the last engine only.
void PluginProcessor::rebuildEngineIfNeeded() {
    std::lock_guard<std::mutex> lock(rebuildMutex_);
    const float sr = sampleRate_.load();
    if (sr <= 0.0f) return;
    const int n = kSizes[jlimit(0, 4, int(val(params_.size) + 0.5f))];
    const int o = kOverlaps[jlimit(0, 2, int(val(params_.overlap) + 0.5f))];
    if (n == curSize_.load() && o == curOverlap_.load() && sr == curRate_.load()) {
        // a replaced engine: its layers go into the new one (analysed again at the new size)
        engineSlot_.collect([this](sora::Spectral* old) { carryLayers(old); });
        return;
    }
    auto* e = new sora::Spectral();
    if (!e->prepare(sr, { n, o })) {
        delete e;
        return;
    }
    // several Soras in one patch: spread their step grids over the hop (golden ratio per instance)
    static std::atomic<int> instances{ 0 };
    if (gridPhase_ < 0.0f) gridPhase_ = std::fmod(0.6180339887f * float(instances.fetch_add(1)), 1.0f);
    e->setGridPhase(gridPhase_);
    engineSlot_.offer(e);
    curSize_.store(n);
    curOverlap_.store(o);
    curRate_.store(sr);
    fprintf(stderr, "sora: engine N %d overlap %d at %.0f Hz, latency %d samples\n", n, o, double(sr), e->latency());
}

void PluginProcessor::housekeeping(unsigned tick) {
    releaseTriggers();
    rebuildEngineIfNeeded();
    if (tick % 10 == 5) autoSaveScan();
    if (tick % 20 == 0) {
        if (File("/tmp/sora-debug").exists()) writeDebugState();
        const String to = midiIn_.reconnect(String(getMidiInId()));
        if (to.isNotEmpty()) setMidiInDevice(to.toStdString());
    }
}

// ---- state ----

void PluginProcessor::midiToXml(XmlElement* xml) {
    BaseProcessor::midiToXml(xml);
    midiIn_.toXml(xml, String(getMidiInId()));
    // the layers: a WAV per filled layer (a frost, or its autosaved source), analysed again on load
    auto* fx = xml->createNewChildElement("SoraLayers");
    {
        std::lock_guard<std::mutex> lock(frostMutex_);
        fx->setAttribute("id", instanceId_);
    }
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < sora::kLayers; ++l) {
            if (view_[size_t(c)].partials[size_t(l)].load() <= 0) continue;
            bool frost = false;
            const String path = layerFile(c, l, &frost);
            if (path.isEmpty()) continue;
            auto* e = fx->createNewChildElement("Layer");
            e->setAttribute("ch", c);
            e->setAttribute("layer", l);
            e->setAttribute("path", path);
            e->setAttribute("frost", frost);
        }
}

void PluginProcessor::midiFromXml(XmlElement* xml) {
    midiIn_.fromXml(xml);
    BaseProcessor::midiFromXml(xml);
    if (auto* fx = xml ? xml->getChildByName("SoraLayers") : nullptr) {
        {
            std::lock_guard<std::mutex> lock(frostMutex_);
            if (fx->getStringAttribute("id").isNotEmpty()) instanceId_ = fx->getStringAttribute("id");
        }
        FrostTask t;
        t.kind = FrostTask::Restore;
        for (auto* e : fx->getChildWithTagNameIterator("Layer")) {
            RestoreItem it;
            it.ch = jlimit(0, 3, e->getIntAttribute("ch"));
            it.layer = jlimit(0, sora::kLayers - 1, e->getIntAttribute("layer"));
            it.path = e->getStringAttribute("path");
            it.frost = e->getBoolAttribute("frost");
            if (it.path.isNotEmpty()) t.items.push_back(std::move(it));
        }
        if (!t.items.empty()) pushTask(std::move(t));
    }
}

// From a shell on the SSP: touch /tmp/sora-debug -> /tmp/sora-state.txt every 2 s; rm to stop.
void PluginProcessor::writeDebugState() {
    String t;
    t << "time " << Time::getCurrentTime().toString(true, true) << "\n";
    t << "engine N " << fftSize() << " overlap " << fftOverlap() << " rate " << String(curRate_.load(), 0)
      << " latency " << String(latencyMs(), 1) << " ms\n";
    t << "cpu " << String(cpuMeter_.average() * 100.0f, 1) << " %  peak " << String(cpuMeter_.peak() * 100.0f, 1)
      << " %\n";
    t << "audio blocks " << int(audioBlocks()) << "  captures since last dump " << int(capturesSeen_.exchange(0))
      << "\n";
    t << "params morph " << String(val(params_.morph), 2) << " glide " << String(val(params_.glide), 2) << " front "
      << String(val(params_.front), 2) << " flow " << String(val(params_.flow), 2) << " fade "
      << String(val(params_.fade), 2) << " drift " << String(val(params_.drift), 2) << " capture "
      << String(val(params_.capture), 1) << " blur " << String(val(params_.blur), 2) << " thin "
      << String(val(params_.thin), 2) << " tilt " << String(val(params_.tilt), 2) << " shift "
      << String(val(params_.shift), 1) << " shape " << (val(params_.shapeOn) < 0.5f ? "live+frozen" : "frozen")
      << " room " << (val(params_.room) > 0.5f ? "on" : "off") << " spread " << String(val(params_.spread), 2)
      << " rotate " << String(val(params_.rotate), 2) << "\n";
    for (int c = 0; c < 4; ++c) {
        const auto v = channelView(c);
        t << "ch " << c << (v.active ? " active" : " off") << "  freeze " << String(v.freeze, 2) << "  morph "
          << String(v.morph, 2) << "  partials";
        for (int l = 0; l < sora::kLayers; ++l) t << " " << v.partials[size_t(l)];
        t << "\n";
    }
    t << "inputs patched:";
    for (int i = 0; i < I_MAX; ++i)
        if (isInputEnabled(unsigned(i))) t << " " << getInputBusName(i);
    t << "\noutputs patched:";
    for (int i = 0; i < O_MAX; ++i)
        if (isOutputEnabled(unsigned(i))) t << " " << getOutputBusName(i);
    t << "\nMIDI in '" << String(getMidiInId()) << "' (" << midiIn_.name() << ")  channel " << midiChannel() << "\n";
    File("/tmp/sora-state.txt").replaceWithText(t);
}

// ---- audio ----

void PluginProcessor::processBlock(AudioSampleBuffer& buffer, MidiBuffer& midiMessages) {
    CpuMeter::Scope cpuScope(cpuMeter_, buffer.getNumSamples());
    BaseProcessor::processBlock(buffer, midiMessages);
    audioBlocks_.fetch_add(1, std::memory_order_relaxed);
    engineSlot_.apply([](sora::Spectral*) {});  // a rebuilt engine: the old one goes back to the worker
    if (sora::Spectral* en = engineSlot_.active()) {
        // a loaded frost: the engine takes the layer at its next hop boundary (one at a time, so the
        // donor stays alive until then)
        if (!en->importPending())
            importSlot_.apply([en, this](LayerImport* li) {
                for (const auto& sl : li->slots) {
                    en->importLayer(sl.first, sl.second, &li->eng, sl.first, sl.second);
                    // its path belongs to the version the layer gets when the import lands
                    pathPending_[size_t(sl.first)][size_t(sl.second)].store(true, std::memory_order_relaxed);
                }
                importsApplied_.fetch_add(1, std::memory_order_release);
            });
        // SAVE: the layer's source for the frost thread
        const int req = saveReq_.load(std::memory_order_acquire);
        if (req >= 0) {
            saveVer_.store(en->layerVersion(req / 4, req % 4), std::memory_order_relaxed);
            saveLen_.store(en->layerSource(req / 4, req % 4, saveBuf_.data(), int(saveBuf_.size())),
                           std::memory_order_release);
            saveReq_.store(-1, std::memory_order_release);
        }
    }
    sora::Spectral* e = engineSlot_.active();
    const int n = buffer.getNumSamples();
    if (!e) {
        for (int c = 0; c < O_MAX; ++c) buffer.clear(c, 0, n);
        return;
    }

    // ---- read every control input before the audio channels are overwritten ----
    std::array<bool, 4> gate{};
    for (int c = 0; c < 4; ++c) {
        const int in = I_FRZ1 + c;
        if (isInputEnabled(unsigned(in))) {
            edge(buffer.getSample(in, 0), gateHigh_[size_t(c)]);
            gate[size_t(c)] = gateHigh_[size_t(c)];
        }
    }
    bool captureNow = grabRequest_.exchange(false);
    if (isInputEnabled(I_CAPTURE))
        for (int i = 0; i < n; ++i)
            if (edge(buffer.getSample(I_CAPTURE, i), captureHigh_)) captureNow = true;
    const float morphCv = isInputEnabled(I_MORPH) ? buffer.getSample(I_MORPH, 0) : 0.0f;  // 5 V = 3 layers
    const float shiftCv = isInputEnabled(I_SHIFT) ? buffer.getSample(I_SHIFT, 0) : 0.0f;  // 1 V/oct: 1.0 = 5 V
    for (int c = 0; c < 4; ++c)
        if (!isInputEnabled(unsigned(I_IN1 + c))) buffer.clear(I_IN1 + c, 0, n);  // unpatched: silence

    // ---- settings ----
    const float bypassStep = float(n) / (0.02f * float(getSampleRate() > 0 ? getSampleRate() : 48000.0));
    bypassMix_ = bypass_.load() ? std::min(1.0f, bypassMix_ + bypassStep) : std::max(0.0f, bypassMix_ - bypassStep);
    e->setMorph(jlimit(0.0f, 3.0f, val(params_.morph) + morphCv * 3.0f));
    e->setFront(val(params_.front));
    e->setFlow(val(params_.flow));
    e->setMorphGlide(val(params_.glide));
    e->setFade(val(params_.fade));
    e->setDrift(val(params_.drift));
    e->setCapture(val(params_.capture));
    e->setMix(val(params_.mix) * (1.0f - bypassMix_));
    e->setFreezeCaptures(int(val(params_.grabs) + 0.5f) == 0);
    e->setFrontDown(int(val(params_.direction) + 0.5f) == 1);
    e->setBlur(val(params_.blur));
    e->setShapeLive(val(params_.shapeOn) < 0.5f);
    e->setThin(val(params_.thin));
    e->setTilt(val(params_.tilt));
    const float shift = val(params_.shift) + shiftCv * 60.0f +
                        (val(params_.notes) > 0.5f ? float(noteShift_.load(std::memory_order_relaxed)) : 0.0f);
    e->setShift(shift);
    const bool room = val(params_.room) > 0.5f;
    e->setRoom(room);
    e->setSpread(val(params_.spread));
    e->setRotate(val(params_.rotate));
    shiftNow_.store(jlimit(-48.0f, 48.0f, shift), std::memory_order_relaxed);
    const bool all = params_.frzAll.getValue() > 0.5f;
    const int target = jlimit(0, 4, int(val(params_.target) + 0.5f));  // 0 = next, 1..4 = A..D
    for (int c = 0; c < 4; ++c) {
        // Room: a channel with only its input patched still freezes, its partials go to the outputs
        const bool out = isOutputEnabled(unsigned(O_OUT1 + c));
        const bool active = out || (room && isInputEnabled(unsigned(I_IN1 + c)));
        e->setActive(c, active);
        e->setOutput(c, out);
        e->setFreeze(c, all || params_.frz[size_t(c)]->getValue() > 0.5f || gate[size_t(c)]);
        if (captureNow && active) {
            auto& next = nextLayer_[size_t(c)];
            const int layer = target == 0 ? next : target - 1;
            e->requestCapture(c, layer);
            next = (layer + 1) % sora::kLayers;
        }
    }
    if (captureNow) capturesSeen_.fetch_add(1, std::memory_order_relaxed);
    if (clearRequest_.exchange(false))
        for (int c = 0; c < 4; ++c) {
            for (int l = 0; l < sora::kLayers; ++l) e->clearLayer(c, l);
            nextLayer_[size_t(c)] = 0;
        }

    // ---- audio: channels 0..3 in place ----
    float* io[4] = { buffer.getWritePointer(O_OUT1), buffer.getWritePointer(O_OUT2), buffer.getWritePointer(O_OUT3),
                     buffer.getWritePointer(O_OUT4) };
    e->process(io, n);
    const float level = val(params_.level);
    if (level != 1.0f)
        for (int c = 0; c < 4; ++c) buffer.applyGain(c, 0, n, level);

    // ---- for the screen ----
    for (int c = 0; c < 4; ++c) {
        auto& v = view_[size_t(c)];
        v.freeze.store(e->freezeAmount(c), std::memory_order_relaxed);
        v.morph.store(e->morphPosition(c), std::memory_order_relaxed);
        v.active.store(isOutputEnabled(unsigned(O_OUT1 + c)) ||
                           (val(params_.room) > 0.5f && isInputEnabled(unsigned(I_IN1 + c))),
                       std::memory_order_relaxed);
        v.frozen.store(e->frozen(c), std::memory_order_relaxed);
        for (int l = 0; l < sora::kLayers; ++l)
            v.partials[size_t(l)].store(e->layerPartials(c, l), std::memory_order_relaxed);
        const float* b = e->bands(c);
        for (int k = 0; k < sora::kBands; ++k) bands_[size_t(c)][size_t(k)].store(b[k], std::memory_order_relaxed);
        for (int l = 0; l < sora::kLayers; ++l) {  // layer versions: is a loaded frost still what plays?
            const uint32_t ver = e->layerVersion(c, l);
            layerVer_[size_t(c)][size_t(l)].store(ver, std::memory_order_relaxed);
            if (pathPending_[size_t(c)][size_t(l)].load(std::memory_order_relaxed) && !e->importPending()) {
                pathVer_[size_t(c)][size_t(l)].store(ver, std::memory_order_relaxed);
                pathPending_[size_t(c)][size_t(l)].store(false, std::memory_order_relaxed);
            }
        }
        const sora::Spectral::RoomDot* d = e->roomDots(c);
        for (int k = 0; k < sora::Spectral::kRoomSlots; ++k) {
            dotTurn_[size_t(c)][size_t(k)].store(d[k].turn, std::memory_order_relaxed);
            dotLevel_[size_t(c)][size_t(k)].store(d[k].level, std::memory_order_relaxed);
        }
        outOn_[size_t(c)].store(isOutputEnabled(unsigned(O_OUT1 + c)), std::memory_order_relaxed);
    }
}

AudioProcessorEditor* PluginProcessor::createEditor() {
    if (useCompactUI()) return new ssp::EditorHost(this, new PluginMiniEditor(*this), true);
    return new ssp::EditorHost(this, new PluginEditor(*this), false);
}

AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new PluginProcessor();
}

// ---- frosts ----

namespace {
const char* kChName[4] = { "FL", "FR", "RL", "RR" };
String slotName(int ch, int layer) { return String(kChName[ch & 3]) + " " + String::charToString(juce_wchar('A' + layer)); }
}  // namespace

PluginProcessor::FrostInfo PluginProcessor::frostInfo() const {
    std::lock_guard<std::mutex> lock(frostMutex_);
    return { userTasks_.load() > 0, frostStatus_, frostSerial_.load() };
}

// the path that holds what the layer plays now ("" when it was captured over since, or is empty)
String PluginProcessor::layerFile(int ch, int layer, bool* frost) const {
    if (ch < 0 || ch >= 4 || layer < 0 || layer >= sora::kLayers) return {};
    if (pathPending_[size_t(ch)][size_t(layer)].load()) return {};
    if (layerVer_[size_t(ch)][size_t(layer)].load() != pathVer_[size_t(ch)][size_t(layer)].load()) return {};
    std::lock_guard<std::mutex> lock(frostMutex_);
    if (frost) *frost = layerIsFrost_[size_t(ch)][size_t(layer)];
    return layerPath_[size_t(ch)][size_t(layer)];
}

String PluginProcessor::layerFrost(int ch, int layer) const {
    bool frost = false;
    const String p = layerFile(ch, layer, &frost);
    return frost ? p : String();
}

// pending: the path belongs to the version the layer gets when its import lands (the audio thread
// marks it then, and settles it at a block end); otherwise to `ver`
void PluginProcessor::setPath(int ch, int layer, const String& path, bool frost, bool pending, uint32_t ver) {
    {
        std::lock_guard<std::mutex> lock(frostMutex_);
        layerPath_[size_t(ch)][size_t(layer)] = path;
        layerIsFrost_[size_t(ch)][size_t(layer)] = frost;
    }
    // pending: no version yet (the audio thread marks it when it takes the import)
    pathVer_[size_t(ch)][size_t(layer)].store(pending ? 0xffffffffu : ver);
}

void PluginProcessor::loadFrostAsync(const String& path, int ch, int layer) {
    FrostTask t;
    t.kind = FrostTask::Load;
    t.path = path;
    t.ch = ch;
    t.layer = layer;
    userTasks_.fetch_add(1);
    pushTask(std::move(t));
}

void PluginProcessor::saveFrostAsync(int ch, int layer) {
    FrostTask t;
    t.kind = FrostTask::Save;
    t.ch = ch;
    t.layer = layer;
    userTasks_.fetch_add(1);
    pushTask(std::move(t));
}

void PluginProcessor::pushTask(FrostTask t) {
    {
        std::lock_guard<std::mutex> lock(taskMutex_);
        tasks_.push_back(std::move(t));
    }
    taskCv_.notify_one();
}

void PluginProcessor::frostLoop() {
    for (;;) {
        FrostTask t;
        {
            std::unique_lock<std::mutex> lock(taskMutex_);
            taskCv_.wait(lock, [this] { return taskQuit_ || !tasks_.empty(); });
            if (taskQuit_) return;
            t = std::move(tasks_.front());
            tasks_.pop_front();
        }
        importSlot_.collect();  // free what the audio thread handed back
        runTask(t);
        if (t.kind == FrostTask::Load || t.kind == FrostTask::Save) userTasks_.fetch_sub(1);
    }
}

// The audio thread answers within a block; when it isn't running, nothing can be read.
int PluginProcessor::askSource(int ch, int layer, uint32_t& ver) {
    saveLen_.store(-1);
    saveReq_.store(ch * 4 + layer, std::memory_order_release);
    for (int i = 0; i < 200 && saveLen_.load(std::memory_order_acquire) < 0 && !taskQuit_; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    saveReq_.store(-1);
    ver = saveVer_.load();
    return saveLen_.load(std::memory_order_acquire);
}

// One import at a time: wait until the audio thread took it (an offer replaces one not yet taken).
bool PluginProcessor::offerImport(std::unique_ptr<LayerImport> li) {
    const uint32_t before = importsApplied_.load(std::memory_order_acquire);
    importSlot_.offer(li.release());
    for (int i = 0; i < 2000; ++i) {  // 10 s: a patch may load before the module runs
        if (importsApplied_.load(std::memory_order_acquire) != before) return true;
        {
            std::lock_guard<std::mutex> lock(taskMutex_);
            if (taskQuit_) return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    return false;
}

void PluginProcessor::runTask(FrostTask& t) {
    auto setStatus = [this](const String& s) {
        std::lock_guard<std::mutex> lock(frostMutex_);
        frostStatus_ = s;
    };
    switch (t.kind) {
        case FrostTask::Save:
            runSave(t.ch, t.layer);
            frostSerial_.fetch_add(1);
            break;
        case FrostTask::AutoSave:
            autoSave(t.ch, t.layer);
            break;
        case FrostTask::Restore:
            runRestore(t.items);
            break;
        case FrostTask::Load: {
            RestoreItem it;
            it.ch = t.ch;
            it.layer = t.layer;
            it.path = t.path;
            it.frost = true;
            std::vector<RestoreItem> items;
            items.push_back(std::move(it));
            setStatus("loading " + File(t.path).getFileNameWithoutExtension() + " into " + slotName(t.ch, t.layer) + " ...");
            runRestore(items);
            frostSerial_.fetch_add(1);
            break;
        }
    }
}

// Analyses each item (its audio, or its WAV) at the current size into one donor engine, then hands
// that over: the layers land together at a hop boundary.
void PluginProcessor::runRestore(std::vector<RestoreItem>& items) {
    auto setStatus = [this](const String& s) {
        std::lock_guard<std::mutex> lock(frostMutex_);
        frostStatus_ = s;
    };
    // the engine may not exist yet (a patch loading): wait for it
    for (int i = 0; i < 100 && (fftSize() <= 0 || curRate_.load() <= 0.0f); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    const int n = fftSize(), o = fftOverlap();
    const float sr = curRate_.load();
    if (n <= 0 || sr <= 0.0f) return setStatus("not running - patch the outputs");
    const int frames = jlimit(1, 16, int(val(params_.capture) + 0.5f));
    auto li = std::make_unique<LayerImport>();
    if (!li->eng.prepare(sr, { n, o })) return;
    String last;
    for (auto& it : items) {
        std::vector<float> x = std::move(it.audio);
        float rate = it.rate;
        if (x.empty()) {
            std::string err;
            if (!ahz::loadWavMono(it.path.toStdString(), x, rate, err, 8.0f) || x.empty()) {
                last = "could not read " + File(it.path).getFileName() + ": " + String(err);
                continue;
            }
        } else {
            // a captured layer's source (from a retired engine): written as its file now, so the
            // patch names what it plays (an older autosave may hold an earlier capture)
            File dir(layersRoot());
            dir.createDirectory();
            String id;
            {
                std::lock_guard<std::mutex> lock(frostMutex_);
                id = instanceId_;
            }
            const File f = dir.getChildFile(id + "-" + String(kChName[it.ch]) + "-" +
                                            String::charToString(juce_wchar('A' + it.layer)) + ".wav");
            std::string err;
            if (ahz::writeWavMono(f.getFullPathName().toStdString(), x, int(rate), ahz::WavFormat::Float32, err, true))
                it.path = f.getFullPathName();
        }
        if (std::fabs(rate - sr) > 1.0f) {  // another rate: resample linearly (stationary sound)
            const double ratio = double(rate) / double(sr);
            std::vector<float> y(static_cast<size_t>(double(x.size()) / ratio));
            for (size_t i = 0; i < y.size(); ++i) {
                const double p = double(i) * ratio;
                const size_t a = size_t(p);
                const float f = float(p - double(a));
                y[i] = x[a] + f * ((a + 1 < x.size() ? x[a + 1] : x[a]) - x[a]);
            }
            x.swap(y);
        }
        if (!li->eng.captureAudio(it.ch, it.layer, x.data(), int(x.size()), frames)) {
            last = "nothing to freeze in " + File(it.path).getFileName();
            continue;
        }
        li->slots.push_back({ it.ch, it.layer });
        if (it.path.isNotEmpty()) setPath(it.ch, it.layer, it.path, it.frost, true);
        last = "loaded " + File(it.path).getFileNameWithoutExtension() + " into " + slotName(it.ch, it.layer) + " (" +
               String(li->eng.layerPartials(it.ch, it.layer)) + " partials)";
    }
    if (li->slots.empty()) return setStatus(last);
    const size_t count = li->slots.size();
    if (!offerImport(std::move(li))) return setStatus("not running - the layers load once the module runs");
    setStatus(count == 1 ? last : "restored " + String(int(count)) + " layers");
}

// SAVE: the layer's source from the audio thread, captured again here and played for 6 s
void PluginProcessor::runSave(int ch, int layer) {
    auto setStatus = [this](const String& s) {
        std::lock_guard<std::mutex> lock(frostMutex_);
        frostStatus_ = s;
    };
    const String slot = slotName(ch, layer);
    const int n = fftSize(), o = fftOverlap();
    const float sr = curRate_.load();
    if (n <= 0 || sr <= 0.0f) return setStatus("not running - patch the outputs");
    setStatus("saving " + slot + " ...");
    const String from = layerFrost(ch, layer);  // before asking: a frost-loaded layer has no source
    uint32_t ver = 0;
    const int len = askSource(ch, layer, ver);
    if (len < 0) return setStatus("not running - patch the outputs");
    File dir(frostsRoot());
    dir.createDirectory();
    File out;
    for (int k = 1; k < 1000; ++k) {
        out = dir.getChildFile(String(kChName[ch & 3]) + "-" + String::charToString(juce_wchar('A' + layer)) + "-" +
                               String(k).paddedLeft('0', 3) + ".wav");
        if (!out.exists()) break;
    }
    if (len == 0) {  // no source: empty, or loaded from a WAV (then that file is copied)
        const String file = from.isNotEmpty() ? from : layerFile(ch, layer);
        if (file.isEmpty()) return setStatus(slot + " is empty - capture or load something first");
        if (!File(file).copyFileTo(out)) return setStatus("could not write " + out.getFullPathName());
        return setStatus("saved " + slot + " as " + out.getFileNameWithoutExtension());
    }
    const int frames = jlimit(1, 16, int(val(params_.capture) + 0.5f));
    std::vector<float> src(saveBuf_.begin(), saveBuf_.begin() + len);
    sora::Spectral eng;
    if (!eng.prepare(sr, { n, o }) || !eng.captureAudio(0, 0, src.data(), len, frames))
        return setStatus("could not capture " + slot + " again");
    std::vector<float> wav(static_cast<size_t>(6.0f * sr));
    eng.renderLayer(0, 0, wav.data(), int(wav.size()));
    std::string err;
    if (!ahz::writeWavMono(out.getFullPathName().toStdString(), wav, int(sr), ahz::WavFormat::Pcm24, err, true))
        return setStatus("could not write " + out.getFileName() + ": " + String(err));
    fprintf(stderr, "sora: saved frost %s\n", out.getFullPathName().toRawUTF8());
    setStatus("saved " + slot + " as " + out.getFileNameWithoutExtension());
}

// A captured layer's source, as <layersRoot>/<instance>-FL-B.wav (overwritten on each capture).
bool PluginProcessor::autoSave(int ch, int layer) {
    uint32_t ver = 0;
    const int len = askSource(ch, layer, ver);
    if (len <= 0) return false;
    File dir(layersRoot());
    dir.createDirectory();
    String id;
    {
        std::lock_guard<std::mutex> lock(frostMutex_);
        id = instanceId_;
    }
    const File f = dir.getChildFile(id + "-" + String(kChName[ch]) + "-" + String::charToString(juce_wchar('A' + layer)) + ".wav");
    std::vector<float> src(saveBuf_.begin(), saveBuf_.begin() + len);
    std::string err;
    if (!ahz::writeWavMono(f.getFullPathName().toStdString(), src, int(curRate_.load()), ahz::WavFormat::Float32, err, true))
        return false;
    setPath(ch, layer, f.getFullPathName(), false, false, ver);
    return true;
}

// Housekeeping, every second: captured layers without a file get one (on the frost thread).
void PluginProcessor::autoSaveScan() {
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < sora::kLayers; ++l) {
            if (view_[size_t(c)].partials[size_t(l)].load() <= 0) continue;
            const uint32_t ver = layerVer_[size_t(c)][size_t(l)].load();
            if (autoTried_[size_t(c)][size_t(l)] == ver || layerFile(c, l).isNotEmpty() ||
                pathPending_[size_t(c)][size_t(l)].load())
                continue;
            autoTried_[size_t(c)][size_t(l)] = ver;
            FrostTask t;
            t.kind = FrostTask::AutoSave;
            t.ch = c;
            t.layer = l;
            pushTask(std::move(t));
        }
}

// A retired engine (size, overlap or rate changed): every filled layer is analysed again into the
// new engine - from its source when it has one, else from the WAV it was loaded from.
void PluginProcessor::carryLayers(sora::Spectral* old) {
    if (!old) return;
    FrostTask t;
    t.kind = FrostTask::Restore;
    std::vector<float> buf(static_cast<size_t>(2 * 16384));
    for (int c = 0; c < 4; ++c)
        for (int l = 0; l < sora::kLayers; ++l) {
            if (!old->layerFilled(c, l)) continue;
            RestoreItem it;
            it.ch = c;
            it.layer = l;
            const int len = old->layerSource(c, l, buf.data(), int(buf.size()));
            String path;
            bool frost = false;
            {
                std::lock_guard<std::mutex> lock(frostMutex_);
                path = layerPath_[size_t(c)][size_t(l)];
                frost = layerIsFrost_[size_t(c)][size_t(l)];
            }
            if (len > 0) {
                it.audio.assign(buf.begin(), buf.begin() + len);
                it.rate = old->sampleRate();
            } else if (path.isNotEmpty()) {
                it.path = path;
                it.frost = frost;
            } else {
                continue;
            }
            t.items.push_back(std::move(it));
        }
    if (!t.items.empty()) pushTask(std::move(t));
}
