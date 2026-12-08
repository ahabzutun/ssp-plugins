// Spore SSP plugin. The engine lives in core/ (plain C++); this file wires it to the SSP:
// parameters, CV / gate inputs, the quad outputs and CV outputs, MIDI notes, map loading on a
// worker thread, saved state, the state link to the Pi, and diagnostics.
//
// Same structure as Surge and Hypha in this repository.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

#include "HandOver.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "CpuMeter.h"
#include "PerfDump.h"
#include "ssp/BaseProcessor.h"
#include "spore/Analyse.h"
#include "spore/Engine.h"
#include "spore/Freeze.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
// play
PARAMETER_ID(pitch)
PARAMETER_ID(fine)
PARAMETER_ID(time)
PARAMETER_ID(position)
// spectrum
PARAMETER_ID(tilt)
PARAMETER_ID(oddeven)
PARAMETER_ID(count)
PARAMETER_ID(stretch)
// map
PARAMETER_ID(loop)
PARAMETER_ID(slew)
PARAMETER_ID(skew)
PARAMETER_ID(noise)
// gate
PARAMETER_ID(attack)
PARAMETER_ID(decay)
PARAMETER_ID(spread)
PARAMETER_ID(lpg)
// space
PARAMETER_ID(field)
PARAMETER_ID(speed)
PARAMETER_ID(theta)
PARAMETER_ID(scale)
// room
PARAMETER_ID(home)
PARAMETER_ID(distance)
PARAMETER_ID(doppler)
PARAMETER_ID(air)
// out
PARAMETER_ID(level)
PARAMETER_ID(drive)
PARAMETER_ID(seed)
// buttons
PARAMETER_ID(gatebtn)  // momentary
PARAMETER_ID(hold)     // toggle
PARAMETER_ID(reset)    // momentary
PARAMETER_ID(freeze)   // toggle
PARAMETER_ID(quad)     // toggle, on = quad
// milestone 3: pulses, clock, modulator
PARAMETER_ID(pulse)    // toggle: pulses on
PARAMETER_ID(pulseamt)
PARAMETER_ID(center)
PARAMETER_ID(width)
PARAMETER_ID(rate)     // pulse every n 16ths of the clock
PARAMETER_ID(bpm)      // internal clock when nothing else clocks
PARAMETER_ID(modmode)
PARAMETER_ID(ratio)
PARAMETER_ID(index)
// after the first push
PARAMETER_ID(shimmer)
PARAMETER_ID(midiclk)  // what one MIDI clock message is worth: 24 ppqn / 16ths / 8ths / quarters
PARAMETER_ID(clockin)  // the same for a Clock input trigger
PARAMETER_ID(filtmode)
PARAMETER_ID(cutoff)   // octaves above the played fundamental
PARAMETER_ID(slope)
PARAMETER_ID(reso)
PARAMETER_ID(savebtn)  // momentary: save the frozen spectrum as a map and a WAV
PARAMETER_ID(image)    // left/right timing cue
PARAMETER_ID(notes)    // what a MIDI note does: gate + pitch / pitch / off
// SHAPE and CHORD pages
PARAMETER_ID(formant)
PARAMETER_ID(shift)
PARAMETER_ID(contrast)
PARAMETER_ID(blur)
PARAMETER_ID(chord)
PARAMETER_ID(chordtype)
PARAMETER_ID(chordmode)
PARAMETER_ID(chordroot)
PARAMETER_ID(limiter)
PARAMETER_ID(ceiling)
#undef PARAMETER_ID
}  // namespace ID

