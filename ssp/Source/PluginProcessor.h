// Surge SSP plugin (formerly Kette): engine + sample kits + clock/reset/fire inputs, mix and trigger outputs.
// Built on TheTechnobear's SSP base classes.
#pragma once

#include <atomic>
#include <mutex>
#include <thread>

#include "kette/Engine.h"
#include "kette/Kit.h"
#include "StateLink.h"
#include "ssp/BaseProcessor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
PARAMETER_ID(density)
PARAMETER_ID(chaos)
PARAMETER_ID(lock)
PARAMETER_ID(seed)
PARAMETER_ID(clocksrc)
PARAMETER_ID(bpm)
PARAMETER_ID(level)
PARAMETER_ID(note)  // note1..note8
PARAMETER_ID(hit)   // hit1..hit8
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

    // Inputs and outputs share one buffer (SSP API): channel i is input i on the way in
    // and output i on the way out, so each sample reads all inputs before writing outputs.
    enum {
        I_CLOCK,
        I_RESET,
        I_FIRE_1,
        I_FIRE_8 = I_FIRE_1 + 7,
        I_DENSITY,
        I_CHAOS,
        I_MAX
    };
    enum {
        O_MIX_L,
        O_MIX_R,
        O_TRIG_1,
        O_TRIG_8 = O_TRIG_1 + 7,
        O_MAX
    };

    enum ClockSource { CLK_AUTO, CLK_INTERNAL, CLK_INPUT, CLK_MIDI };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter& density;
        Parameter& chaos;
        Parameter& lock;
        Parameter& seed;
        Parameter& clockSrc;
        Parameter& bpm;
        Parameter& level;
        std::array<Parameter*, kette::kBoxes> note{};
        std::array<Parameter*, kette::kBoxes> hit{};
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread) ----
    int uiStep() const { return uiStep_.load(std::memory_order_relaxed); }
    uint32_t uiBar() const { return uiBar_.load(std::memory_order_relaxed); }
    uint32_t hitCount(int box) const { return hitCount_[box].load(std::memory_order_relaxed); }
    ClockSource activeClock() const { return ClockSource(activeClock_.load(std::memory_order_relaxed)); }

    // The wiring, as the editor sees it (message thread). setGraph hands it to the audio
    // thread without blocking it, and it is what gets saved with the preset.
    kette::Graph graph();
    void setGraph(const kette::Graph& g);

    // Fire a box by hand (soft buttons). Lands on the next step, like every other fire.
    void hitBox(int box);

    // Kits: folders of WAVs under kitsRoot(). Loading runs on a worker thread.
    static String kitsRoot();
    void loadKitAsync(const String& folder);  // empty = test sounds
    struct KitInfo {
        String name;   // "test sounds" when no kit
        String path;   // "" when no kit
        String sampleNames[kette::kBoxes];
        String status;  // "loading ...", problems, or empty
        bool loading = false;
    };
    KitInfo kitInfo();

    // Kit maker: WAVs under samplesRoot() -> a new kit folder in kitsRoot(), then loaded.
    static String samplesRoot();
    bool makeKitAsync(const StringArray& files);  // false while one is being made
    struct MakeInfo {
        bool busy = false;
        float progress = 0.0f;
        String status;  // "made <name>: ...", "failed: ...", or what is happening
    };
    MakeInfo makeInfo();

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
    static float normValue(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

    void doStep(float densityCv, float chaosCv);
    void applyPendingGraph();
    void applyPendingKit();
    void loadKitJob(String folder);
    void makeKitJob(StringArray files);

    // MIDI input by name: ALSA ids ("24-0") change when USB devices come up in another order,
    // so the device name is saved too and used to find the device again.
    // every 2 s on its own thread (the SSP host runs no JUCE message loop, so juce::Timer never fires)
    void housekeeping();
    std::thread house_;
    std::atomic<bool> quit_{ false };
    static String midiInNameFor(const String& id);
    static String midiInIdFor(const String& name);
    String midiInName_;

    kette::Engine engine_;
    kette::KitPlayer player_;
    float sampleRate_ = 48000.0f;

    // edge detection on the trigger-type inputs
    bool clockHigh_ = false;
    bool resetHigh_ = false;
    bool fireHigh_[kette::kBoxes] = {};
    bool resetArmed_ = false;  // reset waits for the next clock, as in the spec

    // internal clock
    double internalPhase_ = 0.0;
    int samplesSinceMidiClock_ = 1 << 30;

    // trigger outputs: samples left high
    int trigLeft_[kette::kBoxes] = {};
    int trigLength_ = 240;  // 5 ms at 48 kHz, set in prepareToPlay

    // MIDI and soft buttons arrive on other threads: collected here, consumed at block start
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<bool> midiStart_{ false };
    std::atomic<uint32_t> fireMask_{ 0 };
    std::atomic<uint32_t> fireVel_[kette::kBoxes] = {};  // velocity 1..127
    int midiTickCount_ = 0;

    // graph: uiGraph_ is the editor's copy; changes are swapped into the engine on the audio thread
    std::mutex uiGraphMutex_;
    kette::Graph uiGraph_;
    juce::SpinLock graphLock_;
    kette::Graph pendingGraph_;
    bool graphPending_ = false;

    // kit hand-over: worker -> pendingKit_ -> audio (activeKit_) -> retired_ -> worker frees it
    std::atomic<kette::Kit*> pendingKit_{ nullptr };
    std::atomic<kette::Kit*> retired_[4] = {};
    kette::Kit* activeKit_ = nullptr;  // audio thread only
    std::thread loader_;
    std::mutex loaderMutex_;  // loadKitAsync is called from the UI, the MIDI input and the state link
    std::thread maker_;
    std::atomic<bool> making_{ false };
    std::mutex infoMutex_;
    KitInfo info_;
    MakeInfo make_;  // guarded by infoMutex_

    std::atomic<int> uiStep_{ 0 };
    std::atomic<uint32_t> uiBar_{ 0 };
    std::atomic<uint32_t> hitCount_[kette::kBoxes] = {};
    std::atomic<int> activeClock_{ CLK_INTERNAL };

    // tells the grid macros which kit is loaded and loads one by name (StateLink.h); made last,
    // stopped first
    std::unique_ptr<StateLink> stateLink_;
    bool loadKitByName(const String& name);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
