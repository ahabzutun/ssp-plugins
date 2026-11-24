// Frond SSP plugin. The engine lives in core/ (plain C++); this file wires it to the SSP:
// parameters, CV/gate inputs, quad and trigger outputs, clock (input / MIDI / internal), MIDI
// notes and fixed CCs, saved state, the state link to the Pi, and diagnostics.
#pragma once

#include <array>
#include <atomic>
#include <thread>

#include "StateLink.h"
#include "frond/Engine.h"
#include "frond/Kits.h"
#include "frond/Mutate.h"
#include "kette/Kit.h"
#include "kette/KitMaker.h"

#include <mutex>
#include "CpuMeter.h"
#include "ssp/BaseProcessor.h"

using namespace juce;

namespace ID {
#define PARAMETER_ID(str) constexpr const char* str{ #str };
// soft buttons
PARAMETER_ID(run)
PARAMETER_ID(gate)
PARAMETER_ID(spawn)
PARAMETER_ID(kickfire)
PARAMETER_ID(snarefire)
// base
PARAMETER_ID(k_hits)
PARAMETER_ID(k_rot)
PARAMETER_ID(k_chance)
PARAMETER_ID(k_drift)
PARAMETER_ID(s_hits)
PARAMETER_ID(s_rot)
PARAMETER_ID(s_chance)
PARAMETER_ID(s_drift)
PARAMETER_ID(k_vel)
PARAMETER_ID(s_vel)
PARAMETER_ID(k_anchor)
PARAMETER_ID(s_anchor)
// bursts
PARAMETER_ID(spawnfrom)
PARAMETER_ID(span)
PARAMETER_ID(split)
PARAMETER_ID(depth)
PARAMETER_ID(branch)
PARAMETER_ID(bdecay)
PARAMETER_ID(lean)
PARAMETER_ID(jitter)
PARAMETER_ID(ratio)
PARAMETER_ID(swing)
PARAMETER_ID(pspread)
PARAMETER_ID(leaves)
PARAMETER_ID(vmap)
PARAMETER_ID(oneslot)
PARAMETER_ID(blevel)
PARAMETER_ID(level)
// room
PARAMETER_ID(spread)
PARAMETER_ID(distance)
PARAMETER_ID(rotbars)
PARAMETER_ID(rotoffset)
PARAMETER_ID(rotmode)
PARAMETER_ID(rothz)
PARAMETER_ID(rootangle)
PARAMETER_ID(basespread)
// play
PARAMETER_ID(speed)
PARAMETER_ID(fine)
PARAMETER_ID(speedtarget)
PARAMETER_ID(gatemode)
PARAMETER_ID(quantise)
PARAMETER_ID(choke)
PARAMETER_ID(outmode)
PARAMETER_ID(lock)
PARAMETER_ID(seed)
PARAMETER_ID(baseseed)
PARAMETER_ID(clocksrc)
PARAMETER_ID(bpm)
PARAMETER_ID(clkin)
PARAMETER_ID(fixedcc)
// effects, mutate
PARAMETER_ID(crush)
PARAMETER_ID(decimate)
PARAMETER_ID(drive)
PARAMETER_ID(filter)
PARAMETER_ID(c_crush)
PARAMETER_ID(c_decim)
PARAMETER_ID(c_drive)
PARAMETER_ID(c_filter)
PARAMETER_ID(depthlink)
PARAMETER_ID(throwpct)
PARAMETER_ID(basedrive)
PARAMETER_ID(basecrush)
PARAMETER_ID(mutamt)
PARAMETER_ID(mutate)
PARAMETER_ID(undo)
// sync, divisions, microtiming
PARAMETER_ID(sync)
PARAMETER_ID(midiclk)
PARAMETER_ID(k_len)
PARAMETER_ID(s_len)
PARAMETER_ID(bswing)
PARAMETER_ID(flam)
PARAMETER_ID(ldrag)
PARAMETER_ID(snap)
PARAMETER_ID(snapgrid)
PARAMETER_ID(knote)
PARAMETER_ID(snote)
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

    // Inputs and outputs share one buffer (SSP API): channel i is input i on the way in and
    // output i on the way out, so every input of the block is read before any output is written.
    // New inputs / outputs only ever go at the end (before I_MAX / O_MAX): patches store them by index.
    enum {
        I_CLOCK, I_RESET, I_RUN, I_GATE, I_SPAWN, I_KICK, I_SNARE,
        I_SPEED, I_BRANCH, I_DEPTH, I_ROTATE,
        I_MUTATE, I_FX,
        I_MAX
    };
    enum {
        O_MIX_FL, O_MIX_FR, O_MIX_RL, O_MIX_RR,
        O_KICK, O_SNARE,
        O_FRAC_FL, O_FRAC_FR, O_FRAC_RL, O_FRAC_RR,
        O_THROW_L, O_THROW_R,
        O_TRIG_KICK, O_TRIG_SNARE, O_TRIG_FRAC, O_ACTIVITY,
        O_MAX
    };
    enum ClockSource { CLK_AUTO, CLK_INTERNAL, CLK_INPUT, CLK_MIDI };
    enum SyncMode { SYNC_LOCKED, SYNC_FREE };

