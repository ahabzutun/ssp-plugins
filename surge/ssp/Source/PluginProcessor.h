// Surge SSP plugin (formerly Kette): engine + sample kits + clock/reset/fire inputs, mix and trigger outputs.
// Built on TheTechnobear's SSP base classes.
#pragma once

#include <atomic>
#include <mutex>
#include <thread>

#include "kette/Engine.h"
#include "kette/Kit.h"
#include "kette/Performer.h"
#include "StateLink.h"
#include "CpuMeter.h"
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
PARAMETER_ID(clkrate)
PARAMETER_ID(level)
PARAMETER_ID(swing)
PARAMETER_ID(damage)
PARAMETER_ID(flood)
PARAMETER_ID(restart)
PARAMETER_ID(startbox)
PARAMETER_ID(pauses)
PARAMETER_ID(pgap)
PARAMETER_ID(pmax)
PARAMETER_ID(ret)
PARAMETER_ID(pcut)
PARAMETER_ID(phold)
PARAMETER_ID(pthrow)
PARAMETER_ID(pstop)
PARAMETER_ID(prush)
PARAMETER_ID(phalf)
PARAMETER_ID(pausenow)
PARAMETER_ID(notesout)
PARAMETER_ID(takelen)
PARAMETER_ID(savetake)
PARAMETER_ID(verbmode)
PARAMETER_ID(vsize)
PARAMETER_ID(vlevel)
PARAMETER_ID(throwp)
PARAMETER_ID(play)
PARAMETER_ID(playbtn)
// per box, 1..8 appended
PARAMETER_ID(note)
PARAMETER_ID(hit)
PARAMETER_ID(tune)
PARAMETER_ID(decay)
PARAMETER_ID(blevel)
PARAMETER_ID(roll)
PARAMETER_ID(rtype)
PARAMETER_ID(mode)
PARAMETER_ID(start)
PARAMETER_ID(send)
#undef PARAMETER_ID
}  // namespace ID

