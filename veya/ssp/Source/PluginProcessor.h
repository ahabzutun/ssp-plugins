// Veya SSP plugin (milestone 4: tunings). The engine lives in core/ (plain C++): four lanes of
// spectral warp and retune (an asymmetric STFT, 6.7 ms at Normal) with an attack pass. This file
// wires it to the SSP: parameters, the four audio lanes in place, the Note and CV inputs, the Onset
// output, the curve's points and presets, tuning files and chords, the state link, the CPU meter
// and diagnostics.
#pragma once

#include <array>
#include <atomic>

#include "CpuMeter.h"
#include "PerfDump.h"
#include "Housekeeper.h"
#include "MidiByName.h"
#include "StateLink.h"
#include "ssp/BaseProcessor.h"
#include "veya/Engine.h"
#include "veya/Mod.h"
#include "veya/Scala.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
PARAMETER_ID(attraction)
PARAMETER_ID(root)
PARAMETER_ID(scale)
PARAMETER_ID(speed)
PARAMETER_ID(mix)
PARAMETER_ID(output)
PARAMETER_ID(focus)
PARAMETER_ID(ring)
PARAMETER_ID(edge)
PARAMETER_ID(sensitivity)
PARAMETER_ID(hold)
PARAMETER_ID(fade)
// milestone 3: the warp curve
PARAMETER_ID(warp)
PARAMETER_ID(shift)
PARAMETER_ID(bend)
PARAMETER_ID(pivot)
PARAMETER_ID(smooth)
PARAMETER_ID(points)
PARAMETER_ID(point)
// then per point (p1in, p1out, p1size .. p8size, see pointId()), then the soft buttons
PARAMETER_ID(addpoint)
PARAMETER_ID(delpoint)
PARAMETER_ID(curves)
PARAMETER_ID(ch1)
PARAMETER_ID(ch2)
PARAMETER_ID(ch3)
PARAMETER_ID(ch4)
// milestone 4: tunings
PARAMETER_ID(source)
PARAMETER_ID(glide)
// milestone 5: shaping
PARAMETER_ID(purity)
PARAMETER_ID(time)
PARAMETER_ID(energy)
PARAMETER_ID(shapecv)
// milestone 6: modulation
PARAMETER_ID(modrate)
PARAMETER_ID(modshape)
PARAMETER_ID(modtarget)
PARAMETER_ID(modamount)
PARAMETER_ID(folamount)
PARAMETER_ID(foltarget)
PARAMETER_ID(life)
PARAMETER_ID(foltime)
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
    // output i on the way out. Lane i is In i -> Out i, processed in place.
    // New inputs / outputs only ever go at the end (before I_MAX / O_MAX): patches store them by index.
    // Note 1-4: 1 V/oct (0 V = C4), the chord partials are pulled to (Source Chord or Scale & Chord).
    // Attract / Warp CV: +-5 V = +-100 %. Shift CV: 1 V/oct, moves the whole curve.
    enum { I_IN1, I_IN2, I_IN3, I_IN4, I_NOTE1, I_NOTE2, I_NOTE3, I_NOTE4, I_ATTRACT, I_WARP, I_SHIFT, I_SHAPE, I_MAX };
    // Onset: 5 ms trigger per hit on lane 1. Pitch 1-2: V/oct (0 V = C4) of the two loudest notes lane 1's
    // tuning snaps to (held while none); Level 1-2: theirs, -60 .. 0 dBFS = 0 .. 5 V.
    enum { O_OUT1, O_OUT2, O_OUT3, O_OUT4, O_ONSET, O_PITCH1, O_PITCH2, O_LEVEL1, O_LEVEL2, O_MAX };

    // what MOD 1 (the LFO) and MOD 2 (the follower) can move; at 100 % each moves its control by
    // 100 % (Shift by 12 semitones)
    // T_TIME, T_ENERGY: Time and Energy are gone; their places stay (patches store the target's
    // position) and move nothing
    enum ModTarget { T_ATTRACT, T_WARP, T_SHIFT, T_BEND, T_FOCUS, T_PURITY, T_TIME, T_ENERGY, T_EDGE, T_MIX, T_COUNT };
    static StringArray modTargetNames() {
        return { "Attract", "Warp", "Shift", "Bend", "Focus", "Purity", "-", "-", "Edge", "Mix" };
    }
    static float modRateHz(float v) { return 0.02f * std::pow(1000.0f, v / 100.0f); }  // 0..100 -> 0.02..20 Hz
    static float followSec(float v) { return 0.005f * std::pow(200.0f, v / 100.0f); }  // 0..100 -> 5 ms..1 s

    // a curve point's parameter ids: p<i+1>in, p<i+1>out, p<i+1>size
    static String pointId(int i, const char* what) { return "p" + String(i + 1) + what; }

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &attraction, &root, &scale, &speed;
        Parameter &mix, &output;
        Parameter &focus, &ring;
        Parameter &edge, &sensitivity, &hold, &fade;
        Parameter &warp, &shift, &bend, &pivot, &smooth;
        Parameter &points, &point;
        std::array<Parameter*, veya::kMaxPoints> in{}, out{}, size{};
        Parameter &addPoint, &delPoint, &curves;
        std::array<Parameter*, veya::kLanes> ch{};
        Parameter &source, &glide;
        Parameter &purity, &time, &energy, &shapeCv;
        Parameter &modRate, &modShape, &modTarget, &modAmount, &folAmount, &folTarget, &life, &folTime;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- the curve (any thread; reads the parameters) ----
    veya::WarpSettings warpSettings() const;
    int pointCount() const;
    int selectedPoint() const;  // 0-based; -1 when there are no points
    static constexpr int kPresets = 6;
    static const char* presetName(int i);
    int lastPreset() const { return lastPreset_.load(std::memory_order_relaxed); }
    // Hz <-> the 0..1 of the In / Out / Pivot parameters (log, 20 Hz .. 20 kHz)
    static float hzOf(float v) { return 20.0f * std::pow(1000.0f, v); }
    static float vOfHz(float hz) { return std::log(jlimit(20.0f, 20000.0f, hz) / 20.0f) / std::log(1000.0f); }

    // ---- tunings: .scl files (with a .kbm of the same name, if any) in tuningsDir() ----
    static String tuningsDir() { return "/media/BOOT/veya/tunings"; }
    // reads a tuning file; false and a reason when it can't. kbm: a .kbm next to it set rootHz
    static bool readTuningFile(const String& path, veya::Tuning& t, bool& kbm, String& description, String& error);
    // loads it for Scale = File (any thread but the audio thread); select: also set Scale to File
    bool loadTuningFile(const String& path, String& error, bool select = true);
    String tuningFile() const;  // the loaded file's path ("" = none)
    int fileScale() const { return veya::builtinCount(); }  // the Scale choice "File"
    static constexpr int kMaxChord = 16;
    String chordText();  // the chord's notes now (Note inputs and held MIDI notes)

    // ---- for the UI (message thread) ----
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }
    const CpuMeter& cpuMeter() const { return cpuMeter_; }
    float latencyMs() const { return latencyMs_.load(std::memory_order_relaxed); }
    bool laneActive(int l) const { return uiActive_[size_t(l)].load(std::memory_order_relaxed); }
    int lanePeaks(int l) const { return uiPeaks_[size_t(l)].load(std::memory_order_relaxed); }
    int lanePulled(int l) const { return uiPulled_[size_t(l)].load(std::memory_order_relaxed); }
    float laneLevel(int l);  // peak |output| since the UI last asked
    float laneGate(int l);   // the attack gate's highest level since the UI last asked
    int viewLane() const { return viewLane_.load(std::memory_order_relaxed); }  // the lane the spectrum shows
    const veya::Lane& lane(int l) const { return engine_.lane(l); }
    String tuningName();
    veya::Tuning tuning();  // the tuning the lanes pull to now (a copy the audio thread publishes)

protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    void customToXml(XmlElement* xml) override;    // the tuning file
    void customFromXml(XmlElement* xml) override;
    void midiNoteInput(unsigned, unsigned) override {}  // notes are taken in handleIncomingMidiMessage
    // SysEx for the state link is taken here, held notes too (the chord); the rest to the base class
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(const RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }
    static void set(RangedAudioParameter& p, float plain);

    // the tuning the lanes pull to, rebuilt in the audio thread when what it comes from changes
    void updateTuning(const float* noteCv);

    // soft buttons (they act in their callbacks; the housekeeping thread releases them)
    void addPoint();
    void deletePoint();
    void nextPreset();
    void releaseButtons();

    // Every 100 ms on its own thread (the SSP host runs no JUCE message loop): release the soft
    // buttons; every 2 s: diagnostics, MIDI reconnect by name.
    void housekeeping();
    void writeDebugState();
    sspkit::Housekeeper house_;  // common/sspkit/Housekeeper.h
    std::atomic<bool> quit_{ false };
    sspkit::MidiByName midiIn_;  // common/sspkit/MidiByName.h

    veya::Engine engine_;
    float sampleRate_ = 48000.0f;
    CpuMeter cpuMeter_;
    sspkit::PerfDump perfDump_{ "veya", this };  // touch /tmp/ssp-perf (PerfDump.h)
    static constexpr int kMaxBlock = 8192;
    int trigLength_ = 240;  // 5 ms
    int onsetTrig_ = 0;     // samples of the Onset trigger still to send
    veya::Modulators mods_;
    float modWarp_[3] = {};      // the modulation of Warp, Shift (st) and Bend: renewed every 4th block
                                 // (each change rebuilds the warp table)
    float pitchOut_[2] = {}, levelOut_[2] = {};  // Pitch / Level outputs (1.0 = 5 V)
    std::atomic<int> lastPreset_{ -1 };

    // the loaded tuning file: two slots; a load fills the one not in use, then flips fileSlot_
    veya::Tuning fileTuning_[2];
    bool fileKbm_[2] = {};
    std::atomic<int> fileSlot_{ 0 };
    std::atomic<uint32_t> fileGen_{ 0 };  // 0 = none loaded
    String filePath_;
    CriticalSection fileLock_;  // filePath_, and loads against each other
    // held MIDI notes (128 bits; the MIDI thread sets and clears them)
    std::array<std::atomic<uint32_t>, 4> held_{};
    // audio thread: what the tuning was built from, and the tuning
    struct TuningKey {
        int scale = -1, root = -1, source = -1;
        uint32_t fileGen = 0, held[4] = {};
        int cents[4] = {};  // the Note inputs, cents above C4 (only moves past 3 cents count)
        bool patched[4] = {};
        bool operator==(const TuningKey& o) const;
    };
    TuningKey key_;
    veya::Tuning fileCopy_;
    bool fileCopyKbm_ = false;
    uint32_t fileCopyGen_ = 0;
    veya::Tuning tuning_;
    uint32_t tuningId_ = 0;
    // to the UI: the tuning (two slots, flipped), the chord
    veya::Tuning uiTuning_[2];
    std::atomic<int> uiTuningSlot_{ 0 };
    std::array<std::atomic<float>, kMaxChord> chordHz_{};
    std::atomic<int> chordCount_{ 0 };

    // to the UI / diagnostics
    std::atomic<uint32_t> audioBlocks_{ 0 };  // the SSP only runs patched modules
    std::atomic<float> latencyMs_{ 0.0f };
    std::atomic<int> viewLane_{ 0 };
    std::array<std::atomic<bool>, veya::kLanes> uiActive_{};
    std::array<std::atomic<int>, veya::kLanes> uiPeaks_{}, uiPulled_{};
    std::array<std::atomic<float>, veya::kLanes> uiLevel_{}, uiGate_{};

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
