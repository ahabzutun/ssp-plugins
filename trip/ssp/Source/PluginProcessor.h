// Trip SSP plugin. The engine lives in core/ (plain C++); this file wires it to the SSP:
// parameters, CV and trigger inputs, the four room outputs (+ a stereo fold-down), MIDI (grid
// notes, program change = pack), clock-synced room rotation, packs streamed from the card by a
// worker thread, saved state, the state link to the Pi, diagnostics.
#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <thread>

#include "CpuMeter.h"
#include "PerfDump.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "ssp/BaseProcessor.h"
#include "trip/Engine.h"
#include "trip/Pack.h"
#include "trip/PackMaker.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
// page 1 MORPH
PARAMETER_ID(x)
PARAMETER_ID(y)
PARAMETER_ID(spread)
PARAMETER_ID(glide)
// page 2 LOOPS
PARAMETER_ID(speed)
PARAMETER_ID(drift)
PARAMETER_ID(wander)
PARAMETER_ID(level)
// page 3 ROOM
PARAMETER_ID(rotate)
PARAMETER_ID(width)
PARAMETER_ID(rear)
PARAMETER_ID(sync)
// page 4 FILTER
PARAMETER_ID(mode)
PARAMETER_ID(cutoff)
PARAMETER_ID(res)
PARAMETER_ID(drive)
// page 5 DEGRADE (sound from milestone 4)
PARAMETER_ID(codec)
PARAMETER_ID(loss)
PARAMETER_ID(rate)
PARAMETER_ID(dmix)
// soft buttons
PARAMETER_ID(hold)      // toggle: X/Y CV ignored
PARAMETER_ID(jump)      // momentary: glide to a random cell
PARAMETER_ID(scatter)   // momentary: every slot wanders now
PARAMETER_ID(filteron)  // toggle
PARAMETER_ID(degradeon) // toggle
PARAMETER_ID(prevpack)  // momentary
PARAMETER_ID(nextpack)  // momentary
// added after the first test builds (appended: MIDI mappings are kept by position)
PARAMETER_ID(gridnotes)   // notes C3-D#4 jump to the cells (off by default)
PARAMETER_ID(progchange)  // program change n loads pack n (off by default)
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

    // Inputs and outputs share one buffer (SSP API): channel i is input i on the way in and
    // output i on the way out, so every input of the block is read before any output is written.
    // New inputs / outputs only ever go at the end (before I_MAX / O_MAX): patches store them by index.
    enum {
        I_X, I_Y, I_SPREAD, I_SPEED, I_ROTATE, I_CUTOFF, I_RES, I_CODEC, I_LOSS,
        I_JUMP, I_SCATTER, I_NEXTPACK, I_CLOCK, I_MAX
    };
    enum { O_FL, O_FR, O_RL, O_RR, O_MIX_L, O_MIX_R, O_MAX };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &x, &y, &spread, &glide;
        Parameter &speed, &drift, &wander, &level;
        Parameter &rotate, &width, &rear, &sync;
        Parameter &mode, &cutoff, &res, &drive;
        Parameter &codec, &loss, &rate, &dmix;
        Parameter &hold, &jump, &scatter, &filterOn, &degradeOn, &prevPack, &nextPack;
        Parameter &gridNotes, &progChange;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- packs (any thread; the loading itself runs on the worker)
    static String packsRoot();             // /media/BOOT/trip/packs
    StringArray packFolders() const;       // full paths, sorted by name, folders with a pack.trip
    void loadPackAsync(const String& folder);
    void stepPack(int delta);              // previous / next pack in packFolders()
    struct PackInfo {
        String name, path, status;
        int loops = 0;
        bool loading = false;
        std::array<String, trip::kSlots> slotNames;
    };
    PackInfo packInfo() const;

    // ---- making packs on the module (MAKE view): picked WAVs become a pack
    static String samplesRoot();           // /media/BOOT/samples
    static StringArray wavsIn(const String& folder);  // its WAVs, sorted (the first 16 are used)
    // up to 16 WAVs, in cell order, from anywhere; the pack is called name (made unique)
    void startMake(const StringArray& wavs, const String& name, float maxMinutes, float xfadeSeconds);
    void cancelMake() { makeCancel_.store(true); }
    struct MakeInfo {
        bool running = false;
        float progress = 0.0f;
        String target, status;
        StringArray lines;  // per recording: what came of it
    };
    MakeInfo makeInfo() const;


    // ---- for the UI
    const trip::Engine& engine() const { return engine_; }
    const CpuMeter& cpuMeter() const { return cpuMeter_; }
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    int activeClock() const { return activeClock_.load(std::memory_order_relaxed); }  // 0 none 1 input 2 midi

protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void onMidiClock(double ts) override;
    void onMidiStart(double ts) override;
    void customToXml(XmlElement* xml) override;
    void customFromXml(XmlElement* xml) override;
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    // SysEx for the state link, grid notes and program changes are taken here
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }
    static void setParam(RangedAudioParameter& p, float value);  // plain value, any non-audio thread
    void jumpToCell(int cell);  // sets X / Y (non-audio threads)
    void randomJump();

    // Worker thread (every 5 ms): fills the engine's rings from the card, frees retired streams,
    // walks through a pack change slot by slot, and does what the audio thread asked for
    // (JUMP / NEXT PACK triggers) that needs parameter writes.
    void worker();
    void startPackJob(const String& folder);
    void packJobStep();
    std::thread worker_;

    // Housekeeping (100 ms, own thread: the SSP host runs no JUCE message loop): releases
    // momentary buttons; every 2 s diagnostics and MIDI reconnect by name.
    void housekeeping();
    void releaseTriggers();
    void writeDebugState();
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };

    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    trip::Engine engine_;
    float sampleRate_ = 48000.0f;
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "trip", this };  // touch /tmp/ssp-perf (PerfDump.h)

    static constexpr int kMaxBlock = 8192;
    std::vector<float> out_[trip::kOuts];

    // inputs: trigger edges, clock for the room sync
    bool jumpHigh_ = false, scatterHigh_ = false, nextHigh_ = false, clockHigh_ = false;
    double clockSteps_ = 0.0;        // 16ths since start / reset
    double samplesSincePulse_ = 1e9, pulseInterval_ = 6000.0, pulseSteps_ = 1.0;
    int samplesSinceMidiClock_ = 1 << 30;
    bool synced_ = false;
    float syncOffset_ = 0.0f, syncDir_ = 0.0f;
    int syncBars_ = 0;

    // other threads -> audio
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<bool> midiStart_{ false };
    // audio -> worker
    std::atomic<int> jumpReq_{ 0 }, nextPackReq_{ 0 };

    // packs: requests from any thread, the job on the worker
    mutable std::mutex packMutex_;     // guards packRequest_ and info_
    String packRequest_;
    bool packRequested_ = false;
    PackInfo info_;
    struct PackJob {
        bool active = false;
        trip::Pack pack;
        std::string dir;
        int next = 0;            // next slot to hand over
        bool rolling = false;    // a change from a loaded pack: one slot every kRollMs
        double lastOffer = 0.0;  // ms
        std::unique_ptr<trip::SlotStream> waiting;  // opened, not yet taken by the engine
    } job_;                      // worker thread only
    bool engineHasPack_ = false; // worker thread only
    kette::Rng startDice_;       // worker thread only

    // pack maker thread
    std::thread maker_;
    std::atomic<bool> makeCancel_{ false };
    std::atomic<float> makeProgress_{ 0.0f };
    mutable std::mutex makeMutex_;
    MakeInfo make_;

    // to the UI / diagnostics
    std::atomic<int> activeClock_{ 0 };
    std::atomic<uint32_t> audioBlocks_{ 0 };
    std::atomic<uint32_t> cardFrames_{ 0 };  // read by the worker since the last dump
    // diagnostics: what MIDI arrives (notes in the grid range / program changes), per channel
    std::array<std::atomic<uint32_t>, 17> gridNotesSeen_{}, progChangesSeen_{};
    std::atomic<uint32_t> gridJumps_{ 0 }, packLoadsByMidi_{ 0 };

    std::unique_ptr<StateLink> stateLink_;  // made last, stopped first

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
