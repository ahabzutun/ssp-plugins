// Hypha SSP plugin: particle-network sampler. Engine in core/, this file wires it to the SSP:
// parameters, CV/gate inputs, trigger/CV outputs, clock, MIDI, pack loading, saved state.
#pragma once

#include <atomic>
#include <mutex>
#include <thread>

#include "schwarm/Engine.h"
#include "schwarm/Pack.h"
#include "HandOver.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "CpuMeter.h"
#include "PerfDump.h"
#include "ssp/BaseProcessor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
// play
PARAMETER_ID(attrx)
PARAMETER_ID(attry)
PARAMETER_ID(radius)
PARAMETER_ID(velocity)
// network
PARAMETER_ID(reach)
PARAMETER_ID(likeness)
PARAMETER_ID(spread)
PARAMETER_ID(rest)
// motion
PARAMETER_ID(pattern)
PARAMETER_ID(motion)
PARAMETER_ID(rate)
PARAMETER_ID(swell)
// sound
PARAMETER_ID(stretch)
PARAMETER_ID(grain)
PARAMETER_ID(gspread)
PARAMETER_ID(borrow)
// tone
PARAMETER_ID(pitch)
PARAMETER_ID(delay)
PARAMETER_ID(sync)
PARAMETER_ID(level)
// auto
PARAMETER_ID(autoon)
PARAMETER_ID(bars)
PARAMETER_ID(hold)
PARAMETER_ID(seed)
// setup
PARAMETER_ID(clocksrc)
PARAMETER_ID(clkrate)
PARAMETER_ID(bpm)
PARAMETER_ID(pan)
PARAMETER_ID(follow)
PARAMETER_ID(msync)
PARAMETER_ID(tcircle)
PARAMETER_ID(notes)
PARAMETER_ID(depth)
PARAMETER_ID(attrz)
PARAMETER_ID(view)
PARAMETER_ID(pull)
PARAMETER_ID(tilt)
PARAMETER_ID(mode)
PARAMETER_ID(memory)
PARAMETER_ID(explore)
PARAMETER_ID(chop)
PARAMETER_ID(gate)
// buttons
PARAMETER_ID(touch)  // touch1..touch6
PARAMETER_ID(next)
#undef PARAMETER_ID
}  // namespace ID