class PluginProcessor : public ssp::BaseProcessor {
public:
    const CpuMeter& cpuMeter() const { return cpuMeter_; }  // this module's audio time (CpuMeter.h)

private:
    CpuMeter cpuMeter_;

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
        I_PAUSE,
        I_THROW,
        I_RUN,
        I_MAX
    };
    enum {
        O_MIX_L,
        O_MIX_R,
        O_TRIG_1,
        O_TRIG_8 = O_TRIG_1 + 7,
        O_BOX_1,
        O_BOX_8 = O_BOX_1 + 7,
        O_SEND,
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
        Parameter& clkRate;  // what one MIDI clock pulse is: 1/24 quarter, a 16th, an 8th, a quarter
        Parameter& level;
        Parameter& swing;
        Parameter& damage;
        Parameter& flood;
        Parameter& restart;
        Parameter& startBox;
        Parameter& pauses;
        Parameter& pauseGap;
        Parameter& pauseMax;
        Parameter& ret;
        std::array<Parameter*, kette::PAUSE_KINDS> pauseMix{};  // cut hold throw stop rush half
        Parameter& pauseNow;
        Parameter& notesOut;
        Parameter& takeLen;
        Parameter& saveTake;
        Parameter& verbMode;  // internal / send out / both
        Parameter& verbSize;
        Parameter& verbLevel;
        Parameter& throwHeld;
        Parameter& play;      // playing or stopped (saved); the clock keeps being counted while stopped
        Parameter& playBtn;   // momentary: each press toggles play (for MIDI learn)
        std::array<Parameter*, kette::kBoxes> note{};
        std::array<Parameter*, kette::kBoxes> hit{};
        std::array<Parameter*, kette::kBoxes> tune{};
        std::array<Parameter*, kette::kBoxes> decay{};
        std::array<Parameter*, kette::kBoxes> level_{};
        std::array<Parameter*, kette::kBoxes> roll{};
        std::array<Parameter*, kette::kBoxes> rollType{};
        std::array<Parameter*, kette::kBoxes> mode{};
        std::array<Parameter*, kette::kBoxes> start{};
        std::array<Parameter*, kette::kBoxes> send{};
    } params_;

    static float value(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }
    static void setValue(RangedAudioParameter& p, float v) { p.setValueNotifyingHost(p.convertTo0to1(v)); }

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

    // Everything a pattern holds besides the wiring, read from / written to the parameters.
    kette::Globals globalsFromParams() const;
    void applyGlobals(const kette::Globals& gl);  // message thread

    // Patterns: .kette text files (wiring + all the settings above) under patternsRoot().
    static String patternsRoot();
    String loadPattern(const String& path);  // "" = fine, else what went wrong
    String savePattern();                    // the new file's name, "" = failed
    String patternName() const;

    // "Forgot to record?": the mix of the last 5 minutes is kept; this writes the last
    // takelen of it to takesRoot() as a WAV (on a worker thread).
    static String takesRoot();
    void saveTakeAsync();
    String takeStatus();
    int uiPause() const { return uiPause_.load(std::memory_order_relaxed); }  // kette::PauseKind
    float uiMidiBpm() const { return uiMidiBpm_.load(std::memory_order_relaxed); }
    int uiPlay() const { return uiPlay_.load(std::memory_order_relaxed); }  // 0 stopped, 1 playing, 2 starting
    void togglePlay();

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
    void onMidiStop(double ts) override;
    void onMidiContinue(double ts) override;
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
    void saveTakeJob(int seconds);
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

    kette::Performer perf_;
    kette::Engine& engine_ = perf_.engine;
    kette::KitPlayer& player_ = perf_.player;
    float sampleRate_ = 48000.0f;
    bool pauseHigh_ = false;
    bool throwHigh_ = false;
    bool runHigh_ = false;
    // play / stop: the clock steps are counted all the time (gridStep_), so a start with an outside clock
    // waits for the next bar of that count and comes in on the beat
    bool playing_ = true;
    bool startArmed_ = false;       // start on the next bar (outside clock)
    bool playWanted_ = true;        // last seen wish (param / Run input), to see changes
    uint32_t gridStep_ = 0;
    std::atomic<bool> midiContinue_{ false };
    std::atomic<int> uiPlay_{ 1 };  // 0 stopped, 1 playing, 2 starting on the next bar
    std::atomic<bool> pauseAsked_{ false };
    std::atomic<uint8_t> returnBoxes_{ 0b101 };  // which boxes hit when the beat comes back

    // MIDI notes out: note offs pending per box (samples left), notes sent
    int noteOffIn_[kette::kBoxes] = {};
    int noteOn_[kette::kBoxes] = {};  // the note that is on, -1 = none
    int noteChannel_[kette::kBoxes] = {};

    // the last 5 minutes of the mix, 16-bit; takeWritten_ counts every sample ever written
    std::vector<int16_t> take_;
    std::atomic<uint64_t> takeWritten_{ 0 };
    std::thread taker_;
    std::atomic<bool> taking_{ false };
    String takeStatus_;  // guarded by infoMutex_
    String patternName_;  // guarded by infoMutex_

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
    int samplesSinceTick_ = 1 << 30;   // since the last MIDI clock pulse (block-accurate)
    int tickInterval_ = 0;             // samples between the last two pulses
    int subStepsLeft_ = 0;             // 8ths / quarters: steps still to play inside this pulse
    double subStepIn_ = 0.0, subStepLen_ = 0.0;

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
    std::atomic<int> uiPause_{ -1 };
    std::atomic<float> uiMidiBpm_{ 0.0f };  // tempo of the incoming MIDI clock, 0 = no pulses

    // tells the grid macros which kit is loaded and loads one by name (StateLink.h); made last,
    // stopped first
    std::unique_ptr<StateLink> stateLink_;
    bool loadKitByName(const String& name);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
