// Surge SSP plugin (formerly Kette): engine + sample kits + clock/reset/fire inputs, mix and trigger outputs.
// Built on TheTechnobear's SSP base classes.
#pragma once

#include <atomic>
#include <mutex>
#include <thread>

#include "kette/Engine.h"
#include "kette/Kit.h"
#include "kette/Performer.h"
#include "HandOver.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "CpuMeter.h"
#include "PerfDump.h"
#include "drumio/DrumIO.h"
#include "drumio/Params.h"
#include "ssp/BaseProcessor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
PARAMETER_ID(density)
PARAMETER_ID(chaos)
PARAMETER_ID(lock)
PARAMETER_ID(seed)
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
    sspkit::PerfDump perfDump_{ "surge", this };  // touch /tmp/ssp-perf (PerfDump.h)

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

    // drumio (common/drumio): clock, transport, notes and trigger inputs, as in every drum plugin
    // of this repository. Voices are the 8 boxes; the control notes start at "Ctl notes" (default
    // C1 = 24): run, reset, pause now, throw (held).
    enum Control { CTL_PAUSE = drumio::CTL_FIRST_CUSTOM, CTL_THROW };
    static const drumio::Layout& ioLayout();

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter& density;
        Parameter& chaos;
        Parameter& lock;
        Parameter& seed;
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
        std::array<Parameter*, kette::kBoxes> hit{};
        std::array<Parameter*, kette::kBoxes> tune{};
        std::array<Parameter*, kette::kBoxes> decay{};
        std::array<Parameter*, kette::kBoxes> level_{};
        std::array<Parameter*, kette::kBoxes> roll{};
        std::array<Parameter*, kette::kBoxes> rollType{};
        std::array<Parameter*, kette::kBoxes> mode{};
        std::array<Parameter*, kette::kBoxes> start{};
        std::array<Parameter*, kette::kBoxes> send{};
        drumio::Params io;  // mode, clock, BPM, clock units, notes; io.note[b] = box b's note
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
    drumio::Clock activeClock() const { return drumio::Clock(activeClock_.load(std::memory_order_relaxed)); }

    // The wiring, as the editor sees it (message thread). setGraph hands it to the audio
    // thread without blocking it, and it is what gets saved with the preset.
    kette::Graph graph();
    void setGraph(const kette::Graph& g);

    // Fire a box by hand (soft buttons): plays at once, in every mode.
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
    float uiMidiBpm() const { return uiMidiBpm_.load(std::memory_order_relaxed); }  // the outside clock's tempo, 0 = none
    int uiPlay() const { return uiPlay_.load(std::memory_order_relaxed); }  // 0 stopped, 1 playing, 2 starting
    uint32_t startSeq() const { return startSeq_.load(std::memory_order_acquire); }  // counts starts
    String startCauseText() const;  // what started it last: "MIDI start", "run note C1 ch 3", "Play" ...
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
    void midiNoteInput(unsigned note, unsigned velocity) override;  // unused: notes are read in handleIncomingMidiMessage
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
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    kette::Performer perf_;
    kette::Engine& engine_ = perf_.engine;
    kette::KitPlayer& player_ = perf_.player;
    float sampleRate_ = 48000.0f;
    drumio::DrumIO io_;
    bool throwHeld_ = false;  // the throw control (note or Throw input) is held
    bool patternOn_ = true;   // drumio mode: the start boxes light the chain
    // play / stop: the clock steps are counted all the time (gridStep_), so a start with an outside clock
    // waits for the next bar of that count and comes in on the beat
    bool playing_ = false;  // the first block's RUN (the Play parameter) starts it
    bool startArmed_ = false;       // start on the next bar (outside clock)
    uint32_t gridStep_ = 0;
    std::atomic<int> uiPlay_{ 0 };  // 0 stopped, 1 playing, 2 starting on the next bar
    // what started the transport: a drumio::RunFrom, or one of these
    enum { CAUSE_MIDI_START = 10, CAUSE_MIDI_CONTINUE = 11 };
    void noteStart(int cause);
    std::atomic<int> startCause_{ -1 };
    std::atomic<uint32_t> startSeq_{ 0 };
    uint32_t lastStartSeq_ = 0;          // housekeeping thread: the last start it logged
    std::atomic<int> runNoteSeen_{ -1 };  // channel << 8 | note of the last run note that came in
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

    bool resetArmed_ = false;  // reset waits for the next clock step, as in the spec

    // trigger outputs: samples left high
    int trigLeft_[kette::kBoxes] = {};
    int trigLength_ = 240;  // 5 ms at 48 kHz, set in prepareToPlay

    // graph: uiGraph_ is the editor's copy; changes are swapped into the engine on the audio thread
    std::mutex uiGraphMutex_;
    kette::Graph uiGraph_;
    juce::SpinLock graphLock_;
    kette::Graph pendingGraph_;
    bool graphPending_ = false;

    // kit hand-over, worker -> audio thread, never freed there (common/sspkit/HandOver.h)
    sspkit::HandOver<kette::Kit> kitSlot_;  // common/sspkit/HandOver.h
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
    std::atomic<int> activeClock_{ 0 };  // drumio::Clock
    std::atomic<int> uiPause_{ -1 };
    std::atomic<float> uiMidiBpm_{ 0.0f };  // tempo of the incoming MIDI clock, 0 = no pulses

    // tells the grid macros which kit is loaded and loads one by name (StateLink.h); made last,
    // stopped first
    std::unique_ptr<StateLink> stateLink_;
    bool loadKitByName(const String& name);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