class PluginProcessor : public ssp::BaseProcessor {
public:
    const CpuMeter& cpuMeter() const { return cpuMeter_; }  // this module's audio time (CpuMeter.h)

private:
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "hypha", this };  // touch /tmp/ssp-perf (PerfDump.h)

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

    // Inputs and outputs share one buffer (SSP API): every input of the block is read
    // before any output is written.
    enum {
        I_CLOCK,
        I_RESET,
        I_TOUCH,
        I_ATTR_X,
        I_ATTR_Y,
        I_MOTION,
        I_STRETCH,
        I_BORROW,
        I_HOLD,
        I_NEXT,
        I_FOLLOW_L,
        I_FOLLOW_R,
        I_STOP,  // trigger: silence now; while high: nothing new sounds
        I_DEPTH,
        I_ATTR_Z,
        I_MAX
    };
    enum { O_MIX_L, O_MIX_R, O_HIT, O_HIT_X, O_HIT_Y, O_ENERGY, O_LEFT, O_RIGHT, O_MAX };
    enum ClockSource { CLK_AUTO, CLK_INTERNAL, CLK_INPUT, CLK_MIDI };
    static constexpr int kTouchPads = 6;

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &attrX, &attrY, &radius, &velocity;
        Parameter &reach, &likeness, &spread, &rest;
        Parameter &pattern, &motion, &rate, &swell;
        Parameter &stretch, &grain, &gspread, &borrow;
        Parameter &pitch, &delay, &sync, &level;
        Parameter &autoOn, &bars, &hold, &seed;
        Parameter &clockSrc, &clkRate, &bpm, &pan, &follow, &msync, &tcircle, &notes, &depth, &attrZ, &view;
        std::array<Parameter*, kTouchPads> touch{};
        Parameter *pull = nullptr, *tilt = nullptr;
        Parameter *mode = nullptr, *memory = nullptr, *explore = nullptr, *chop = nullptr, *gate = nullptr;
        Parameter& next;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread) ----
    void uiSnapshot(schwarm::Snapshot& s);  // latest particle state, copied under a short lock
    ClockSource activeClock() const { return ClockSource(activeClock_.load(std::memory_order_relaxed)); }
    float uiMidiBpm() const { return uiMidiBpm_.load(std::memory_order_relaxed); }  // 0 = no MIDI clock
    void touchPad(int pad);                 // TOUCH (and the old pads 2-6): play at the point
    void nextPhrase() { nextRequest_.store(true); }
    // screen: touch /tmp/hypha-nogl on the SSP to draw the cloud without the GPU
    bool forceCpuDrawing() const { return noGl_.load(std::memory_order_relaxed); }
    void reportDrawing(bool gpu, float ms) {
        drawGpu_.store(gpu, std::memory_order_relaxed);
        drawMs_.store(ms, std::memory_order_relaxed);
    }
    void stop();  // STOP button: silence everything now and switch Auto off (message thread)

    // Packs: folders made by tools/hypha-pack.py under packsRoot(). Loading runs on a worker thread.
    static String packsRoot();
    void loadPackAsync(const String& folder);  // empty = no pack
    struct PackInfo {
        String name = "no pack";
        String path;
        int fragments = 0;
        float seconds = 0.0f;
        String status;
        bool loading = false;
    };
    PackInfo packInfo();

    // Making a pack on the module: WAVs from samplesRoot() -> packsRoot()/<name>, then loaded.
    static String samplesRoot();
    bool makePackAsync(const StringArray& files, int fragments);  // false while one is being made
    struct MakeInfo {
        bool busy = false;
        float progress = 0.0f;
        String status;  // what is happening, or the result / error of the last one
    };
    MakeInfo makeInfo();

    // the editor's whole software repaint (framework included), smoothed: for the debug file
    void reportRender(float ms) { renderMs_.store(renderMs_.load(std::memory_order_relaxed) * 0.9f + ms * 0.1f, std::memory_order_relaxed); }
    std::atomic<float> renderMs_{ 0.0f };
protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void midiNoteInput(unsigned note, unsigned velocity) override;
    void onMidiClock(double ts) override;
    void onMidiStart(double ts) override;
    void customToXml(XmlElement* xml) override;
    void customFromXml(XmlElement* xml) override;
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    // SysEx for the state link (grid macros on the Pi) is taken here, the rest goes to the base class
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

    void applyParams(float motionCv, float stretchCv, float borrowCv, float ax, float ay, bool holdGate, bool muted);
    void applyPendingPack();
    void loadPackJob(String folder);
    // every 2 s on its own thread (the SSP host runs no JUCE message loop, so juce::Timer never fires)
    void housekeeping();
    void releaseTriggers();
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };

    schwarm::Engine engine_;
    schwarm::Follower follower_;
    float sampleRate_ = 48000.0f;

    // per-block scratch (sized in prepareToPlay, never resized on the audio thread)
    std::vector<float> outL_, outR_;
    struct BlockEvent {
        int offset;
        enum Kind { CLOCK, RESET, TOUCH, NEXT, FOLLOW, STOP, CIRCLE } kind;
        float a, b, c;
    };
    std::vector<BlockEvent> events_;

    // inputs: edge detection, internal clock
    bool clockHigh_ = false, resetHigh_ = false, touchHigh_ = false, nextHigh_ = false, stopHigh_ = false;
    double internalPhase_ = 0.0;
    int samplesSinceMidiClock_ = 1 << 30;

    // outputs
    int hitTrig_ = 0, leftTrig_ = 0, rightTrig_ = 0, trigLength_ = 240;
    float depthCv_ = 0.0f, attrZCv_ = 0.0f;  // read once per block
    float hitX_ = 0.0f, hitY_ = 0.0f;

    // from other threads
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<uint32_t> midiClockSeen_{ 0 };  // diagnostics: all ticks since the last dump
    std::atomic<bool> midiStart_{ false };
    int midiTickCount_ = 0;
    // MIDI clk: what one pulse is (24 ppqn, or a 16th / 8th / quarter, e.g. Teletype's I2M.CLK);
    // 8ths and quarters are split into 16ths spaced by the time between the last two pulses
    int samplesSinceTick_ = 1 << 30;
    int tickInterval_ = 0;
    int subStepsLeft_ = 0;
    double subStepIn_ = 0.0, subStepLen_ = 0.0;
    std::atomic<float> uiMidiBpm_{ 0.0f };
    static constexpr int kNoteFifo = 32;
    std::array<std::atomic<uint32_t>, kNoteFifo> noteFifo_{};
    std::atomic<uint32_t> noteWrite_{ 0 };
    uint32_t noteRead_ = 0;
    std::atomic<uint32_t> padMask_{ 0 };
    std::atomic<bool> nextRequest_{ false };

    // auto: seed changes and restored state, applied on the audio thread
    uint32_t lastSeed_ = 0;
    std::atomic<uint32_t> restoreCount_{ 0 };  // 0 = nothing pending
    std::atomic<uint32_t> phraseIndexUi_{ 1 };

    // pack hand-over, worker -> audio thread, never freed there (common/sspkit/HandOver.h)
    sspkit::HandOver<schwarm::Pack> packSlot_;  // common/sspkit/HandOver.h
    std::thread loader_;
    std::mutex loaderMutex_;  // loadPackAsync is called from the UI, the MIDI input and the state link
    std::thread maker_;
    std::atomic<bool> making_{ false };
    std::atomic<bool> stopRequest_{ false };
    MakeInfo make_;  // guarded by infoMutex_

    // diagnostics, from the SSP's shell: touch /tmp/hypha-debug -> state every 2 s in /tmp/hypha-state.txt;
    // touch /tmp/hypha-rec -> the next 10 s of Mix L/R in /tmp/hypha-rec.wav
    void writeDebugState();
    void writeRecording();
    std::vector<float> rec_;           // interleaved L/R, preallocated
    std::atomic<int> recState_{ 0 };   // 0 idle, 1 recording (audio thread), 2 done (timer writes it)
    int recPos_ = 0;                   // audio thread
    std::array<std::atomic<uint32_t>, schwarm::kMaxFragments> fragHits_{};
    std::atomic<uint32_t> directHits_{ 0 }, chainHits_{ 0 };
    std::array<std::atomic<uint32_t>, 7> eventCount_{};  // by BlockEvent::Kind
    std::atomic<bool> circleRequest_{ false };
    std::atomic<uint32_t> padEvents_{ 0 }, noteEvents_{ 0 }, touchInEvents_{ 0 };
    std::atomic<bool> holdGateUi_{ false }, followUi_{ false };
    std::atomic<float> clockBpmUi_{ 0.0f };
    std::atomic<bool> noGl_{ false }, drawGpu_{ false };
    std::atomic<float> drawMs_{ 0.0f };
    std::atomic<int> stepUi_{ 0 };
    void makePackJob(StringArray files, int fragments);
    std::mutex infoMutex_;
    PackInfo info_;

    // snapshot for the screen
    juce::SpinLock snapLock_;
    schwarm::Snapshot snap_;
    std::atomic<int> activeClock_{ CLK_INTERNAL };

    // MIDI input by name (ALSA ids change when USB devices come up in another order)
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    // the SSP only runs patched modules: the main view shows a hint while no blocks arrive
    std::atomic<uint32_t> audioBlocks_{ 0 };
    std::atomic<int> engineFragments_{ -1 };  // -1 = no pack handed to the engine yet
public:
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    int engineFragments() const { return engineFragments_.load(std::memory_order_relaxed); }
private:
    // tells the grid macros which pack is loaded and loads one by name (StateLink.h); made last,
    // stopped first
    std::unique_ptr<StateLink> stateLink_;
    bool loadPackByName(const String& name);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