    // Fixed MIDI map (channel as set on the SSP). Every parameter can also be MIDI-learned;
    // turn "Fixed CC" off when a learned CC would clash with these.
    // Kick and snare notes are set on the SETUP page (default 36 / 38); the others are fixed.
    enum Note { N_KICK = 36, N_SNARE = 38, N_RUN = 40, N_GATE = 41, N_MUTATE = 42, N_UNDO = 43, N_SPAWN = 44 };
    enum Cc { CC_SPEED = 20, CC_FINE, CC_BRANCH, CC_DEPTH, CC_CRUSH, CC_DRIVE, CC_CHANCE, CC_ROTATE };

    struct SlotParams {
        RangedAudioParameter *src = nullptr, *pitch = nullptr, *decay = nullptr, *ctrl = nullptr,
                             *level = nullptr;
    };

    struct PluginParams {
        using Parameter = juce::RangedAudioParameter;
        explicit PluginParams(AudioProcessorValueTreeState&);
        Parameter &run, &gate, &spawn, &kickFire, &snareFire;
        Parameter &kHits, &kRot, &kChance, &kDrift, &sHits, &sRot, &sChance, &sDrift;
        Parameter &kVel, &sVel, &kAnchor, &sAnchor;
        Parameter &spawnFrom, &span, &split, &depth, &branch, &bDecay, &lean, &jitter;
        Parameter &ratio, &swing, &pSpread, &leaves, &vMap, &oneSlot, &bLevel, &level;
        Parameter &spread, &distance, &rotBars, &rotOffset, &rotMode, &rotHz, &rootAngle, &baseSpread;
        Parameter &speed, &fine, &speedTarget, &gateMode, &quantise, &choke, &outMode, &lock;
        Parameter &seed, &baseSeed, &clockSrc, &bpm, &clkIn, &fixedCc;
        Parameter &crush, &decimate, &drive, &filter, &cCrush, &cDecim, &cDrive, &cFilter;
        Parameter &depthLink, &throwPct, &baseDrive, &baseCrush, &mutAmt, &mutate, &undo;
        Parameter &sync, &midiClk, &kLen, &sLen, &bSwing, &flam, &lDrag, &snap, &snapGrid, &kNote, &sNote;
        std::array<SlotParams, frond::kSlots> slots;
    } params_;

    static BusesProperties getBusesProperties() {
        BusesProperties props;
        for (auto i = 0; i < I_MAX; i++) props.addBus(true, getInputBusName(i), AudioChannelSet::mono());
        for (auto i = 0; i < O_MAX; i++) props.addBus(false, getOutputBusName(i), AudioChannelSet::mono());
        return props;
    }

    // ---- for the UI (message thread) ----
    struct UiState {
        bool running = false, fractalOn = true, gate = false, waiting = false, locked = false;
        double pos = 0.0;  // steps
        float rotation = 0.0f, speed = 1.0f, bpm = 120.0f;
        int voices = 0, clock = CLK_INTERNAL;
        uint32_t kicks = 0, snares = 0, fractal = 0;
        int undo = 0, lockBars = 0, seed = 1, speedStep = frond::kSpeedNormal;
        double seconds = 0.0;  // engine clock, for fading the room view
    };
    UiState uiState() const;

    // Recent hits for the screen: the audio thread writes a ring, the UI copies the newest.
    // Entries are plain values written before the index moves; a frame that races the audio
    // thread can at worst draw one stale dot.
    struct UiHit {
        double pos = 0.0, nodePos = 0.0, parentPos = 0.0;  // steps
        double t = 0.0;                                    // seconds (engine clock)
        float velocity = 0.0f, angle = 0.0f, dist = 0.0f;
        uint8_t kind = 0, level = 0, fx = 0, slot = 0;
    };
    static constexpr int kUiHits = 1024;
    int copyUiHits(UiHit* out, int max) const;  // oldest first
    uint32_t audioBlocks() const { return audioBlocks_.load(std::memory_order_relaxed); }

