// Sora SSP plugin: quad live spectral freeze and morph. The engine (sora::Spectral) lives in core/
// (plain C++); this file wires it to the SSP: parameters, audio and gate / CV inputs, the engine
// rebuilt on a worker when FFT size or overlap change, the state link, the CPU meter, diagnostics.
#pragma once

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "CpuMeter.h"
#include "PerfDump.h"
#include "HandOver.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "sora/Spectral.h"
#include "ssp/BaseProcessor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
PARAMETER_ID(morph)
PARAMETER_ID(front)
PARAMETER_ID(flow)
PARAMETER_ID(glide)
PARAMETER_ID(fade)
PARAMETER_ID(drift)
PARAMETER_ID(capture)
PARAMETER_ID(mix)
PARAMETER_ID(target)
PARAMETER_ID(grabs)
PARAMETER_ID(direction)
PARAMETER_ID(level)
PARAMETER_ID(size)
PARAMETER_ID(overlap)
PARAMETER_ID(frz1)
PARAMETER_ID(frz2)
PARAMETER_ID(frz3)
PARAMETER_ID(frz4)
PARAMETER_ID(frzall)
PARAMETER_ID(grab)   // momentary: capture now
PARAMETER_ID(clear)  // momentary: clear all layers
PARAMETER_ID(blur)
PARAMETER_ID(thin)
PARAMETER_ID(tilt)
PARAMETER_ID(shift)
PARAMETER_ID(notes)
PARAMETER_ID(shapeon)
PARAMETER_ID(room)
PARAMETER_ID(spread)
PARAMETER_ID(rotate)
#undef PARAMETER_ID
}  // namespace ID

class PluginProcessor : public ssp::BaseProcessor {
public:
    explicit PluginProcessor();
    explicit PluginProcessor(const AudioProcessor::BusesProperties& ioLayouts,
                             AudioProcessorValueTreeState::ParameterLayout layout);
    ~PluginProcessor() override;