class PluginProcessor : public ssp::BaseProcessor {
public:
    const CpuMeter& cpuMeter() const { return cpuMeter_; }  // this module's audio time (CpuMeter.h)

private:
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "spore", this };  // touch /tmp/ssp-perf (PerfDump.h)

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
    // Center and Clock drive the pulses (milestone 3); Pulse is their output.
    enum { I_GATE, I_VOCT, I_TIME, I_POSITION, I_TILT, I_CENTER, I_SPEED, I_THETA, I_RESET, I_CLOCK,
           I_FREEZE, I_CUTOFF, I_CHORD, I_FORMANT, I_MAX };
    enum { O_OUT1, O_OUT2, O_OUT3, O_OUT4, O_ENV, O_CENTROID, O_PULSE, O_LO, O_HI, O_MAX };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &pitch, &fine, &time, &position;
        Parameter &tilt, &oddEven, &count, &stretch;
        Parameter &loop, &slew, &skew, &noise;
        Parameter &attack, &decay, &spread, &lpg;
        Parameter &field, &speed, &theta, &scale;
        Parameter &home, &distance, &doppler, &air;
        Parameter &level, &drive, &seed;
        Parameter &gateBtn, &hold, &reset, &freeze, &quad;
        Parameter &pulse, &pulseAmount, &center, &width, &rate, &bpm;
        Parameter &modMode, &ratio, &index;
        Parameter &shimmer, &midiClk, &clockIn;
        Parameter &filtMode, &cutoff, &slope, &reso;
        Parameter &saveBtn, &image, &notes;
        Parameter &formant, &shift, &contrast, &blur;
        Parameter &chord, &chordType, &chordMode, &chordRoot;
        Parameter &limiter, &ceiling;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- maps (any thread but audio) ----
    static String mapsRoot();                // /media/BOOT/spore/maps on the SSP
    StringArray mapFiles() const;            // every .utu under mapsRoot(), sorted
    void loadMapAsync(const String& path);   // empty = the built-in harmonic map
    struct MapInfo {
        String name = "harmonic", path, status;
        int lanes = 0, dropped = 0;
        float seconds = 0.0f, fundamental = 0.0f;
        bool loading = false;
    };
    MapInfo mapInfo() const;

    // ---- making maps on the module: a WAV from samplesRoot() -> mapsRoot()/<name>.utu, then loaded ----
    static String samplesRoot();  // /media/BOOT/samples on the SSP
    struct MakeInfo {
        bool busy = false;
        float progress = 0.0f;  // 0..1
        String status;          // "made <name> ..." or "failed: ..."
    };
    MakeInfo makeInfo() const;
    bool makeMapAsync(const String& wav, const spore::AnalyseSettings& settings);  // false while one runs

    // ---- saving a freeze: <maps>/frozen/<name>.utu and <samples>/spore/<name>.wav ----
    void saveFrozenAsync();
    String saveStatus() const;  // what the last save did ("" after a while)

    // ---- for the UI ----
    struct Snapshot {
        std::array<spore::Engine::Lane, spore::kLanes> lanes{};
        float playhead = 0.0f, duration = 0.0f, envelope = 0.0f;
        bool gate = false, quad = true, pulses = false, frozen = false;
        int filter = 0;        // spore::Filter
        float chord = 0.0f;    // with the Chord input
        int chordType = 4;
        bool chordSplit = false;
        float limiterDb = 0.0f;  // gain reduction, dB (<= 0), the most in the last few blocks
        float cutoffHz = 0.0f;
        std::array<float, spore::kLanes> fzF{}, fzA{}, fzB{};  // the frozen spectrum (amp 0 = none)
        float fundamental = 110.0f;
        spore::Settings settings;
        std::array<float, spore::kLanes> chance{};  // the pulse bell
        uint32_t pulseCount = 0;                    // rounds that fired something
    };
    void uiSnapshot(Snapshot& s);  // latest state, copied under a short lock
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    float cpuLoad() const { return cpuMeter_.average(); }  // share of the block's time, last second
    enum ClockSource { CLK_INTERNAL, CLK_INPUT, CLK_MIDI };
    ClockSource activeClock() const { return ClockSource(activeClock_.load(std::memory_order_relaxed)); }
    bool midiStopped() const { return midiStopped_.load(std::memory_order_relaxed); }
    static int rateTicks(int choice);  // the Rate choice in clock ticks (24 per quarter note)

    // the editor's whole software repaint (framework included), smoothed: for the debug file
    void reportRender(float ms) { renderMs_.store(renderMs_.load(std::memory_order_relaxed) * 0.9f + ms * 0.1f, std::memory_order_relaxed); }
    std::atomic<float> renderMs_{ 0.0f };
    void reportOverlay(float ms) { overlayMs_.store(overlayMs_.load(std::memory_order_relaxed) * 0.9f + ms * 0.1f, std::memory_order_relaxed); }
    std::atomic<float> overlayMs_{ 0.0f };  // the main view's moving parts, every frame
protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void midiNoteInput(unsigned note, unsigned velocity) override;
    void pushNote(unsigned note, unsigned velocity);
    void onMidiClock(double ts) override;
    void onMidiStart(double ts) override;
    void onMidiStop(double ts) override;
    void onMidiContinue(double ts) override;
    void customToXml(XmlElement* xml) override;
    void customFromXml(XmlElement* xml) override;
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    // SysEx for the state link is taken here, everything else goes to the base class
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

    // Every 100 ms on its own thread: the SSP host runs no JUCE message loop, so juce::Timer
    // never fires. Releases momentary buttons; every 2 s: diagnostics, MIDI reconnect by name.
    void housekeeping();
    void releaseTriggers();
    void writeDebugState();
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };

    // MIDI input by name: ALSA ids ("24-0") change when USB devices come up in another order
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    spore::Engine engine_;
    float sampleRate_ = 48000.0f;

    // map hand-over, worker -> audio thread, never freed there (common/sspkit/HandOver.h)
    void loadMapJob(String path);
    void applyPendingMap();
    void makeMapJob(String wav, spore::AnalyseSettings settings);
    void saveFrozenJob(Snapshot snap, String mapName);
    std::thread saver_;
    std::mutex saverMutex_;
    mutable std::mutex saveMutex_;
    String saveStatus_;
    double saveStatusAt_ = 0.0;
    std::atomic<bool> saving_{ false };
    // a capture from a saved patch, put back on the audio thread
    std::array<float, spore::kLanes> restoreF_{}, restoreA_{}, restoreB_{};
    std::atomic<bool> restorePending_{ false };
    std::thread maker_;
    std::mutex makerMutex_;
    mutable std::mutex makeMutex_;
    MakeInfo make_;
    std::atomic<float> makeProgress_{ 0.0f };
    sspkit::HandOver<spore::Map> mapSlot_;  // common/sspkit/HandOver.h
    std::thread loader_;
    std::mutex loaderMutex_;           // loadMapAsync is called from the UI and the state link
    mutable std::mutex infoMutex_;
    MapInfo info_;

    // per-block scratch, sized in the constructor (never allocate on the audio thread)
    static constexpr int kMaxBlock = 8192;
    std::array<std::vector<float>, spore::kOutputs> out_;
    struct BlockEvent {
        int offset;
        enum Kind { GATE_ON, GATE_OFF, TICKS, RESTART } kind;
        int n = 1;  // TICKS: how many clock ticks (24 per quarter)
    };
    static constexpr int kMaxEvents = 512;
    std::vector<BlockEvent> events_;

    // inputs
    bool gateHigh_ = false, resetHigh_ = false;
    bool cvGate_ = false;  // the Gate input's state
    bool clockHigh_ = false;
    bool freezeHigh_ = false;  // the Freeze input's state
    double internalPhase_ = 0.0;      // internal clock, in ticks
    int tickCount_ = 0;               // clock ticks (24 per quarter) since the last restart
    int samplesSinceMidiClock_ = 1 << 30;
    int pulseTrig_ = 0, trigLength_ = 240;
    std::atomic<uint32_t> pulsesFired_{ 0 };  // pulse rounds that fired something

    // from other threads (MIDI, UI) to the audio thread
    std::atomic<bool> resetRequest_{ false };
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<bool> midiStart_{ false };
    std::atomic<bool> midiStopped_{ false };  // after a MIDI Stop, MIDI clock drives no pulses until Start / Continue
    static constexpr int kNoteFifo = 64;
    std::array<std::atomic<uint32_t>, kNoteFifo> noteFifo_{};  // note << 8 | velocity (0 = off)
    std::atomic<uint32_t> noteWrite_{ 0 };
    uint32_t noteRead_ = 0;
    int midiNote_ = -1;          // the note that holds the gate, -1 = none (audio thread)
    int pitchNote_ = -1;         // the last note played: sets the pitch, kept after release (-1 = none yet)
    int notesMode_ = 0;          // 0 gate + pitch, 1 pitch, 2 off (audio thread)
    float midiVelocity_ = 1.0f;
    std::array<uint8_t, 128> held_{};  // keys down, for last-note priority
    std::array<uint32_t, 128> heldOrder_{};
    uint32_t heldCounter_ = 0;

    // to the UI / diagnostics
    juce::SpinLock snapLock_;
    Snapshot snap_;
    std::atomic<uint32_t> audioBlocks_{ 0 };  // the SSP only runs patched modules
    std::atomic<int> activeClock_{ CLK_INTERNAL };

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