    // ---- kits (Kits.h): folders of WAVs; loading, importing and making run on worker threads ----
    static String kitsRoot();       // Frond's own kits
    static String surgeKitsRoot();  // Surge's, offered for import
    static String samplesRoot();    // WAVs for the kit maker
    // "" = built-in synths only. setSources: slots with a sample switch to Source "Sample", slots
    // without one back to their synth (a load from the browser; not when a preset restores one).
    void loadKitAsync(const String& folder, bool setSources);
    bool importSurgeKitAsync(const String& surgeFolder);  // false while the maker is busy
    enum MakeMode { MAKE_DRUMS, MAKE_MICRO };
    bool makeKitAsync(const StringArray& files, MakeMode mode);  // false while busy
    struct KitInfo {
        String name = "built-in synths", path;
        String sampleNames[frond::kSlots];
        String status;
        bool loading = false;
    };
    KitInfo kitInfo();
    struct MakeInfo {
        bool busy = false;
        float progress = 0.0f;
        String status;
    };
    MakeInfo makeInfo();
    void audition(int slot) { auditionSlot_.store(slot + 1); }  // plays a slot on its own
    void stop() { stopRequest_.store(true); }  // STOP (left arrow): stops dead
    // screen: touch /tmp/frond-nogl on the SSP to draw without the GPU (checked every 2 s)
    bool cpuDrawing() const { return noGl_.load(std::memory_order_relaxed); }
    void reportRender(float ms) {  // the whole software repaint, framework included
        uiRenderMs_.store(uiRenderMs_.load(std::memory_order_relaxed) * 0.9f + ms * 0.1f, std::memory_order_relaxed);
    }
    void reportDrawing(bool gpu, float ms) {
        uiGpu_.store(gpu, std::memory_order_relaxed);
        uiDrawMs_.store(uiDrawMs_.load(std::memory_order_relaxed) * 0.9f + ms * 0.1f, std::memory_order_relaxed);
        uiFrames_.fetch_add(1, std::memory_order_relaxed);
    }

protected:
    AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void midiNoteInput(unsigned note, unsigned velocity) override;
    void onMidiClock(double ts) override;
    void onMidiStart(double ts) override;
    void onMidiStop(double ts) override;
    void customToXml(XmlElement* xml) override;
    void customFromXml(XmlElement* xml) override;
    void midiToXml(XmlElement* xml) override;
    void midiFromXml(XmlElement* xml) override;
    // SysEx for the state link and the fixed CCs are taken here, the rest goes to the base class
    void handleIncomingMidiMessage(MidiInput* source, const MidiMessage& message) override;

private:
    bool isBusesLayoutSupported(const BusesLayout&) const override { return true; }
    static const String getInputBusName(int channelIndex);
    static const String getOutputBusName(int channelIndex);
    static float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }
    static int ival(RangedAudioParameter& p) { return int(std::lround(val(p))); }
    static void setParam(RangedAudioParameter& p, float normalised);
    frond::Settings buildSettings(float speedCv, float branchCv, float depthCv, float rotateCv, float fxCv);
    // mutate / undo: on the housekeeping thread, they write the parameters
    frond::Genome readGenome();
    void writeGenome(const frond::Genome& g);
    void doMutate();
    void doUndo();
    std::mutex undoLock_;
    frond::UndoStack undo_;
    uint32_t mutations_ = 0;
    std::atomic<bool> mutateRequest_{ false }, undoRequest_{ false };
    std::atomic<int> uiUndo_{ 0 };
    void handleCc(int cc, int value);

    // Every 100 ms on its own thread: the SSP host runs no JUCE message loop, so juce::Timer
    // never fires. Releases momentary buttons, mirrors RUN; every 2 s: diagnostics, MIDI reconnect.
    void housekeeping();
    void releaseTriggers();
    void loadKitJob(String folder, bool setSources);
    void importJob(String folder);
    void makeKitJob(StringArray files, MakeMode mode);
    void finishMake(const String& status, bool ok, const String& dir);
    void applyPendingKit();
    bool loadKitByName(const String& name);
    static String uniqueKitName(String base);
    // kit hand-over: worker -> pendingKit_ -> audio (activeKit_) -> retired_ -> worker frees it
    std::atomic<kette::Kit*> pendingKit_{ nullptr };
    std::atomic<kette::Kit*> retired_[4] = {};
    kette::Kit* activeKit_ = nullptr;  // audio thread only
    std::thread loader_, maker_;
    std::mutex loaderMutex_;  // loads come from the UI, the maker and the state link
    std::atomic<bool> making_{ false };
    std::mutex infoMutex_;
    KitInfo info_;
    MakeInfo make_;  // guarded by infoMutex_
    std::atomic<int> auditionSlot_{ 0 };
    void writeDebugState();
    std::thread house_;
    std::atomic<bool> quit_{ false };

    // MIDI input by name: ALSA ids ("24-0") change when USB devices come up in another order
    static String midiInNameFor(const String& id);
    static String midiInIdFor(const String& name);
    String midiInName_;

    frond::Engine engine_;
    float sampleRate_ = 48000.0f;

    // per-block scratch, sized in the constructor (never allocate on the audio thread)
    static constexpr int kMaxBlock = 8192;
    std::array<std::vector<float>, frond::OUT_COUNT> out_;
    struct BlockEvent {
        int offset;
        enum Kind { PULSE, RESET, RUN_TOGGLE, SPAWN, KICK, SNARE, GATE_IN } kind;
        float a;   // PULSE: steps per pulse; SPAWN / KICK / SNARE: velocity
        double b;  // PULSE: measured samples per step (0 = no estimate yet)
    };
    static constexpr int kMaxEvents = 512;
    std::vector<BlockEvent> events_;
    struct BlockHit {
        int offset;
        frond::HitKind kind;
        float velocity;
    };
    static constexpr int kMaxBlockHits = 1024;
    std::vector<BlockHit> hits_;

    // inputs: edge detection
    bool clockHigh_ = false, resetHigh_ = false, runHigh_ = false, spawnHigh_ = false, mutateHigh_ = false;
    bool kickHigh_ = false, snareHigh_ = false, gateInHigh_ = false;
    // clock tempo measurement
    int samplesSincePulse_ = 0;
    double pulsePeriod_ = 0.0;  // smoothed samples per pulse (clock input)
    int samplesSinceMidiClock_ = 1 << 30;
    double midiStepEst_ = 0.0;  // smoothed samples per 16th from MIDI clock
    // run / gate state (audio thread)
    bool wantRun_ = false, lastRunParam_ = false, gateNote_ = false, gateAll_ = false;
    // trigger / CV outputs
    int trigK_ = 0, trigS_ = 0, trigF_ = 0, trigLength_ = 240;
    float activity_ = 0.0f, activityMul_ = 0.9999f;

    // from other threads (MIDI, UI) to the audio thread
    std::atomic<int> midiClockTicks_{ 0 };
    std::atomic<bool> midiStart_{ false }, midiStop_{ false }, stopRequest_{ false };
    // triggers: 0 = none, else the velocity (a learned CC or the button's 1.0)
    std::atomic<float> spawnRequest_{ 0.0f }, kickRequest_{ 0.0f }, snareRequest_{ 0.0f };
    // the triggers' last values, for their rising edges (any thread that sets them)
    std::atomic<float> lastSpawn_{ 0.0f }, lastKick_{ 0.0f }, lastSnare_{ 0.0f }, lastMutate_{ 0.0f },
        lastUndo_{ 0.0f };
    void queueNote(int note, int velocity);
    // MIDI clock tempo: samples and steps between tick-bearing blocks
    int midiSamples_ = 0;
    double midiAccSamples_ = 0.0, midiAccSteps_ = 0.0;
    bool midiHaveFirst_ = false;
    static constexpr int kNoteFifo = 64;
    std::array<std::atomic<uint32_t>, kNoteFifo> noteFifo_{};
    std::atomic<uint32_t> noteWrite_{ 0 };
    uint32_t noteRead_ = 0;

    // to the UI / diagnostics
    std::atomic<bool> uiRunning_{ false }, uiWantRun_{ false }, uiFractalOn_{ true }, uiGate_{ false };
    std::atomic<bool> uiWaiting_{ false }, uiLocked_{ false };
    std::atomic<bool> noGl_{ false }, uiGpu_{ false };
    std::atomic<float> uiDrawMs_{ 0.0f }, uiRenderMs_{ 0.0f };
    std::atomic<uint32_t> uiFrames_{ 0 };
    std::atomic<double> uiPos_{ 0.0 };
    std::atomic<float> uiRotation_{ 0.0f }, uiSpeed_{ 1.0f }, uiBpm_{ 120.0f };
    std::atomic<int> uiVoices_{ 0 }, activeClock_{ CLK_INTERNAL };
    std::atomic<uint32_t> audioBlocks_{ 0 };  // the SSP only runs patched modules
    std::atomic<uint32_t> uiKicks_{ 0 }, uiSnares_{ 0 }, uiFractal_{ 0 };
    std::atomic<int> uiLock_{ 0 }, uiSeed_{ 1 }, uiSpeedStep_{ frond::kSpeedNormal };
    std::atomic<double> uiSeconds_{ 0.0 };
    std::array<UiHit, kUiHits> uiHits_{};
    std::atomic<uint32_t> uiHitWrite_{ 0 };

    // made last, stopped first
    std::unique_ptr<StateLink> stateLink_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginProcessor)
};