    const String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return true; }
    void prepareToPlay(double newSampleRate, int estimatedSamplesPerBlock) override;
    void processBlock(AudioSampleBuffer&, MidiBuffer&) override;
    AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    // Inputs and outputs share one buffer (SSP API): channel i is input i on the way in and output
    // i on the way out. The four audio channels are processed in place (In FL = Out FL = channel 0).
    // New inputs / outputs only ever go at the end (before I_MAX / O_MAX): patches store them by index.
    enum { I_IN1, I_IN2, I_IN3, I_IN4, I_FRZ1, I_FRZ2, I_FRZ3, I_FRZ4, I_CAPTURE, I_MORPH, I_SHIFT, I_MAX };
    enum { O_OUT1, O_OUT2, O_OUT3, O_OUT4, O_MAX };

    // 16384 is gone (Dec 2026): with Sora late in a busy chain it made the host drop audio, while
    // the meters stayed under 50 %. The choice keeps its five positions (patches store the
    // position): the last one, once 16384, is 8192 too.
    static constexpr int kSizes[5] = { 1024, 2048, 4096, 8192, 8192 };
    static constexpr int kOverlaps[3] = { 4, 8, 16 };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &morph, &front, &flow, &glide;
        Parameter &fade, &drift, &capture, &mix;
        Parameter &target, &grabs, &direction, &level;
        Parameter &size, &overlap;
        std::array<Parameter*, 4> frz;
        Parameter &frzAll, &grab, &clear;
        Parameter &blur, &thin, &tilt, &shift, &notes;
        Parameter& shapeOn;
        Parameter &room, &spread, &rotate;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread): published by the audio thread after every block ----
    struct ChannelView {
        float freeze = 0;      // 0 live .. 1 frozen
        float morph = 0;       // the position the channel plays
        bool active = false;   // output patched
        bool frozen = false;
        std::array<int, sora::kLayers> partials{};  // 0 = empty layer
    };
    ChannelView channelView(int ch) const;
    int fftSize() const { return curSize_.load(std::memory_order_relaxed); }
    int fftOverlap() const { return curOverlap_.load(std::memory_order_relaxed); }
    float latencyMs() const;
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    const CpuMeter& cpuMeter() const { return cpuMeter_; }
    // the spectrum each channel plays (sora::kBands columns, power re a full-scale sine)
    float band(int ch, int col) const { return bands_[size_t(ch & 3)][size_t(col)].load(std::memory_order_relaxed); }
    // the room view: per channel and pitch slot, the loudest frozen partial's place (turns) and power
    float dotTurn(int ch, int k) const { return dotTurn_[size_t(ch & 3)][size_t(k)].load(std::memory_order_relaxed); }
    float dotLevel(int ch, int k) const { return dotLevel_[size_t(ch & 3)][size_t(k)].load(std::memory_order_relaxed); }
    bool roomOn() const { return params_.room.getValue() > 0.5f; }
    float spreadNow() const { return params_.spread.convertFrom0to1(params_.spread.getValue()); }
    float rotateNow() const { return params_.rotate.convertFrom0to1(params_.rotate.getValue()); }
    bool outputOn(int ch) const { return outOn_[size_t(ch & 3)].load(std::memory_order_relaxed); }
    float shiftNow() const { return shiftNow_.load(std::memory_order_relaxed); }  // semitones, all sources
    void requestCapture() { grabRequest_.store(true); }
    void requestClear() { clearRequest_.store(true); }
    void toggleBypass() { bypass_.store(!bypass_.load()); }
    bool bypassed() const { return bypass_.load(); }

    // ---- frosts (milestone 5b): frozen layers as WAVs (the layer played frozen for a few seconds).
    // LOAD analyses a WAV into a channel's layer at the current size (any WAV works); SAVE writes a
    // layer as a new frost. Both run on their own thread; the layer reaches the engine at a hop boundary.
    static String frostsRoot() { return "/media/BOOT/samples/sora"; }
    void loadFrostAsync(const String& path, int ch, int layer);
    void saveFrostAsync(int ch, int layer);
    struct FrostInfo {
        bool busy = false;
        String status;     // what the last job did (or is doing)
        uint32_t serial = 0;  // +1 per finished job (the browser rescans after a save)
    };
    FrostInfo frostInfo() const;
    String layerFrost(int ch, int layer) const;  // the frost a layer was loaded from, "" if captured / empty

protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    // SysEx for the state link is taken here, everything else goes to the base class
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

    // Every 100 ms on its own thread (the SSP host runs no JUCE message loop): releases momentary
    // buttons, rebuilds the engine when size / overlap / sample rate changed; every 2 s diagnostics
    // and MIDI reconnect by name.
    void housekeeping(unsigned tick);
    void releaseTriggers();
    void rebuildEngineIfNeeded();
    void writeDebugState();
    sspkit::Housekeeper house_;
    std::atomic<bool> quit_{ false };
    sspkit::MidiByName midiIn_;

    // the engine: built on the housekeeping thread, handed to the audio thread (HandOver)
    sspkit::HandOver<sora::Spectral> engineSlot_;
    std::mutex rebuildMutex_;  // prepareToPlay and housekeeping both rebuild (never the audio thread)
    float gridPhase_ = -1.0f;  // this instance's step-grid phase (set at the first rebuild)
    std::atomic<float> sampleRate_{ 0.0f };
    std::atomic<int> curSize_{ 0 }, curOverlap_{ 0 };
    std::atomic<float> curRate_{ 0.0f };
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "sora", this };  // touch /tmp/ssp-perf (PerfDump.h)

    // from the UI / buttons to the audio thread
    std::atomic<bool> grabRequest_{ false }, clearRequest_{ false }, bypass_{ false };
    // audio thread
    std::array<bool, 4> gateHigh_{};
    bool captureHigh_ = false;
    std::array<int, 4> nextLayer_{};  // "next" target: round robin per channel
    float bypassMix_ = 0.0f;          // 0 = processed, 1 = bypassed (glides, no click)

    // to the UI
    struct ChannelAtoms {
        std::atomic<float> freeze{ 0 }, morph{ 0 };
        std::atomic<bool> active{ false }, frozen{ false };
        std::array<std::atomic<int>, sora::kLayers> partials{};
    };
    std::array<ChannelAtoms, 4> view_;
    std::array<std::array<std::atomic<float>, sora::kBands>, 4> bands_{};
    std::array<std::array<std::atomic<float>, sora::Spectral::kRoomSlots>, 4> dotTurn_{}, dotLevel_{};
    std::array<std::atomic<bool>, 4> outOn_{};
    std::atomic<float> shiftNow_{ 0.0f };
    std::atomic<int> noteShift_{ 0 };  // the last MIDI note - 60 (latched)
    std::atomic<uint32_t> audioBlocks_{ 0 };
    std::atomic<uint32_t> capturesSeen_{ 0 };

    // Frosts run on one worker thread, a queue of tasks: LOAD / SAVE from the browser, restoring a
    // patch's layers, carrying the layers over a size change, and autosaving captured layers (their
    // source as a short WAV in layersRoot(), so the patch can name a file for every layer).
    struct RestoreItem {
        int ch = 0, layer = 0;
        String path;               // a WAV to analyse (when audio is empty)
        bool frost = false;        // path is a frost (shown as such), not a layer source
        std::vector<float> audio;  // a layer's source from a retired engine
        float rate = 0.0f;
    };
    struct FrostTask {
        enum Kind { Load, Save, AutoSave, Restore } kind = Load;
        int ch = 0, layer = 0;
        String path;
        std::vector<RestoreItem> items;
    };
    // a donor engine holding the analysed layers at their own slots
    struct LayerImport {
        sora::Spectral eng;
        std::vector<std::pair<int, int>> slots;
    };
    static String layersRoot() { return "/media/BOOT/sora/layers"; }
    void pushTask(FrostTask t);
    void frostLoop();
    void runTask(FrostTask& t);
    void runSave(int ch, int layer);
    bool autoSave(int ch, int layer);
    void runRestore(std::vector<RestoreItem>& items);
    bool offerImport(std::unique_ptr<LayerImport> li);
    int askSource(int ch, int layer, uint32_t& ver);  // the layer's source from the audio thread
    void setPath(int ch, int layer, const String& path, bool frost, bool pending, uint32_t ver = 0);
    String layerFile(int ch, int layer, bool* frost = nullptr) const;  // valid path for the layer now
    void carryLayers(sora::Spectral* old);  // a retired engine: its layers into the new one
    void autoSaveScan();
    sspkit::HandOver<LayerImport> importSlot_;
    std::thread frostThread_;
    std::mutex taskMutex_;
    std::condition_variable taskCv_;
    std::deque<FrostTask> tasks_;
    std::atomic<bool> taskQuit_{ false };
    std::atomic<int> userTasks_{ 0 };  // LOAD / SAVE queued or running (the browser shows busy)
    std::atomic<uint32_t> importsApplied_{ 0 };
    mutable std::mutex frostMutex_;  // frostStatus_, layerPath_, layerIsFrost_, instanceId_
    String frostStatus_;
    std::atomic<uint32_t> frostSerial_{ 0 };
    String instanceId_;  // names this instance's autosaved layers (kept in the patch)
    std::array<std::array<String, sora::kLayers>, 4> layerPath_;
    std::array<std::array<bool, sora::kLayers>, 4> layerIsFrost_{};
    // which layer version a path belongs to (a capture over it makes the path stale)
    std::array<std::array<std::atomic<uint32_t>, sora::kLayers>, 4> layerVer_{}, pathVer_{};
    std::array<std::array<std::atomic<bool>, sora::kLayers>, 4> pathPending_{};
    std::array<std::array<uint32_t, sora::kLayers>, 4> autoTried_{};  // housekeeping thread
    // SAVE / autosave ask the audio thread for a layer's source
    std::atomic<int> saveReq_{ -1 };  // ch * 4 + layer
    std::atomic<int> saveLen_{ -1 };  // -1 = not yet answered
    std::atomic<uint32_t> saveVer_{ 0 };
    std::vector<float> saveBuf_ = std::vector<float>(2 * 16384);

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
