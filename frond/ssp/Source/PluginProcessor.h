// Frond SSP plugin. The engine lives in core/ (plain C++); this file wires it to the SSP:
// parameters, CV/gate inputs, quad and trigger outputs, fixed CCs, saved state, the state link to
// the Pi, and diagnostics. Clock, transport, notes and trigger inputs go through drumio
// (common/drumio), the same as in every drum plugin of this repository.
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
#include "drumio/DrumIO.h"
#include "drumio/Params.h"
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
PARAMETER_ID(k_len)
PARAMETER_ID(s_len)
PARAMETER_ID(bswing)
PARAMETER_ID(flam)
PARAMETER_ID(ldrag)
PARAMETER_ID(snap)
PARAMETER_ID(snapgrid)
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
    // drumio: what notes, trigger inputs and fire buttons play (voices) and do (controls). The
    // control notes start at "Ctl notes" (default C1 = 24): run, reset, gate (held), mutate, undo.
    enum Voice { V_KICK, V_SNARE, V_BURST, V_COUNT };
    enum Control { CTL_GATE = drumio::CTL_FIRST_CUSTOM, CTL_MUTATE, CTL_UNDO };
    static const drumio::Layout& ioLayout();

    // Fixed CCs (channel as set on the SSP). Every parameter can also be MIDI-learned; turn
    // "Fixed CC" off when a learned CC would clash with these.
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
        Parameter &seed, &baseSeed, &fixedCc;
        Parameter &crush, &decimate, &drive, &filter, &cCrush, &cDecim, &cDrive, &cFilter;
        Parameter &depthLink, &throwPct, &baseDrive, &baseCrush, &mutAmt, &mutate, &undo;
        Parameter &kLen, &sLen, &bSwing, &flam, &lDrag, &snap, &snapGrid;
        std::array<SlotParams, frond::kSlots> slots;
        drumio::Params io;  // mode, clock, BPM, clock units, notes (drumio/Params.h)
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
        int voices = 0;
        drumio::Clock clock = drumio::Clock::Own;  // the clock in use
        drumio::Mode mode = drumio::Mode::Both;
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
    void stop() { io_.stopNow(); }  // STOP (left arrow): stops dead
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
    void onMidiContinue(double ts) override;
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
    struct BlockHit {
        int offset;
        frond::HitKind kind;
        float velocity;
    };
    static constexpr int kMaxBlockHits = 1024;
    std::vector<BlockHit> hits_;

    // drumio: clock, transport, notes, trigger inputs; the gate as notes / the Gate input hold it
    drumio::DrumIO io_;
    bool gateHeld_ = false, gateAll_ = false;
    bool lastWantRun_ = false;  // housekeeping thread: the transport as last mirrored to RUN
    // trigger / CV outputs
    int trigK_ = 0, trigS_ = 0, trigF_ = 0, trigLength_ = 240;
    float activity_ = 0.0f, activityMul_ = 0.9999f;

    // the trigger parameters' last values, for their rising edges (any thread that sets them)
    std::atomic<float> lastSpawn_{ 0.0f }, lastKick_{ 0.0f }, lastSnare_{ 0.0f }, lastMutate_{ 0.0f },
        lastUndo_{ 0.0f };

    // to the UI / diagnostics
    std::atomic<bool> uiRunning_{ false }, uiWantRun_{ false }, uiFractalOn_{ true }, uiGate_{ false };
    std::atomic<bool> uiWaiting_{ false }, uiLocked_{ false };
    std::atomic<bool> noGl_{ false }, uiGpu_{ false };
    std::atomic<float> uiDrawMs_{ 0.0f }, uiRenderMs_{ 0.0f };
    std::atomic<uint32_t> uiFrames_{ 0 };
    std::atomic<double> uiPos_{ 0.0 };
    std::atomic<float> uiRotation_{ 0.0f }, uiSpeed_{ 1.0f }, uiBpm_{ 120.0f };
    std::atomic<int> uiVoices_{ 0 }, uiClock_{ 0 }, uiMode_{ 0 };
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
