// Thrum SSP plugin. The engine lives in core/ (plain C++, thrum::Compressor); this file wires it to
// the SSP: parameters, the four audio channels, CV inputs, GR outputs, saved state, the state link
// to the Pi, the CPU meter and diagnostics.
#pragma once

#include <array>
#include <atomic>
#include <thread>

#include "CpuMeter.h"
#include "PerfDump.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "ssp/BaseProcessor.h"
#include "thrum/Compressor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
// MAIN
PARAMETER_ID(input)
PARAMETER_ID(output)
PARAMETER_ID(mix)
PARAMETER_ID(link)
// SPLIT
PARAMETER_ID(bands)
PARAMETER_ID(x1)
PARAMETER_ID(x2)
PARAMETER_ID(x3)
// BAND 1..4
PARAMETER_ID(thr1)
PARAMETER_ID(ratio1)
PARAMETER_ID(atk1)
PARAMETER_ID(rel1)
PARAMETER_ID(thr2)
PARAMETER_ID(ratio2)
PARAMETER_ID(atk2)
PARAMETER_ID(rel2)
PARAMETER_ID(thr3)
PARAMETER_ID(ratio3)
PARAMETER_ID(atk3)
PARAMETER_ID(rel3)
PARAMETER_ID(thr4)
PARAMETER_ID(ratio4)
PARAMETER_ID(atk4)
PARAMETER_ID(rel4)
// GAIN
PARAMETER_ID(mk1)
PARAMETER_ID(mk2)
PARAMETER_ID(mk3)
PARAMETER_ID(mk4)
// DETECT
PARAMETER_ID(detect)
PARAMETER_ID(knee)
PARAMETER_ID(range)
PARAMETER_ID(linkamt)
// soft buttons (toggles) and the left arrow
PARAMETER_ID(byp1)
PARAMETER_ID(byp2)
PARAMETER_ID(byp3)
PARAMETER_ID(byp4)
PARAMETER_ID(solo1)
PARAMETER_ID(solo2)
PARAMETER_ID(solo3)
PARAMETER_ID(solo4)
PARAMETER_ID(bypass)
// added in milestone 4 (after the others: MIDI mappings are kept by position)
PARAMETER_ID(lift1)
PARAMETER_ID(lift2)
PARAMETER_ID(lift3)
PARAMETER_ID(lift4)
PARAMETER_ID(range1)
PARAMETER_ID(range2)
PARAMETER_ID(range3)
PARAMETER_ID(range4)
PARAMETER_ID(autorel)
#undef PARAMETER_ID
}  // namespace ID

class PluginProcessor : public ssp::BaseProcessor, private AudioProcessorParameter::Listener {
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
    // output i on the way out. The four audio channels are the same index both ways, so Thrum
    // processes them in place; the CV inputs (4, 5) are read before the GR outputs (4..7) are written,
    // and the engine reads each tick of KEY (6) before it writes that tick of GR 3 (also 6).
    // New inputs / outputs only ever go at the end (before I_MAX / O_MAX): patches store them by index.
    enum { I_FL, I_FR, I_RL, I_RR, I_THR, I_MIX, I_KEY, I_MAX };
    enum { O_FL, O_FR, O_RL, O_RR, O_GR1, O_GR2, O_GR3, O_GR4, O_MAX };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &input, &output, &mix, &link;
        Parameter &bands, &x1, &x2, &x3;
        std::array<Parameter*, 4> thr, ratio, atk, rel, mk, byp, solo;
        Parameter &detect, &knee, &range, &linkAmt;
        Parameter& bypass;
        std::array<Parameter*, 4> lift, bandRange;
        Parameter& autoRel;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread) ----
    struct UiMeters {
        float grDb[thrum::kMaxBands][thrum::kLanes];
        float in[thrum::kLanes], out[thrum::kLanes];  // peak dB since the last read
        float levelDb[thrum::kMaxBands];              // each band's detected level now
        float liftDb[thrum::kMaxBands];               // each band's upward gain now
        int bands;
    };
    UiMeters uiMeters();  // takes the peaks (GR: the most since the last call)
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    uint32_t paramSerial() const { return paramSerial_.load(std::memory_order_relaxed); }
    const CpuMeter& cpuMeter() const { return cpuMeter_; }
    int activeBands() const { return activeBands_.load(std::memory_order_relaxed); }
    bool keyActive() const { return keyActive_.load(std::memory_order_relaxed); }  // KEY is patched

    // value <-> text helpers shared with the editor
    static float xoverHz(float v);  // 0..1 -> 30 Hz .. 16 kHz (log)
    static float attackMs(float v);   // 0..1 -> 0.3 .. 200 ms (log)
    static float releaseMs(float v);  // 0..1 -> 10 .. 2000 ms (log)

protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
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
    thrum::Settings readSettings(float thrCv, float mixCv);

    // any parameter (encoder, MIDI, CV-free automation, state recall) -> the screen repaints
    void parameterValueChanged(int, float) override { paramSerial_.fetch_add(1, std::memory_order_relaxed); }
    void parameterGestureChanged(int, bool) override {}

    // Every 2 s on its own thread (the SSP host runs no JUCE message loop): diagnostics, MIDI
    // reconnect by name.
    void housekeeping();
    void writeDebugState();
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };

    // MIDI input by name: ALSA ids ("24-0") change when USB devices come up in another order
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    thrum::Compressor comp_;
    float sampleRate_ = 48000.0f;
    static constexpr int kMaxBlock = 8192;

    // to the UI / diagnostics (audio thread writes, UI reads; a torn read only shows a mixed frame)
    std::array<std::atomic<float>, thrum::kMaxBands * thrum::kLanes> uiGr_{};
    std::array<std::atomic<float>, thrum::kLanes> uiIn_{}, uiOut_{};
    std::array<std::atomic<float>, thrum::kMaxBands> uiLevel_{}, uiLift_{};
    std::atomic<int> activeBands_{ 3 };
    std::atomic<bool> keyActive_{ false };
    std::atomic<uint32_t> audioBlocks_{ 0 };  // the SSP only runs patched modules
    std::atomic<uint32_t> paramSerial_{ 0 };
    std::atomic<int> lastBlockSize_{ 0 };
    // audio thread: what the engine's settings were last built from
    uint32_t settingsSerial_ = 0;
    float lastThrCv_ = 0.0f, lastMixCv_ = 0.0f;
    bool settingsValid_ = false;
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "thrum", this };  // touch /tmp/ssp-perf (PerfDump.h)

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
