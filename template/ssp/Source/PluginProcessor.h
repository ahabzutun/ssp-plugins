// Tmpl SSP plugin. The engine lives in core/ (plain C++); this file wires it to the SSP:
// parameters, CV/gate inputs, trigger outputs, clock (input / MIDI / internal), MIDI notes,
// sounds (loaded and made on worker threads, handed to the audio thread), saved state, the state
// link to the Pi, the CPU meter and diagnostics.
//
// Same structure as Surge and Hypha in this repository: read their PluginProcessor for the
// bigger versions of each part (sample loading on a worker thread, more clock modes, ...).
#pragma once

#include <array>
#include <atomic>
#include <mutex>
#include <thread>

#include "CpuMeter.h"
#include "PerfDump.h"
#include "HandOver.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "ssp/BaseProcessor.h"
#include "tmpl/Engine.h"
#include "tmpl/Sound.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
PARAMETER_ID(decay)
PARAMETER_ID(pitch)
PARAMETER_ID(level)
PARAMETER_ID(velocity)
PARAMETER_ID(chance)
PARAMETER_ID(seed)
PARAMETER_ID(clocksrc)
PARAMETER_ID(bpm)
PARAMETER_ID(play)  // momentary soft button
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
    enum { I_CLOCK, I_RESET, I_TRIG, I_PITCH, I_CHANCE, I_MAX };
    enum { O_MIX_L, O_MIX_R, O_HIT, O_MAX };
    enum ClockSource { CLK_AUTO, CLK_INTERNAL, CLK_INPUT, CLK_MIDI };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &decay, &pitch, &level, &velocity;
        Parameter &chance, &seed;
        Parameter &clockSrc, &bpm;
        Parameter& play;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread) ----
    int uiStep() const { return uiStep_.load(std::memory_order_relaxed); }
    bool uiStepFires(int k) const { return (uiPattern_.load(std::memory_order_relaxed) >> k) & 1u; }
    ClockSource activeClock() const { return ClockSource(activeClock_.load(std::memory_order_relaxed)); }
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    void play() { playRequest_.store(true); }  // PLAY button
    void stop() { stopRequest_.store(true); }  // STOP (left arrow)
    const CpuMeter& cpuMeter() const { return cpuMeter_; }  // this module's audio time (CpuMeter.h)

    // ---- sounds: WAVs in soundsRoot(), loaded on a worker thread (any thread may ask) ----
    static String soundsRoot();   // /media/BOOT/tmpl/sounds
    static String samplesRoot();  // /media/BOOT/samples: where the maker browses
    void loadSoundAsync(const String& path);  // empty = no sound (sine pings)
    bool loadSoundByName(const String& name);  // a file in soundsRoot() without .wav (state link)
    struct SoundInfo {
        String name = "no sound";
        String path;  // kept when loading failed, so a patch still points at it
        float seconds = 0;
        String status;  // loading ... / the error
        bool loading = false;
    };
    SoundInfo soundInfo();

    // making a sound on the module: WAVs -> soundsRoot()/<name>.wav, then loaded
    bool makeSoundAsync(const StringArray& files);  // false while one is being made
    struct MakeInfo {
        bool busy = false;
        float progress = 0;
        String status;  // what is happening, or the result / error of the last one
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
    void loadSoundJob(String path);
    void makeSoundJob(StringArray files);
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };

    // MIDI input by name: ALSA ids ("24-0") change when USB devices come up in another order
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    tmpl::Engine engine_;
    float sampleRate_ = 48000.0f;
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "tmpl", this };  // touch /tmp/ssp-perf (PerfDump.h)

    // sounds: worker -> audio thread, never freed or waited for there (common/sspkit/HandOver.h)
    sspkit::HandOver<tmpl::Sound> soundSlot_;
    std::thread loader_, maker_;
    std::mutex loaderMutex_;  // loadSoundAsync is called from the UI, the state link and a recall
    std::atomic<bool> making_{ false };
    std::mutex infoMutex_;  // guards info_ and make_
    SoundInfo info_;
    MakeInfo make_;

    // per-block scratch, sized in the constructor (never allocate on the audio thread)
    static constexpr int kMaxBlock = 8192;
    std::vector<float> outL_, outR_;
    struct BlockEvent {
        int offset;
        enum Kind { STEP, RESET, TRIG } kind;
        float a, b;
    };
    static constexpr int kMaxEvents = 512;
    std::vector<BlockEvent> events_;

    // inputs: edge detection, internal clock
    bool clockHigh_ = false, resetHigh_ = false, trigHigh_ = false;
    double internalPhase_ = 0.0;
    int samplesSinceMidiClock_ = 1 << 30;
    int midiTickCount_ = 0;
    int hitTrig_ = 0, trigLength_ = 240;

    // from other threads (MIDI, UI) to the audio thread
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<bool> midiStart_{ false }, playRequest_{ false }, stopRequest_{ false };
    static constexpr int kNoteFifo = 32;
    std::array<std::atomic<uint32_t>, kNoteFifo> noteFifo_{};
    std::atomic<uint32_t> noteWrite_{ 0 };
    uint32_t noteRead_ = 0;

    // to the UI / diagnostics
    std::atomic<int> uiStep_{ 0 };
    std::atomic<uint32_t> uiPattern_{ 0 };
    std::atomic<int> activeClock_{ CLK_INTERNAL };
    std::atomic<uint32_t> audioBlocks_{ 0 };  // the SSP only runs patched modules
    std::atomic<uint32_t> hitsSeen_{ 0 };

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
