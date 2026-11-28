// Frond engine: a fractal percussion machine. Plain C++17: no JUCE, no SSP code, so the same
// engine runs on the SSP, in the desktop tests and in the offline renderer.
//
// Two layers:
//   base     kick and snare, each a Euclidean pattern over 16 steps, thinned by chance and pushed
//            early/late by drift.
//   fractal  bursts. A burst has a root (a kick or snare hit by default, so bursts answer the base)
//            and a span of time. The span is split into 2, 3 or 5 parts, each part is kept by
//            chance (branch) and split again, down to `depth` levels. Every kept part is a hit;
//            deeper hits are quieter, higher, shorter and placed further out in the quad room.
//
// Time: the engine keeps two clocks. `time_` counts samples and never stops (scheduled events
// live on it); `pos_` is the musical position in 16th steps and only moves while running, at
// speed / samplesPerStep per sample. Base hits are planned one step ahead (drift can be early).
//
// Dice: every decision comes from kette::Rng seeded from (seed, bar, step, salt), so a bar plays
// the same way every time it comes round. Lock wraps the bar number, so the loop repeats exactly.
//
// Real-time rules (as in Surge and Hypha): no allocation, no locks, no I/O after construction.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng
#include "kette/Kit.h"     // kette::Sample (kit samples; milestone 5 loads them)

namespace frond {

constexpr int kStepsPerBar = 16;
constexpr int kSlots = 8;            // 0 kick, 1 snare, 2..7 fractal sources (kit slots 1..8)
constexpr int kFirstFractalSlot = 2;
constexpr int kFractalSlots = kSlots - kFirstFractalSlot;
constexpr int kFractalVoices = 16;   // stolen oldest-first
constexpr int kBaseVoices = 2;       // per drum, round robin, so a retrigger doesn't click
constexpr int kMaxBurstHits = 128;
constexpr int kMaxDepth = 6;
constexpr int kMaxEvents = 1024;     // scheduled hits not yet played
constexpr int kMaxHitLog = 512;      // hits started during one render() call
constexpr int kMaxPartials = 8;
constexpr float kMinVelocity = 0.05f;
constexpr int kMaxPatternLength = 32;

// Speed as the note value of one step (a 16th at x1): x1/4 .. x4, with dotted and triplet values.
constexpr int kSpeedCount = 10;
constexpr float kSpeeds[kSpeedCount] = { 0.25f, 1.0f / 3.0f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f };
constexpr const char* kSpeedNames[kSpeedCount] = { "1/4", "1/8.", "1/8", "1/16.", "1/8T", "1/16", "1/16T", "1/32", "1/32T", "1/64" };
constexpr int kSpeedNormal = 5;

// Output buffers render() writes (OUT_COUNT of them).
enum Out {
    OUT_MIX_FL, OUT_MIX_FR, OUT_MIX_RL, OUT_MIX_RR,  // stereo mode: L in FL, R in FR, rears silent
    OUT_KICK, OUT_SNARE,                             // dry, mono
    OUT_FRAC_FL, OUT_FRAC_FR, OUT_FRAC_RL, OUT_FRAC_RR,
    OUT_THROW_L, OUT_THROW_R,                        // fractal hits that rolled a throw, for a reverb / delay
    OUT_COUNT
};

enum Source : uint8_t { SRC_SAMPLE, SRC_KICK, SRC_SNARE, SRC_WEIER, SRC_CHAOS, SRC_CANTOR, SRC_FOLD, SRC_COUNT };
enum Spawn : uint8_t { SPAWN_KICK_SNARE, SPAWN_KICK, SPAWN_SNARE, SPAWN_GRID, SPAWN_GATE };
enum Split : uint8_t { SPLIT_2, SPLIT_3, SPLIT_5, SPLIT_MIXED };
enum VoiceMap : uint8_t { MAP_LEVEL, MAP_SCATTER, MAP_ONE };
enum GateMode : uint8_t { GATE_HOLD, GATE_TOGGLE, GATE_SPAWN, GATE_DUCK };
enum Quantise : uint8_t { Q_OFF, Q_BEAT, Q_BAR };
enum RootAngle : uint8_t { ROOT_FRONT_BACK, ROOT_RANDOM };
enum HitKind : uint8_t { HIT_KICK, HIT_SNARE, HIT_FRACTAL };

const char* sourceName(Source s);

struct Drum {
    int hits = 4;          // 0..16 Euclidean hits per bar
    int rotate = 0;        // 0..15
    float chance = 0.7f;   // 0..1 per hit
    bool anchor = true;    // kick: step 1, snare: steps 5 and 13 always play
    float driftMs = 4.0f;  // 0..30, random early/late push
    float velRange = 0.2f; // 0..1, how far velocity may fall below full
    int length = 16;       // 1..kMaxPatternLength steps: the pattern's own cycle (polymeter)
};

struct Slot {
    Source source = SRC_WEIER;
    float pitch = 0.0f;   // semitones
    float decay = 0.1f;   // seconds to -60 dB
    float ctrl = 0.5f;    // 0..1, the synth's main control (see Engine.cpp, startVoice)
    float level = 0.7f;
};

struct Settings {
    bool pattern = true;        // the base layer and grid roots play (off: only what comes from outside)
    Drum kick{ 4, 0, 0.7f, true, 4.0f, 0.2f, 16 };
    Drum snare{ 2, 4, 0.85f, true, 6.0f, 0.25f, 16 };
    float baseSwing = 0.0f;     // 0..0.6 of a step: every second 16th of kick and snare comes late

    // bursts
    Spawn spawn = SPAWN_KICK_SNARE;
    float span = 4.0f;          // steps: 0.5 .. 32
    Split split = SPLIT_MIXED;
    int depth = 4;              // 1..kMaxDepth
    float branch = 0.6f;        // 0..1, chance a part is kept
    bool leavesOnly = false;    // only the deepest level sounds
    float decay = 0.75f;        // velocity × decay per level
    float ratio = 3.0f;         // semitones up per level
    float lean = 0.0f;          // -1..1: children squeezed toward the end (drag) .. start (rush)
    float jitterMs = 3.0f;      // 0..20, scaled with depth
    float swing = 0.0f;         // 0..0.75, delays every odd child
    float flamMs = 0.0f;        // -30..30: every burst hit earlier / later than its root
    float levelDragMs = 0.0f;   // -10..10 per level: deeper levels lay back (+) or push (-)
    float snap = 0.0f;          // 0..1: pull burst hits toward the snap grid (1 = quantised)
    float snapGrid = 0.5f;      // in steps: 0.5 = 1/32, 0.25 = 1/64, 2/3 = 1/16T, 1/3 = 1/32T
    VoiceMap voiceMap = MAP_LEVEL;
    int oneSlot = kFirstFractalSlot;
    float pitchSpread = 2.0f;   // ± semitones per hit
    float burstLevel = 0.8f;

    // per-hit effects on fractal hits: amount 0..1 and the chance that a hit gets it. Each hit
    // rolls its own amount (half to full) and, for the filter, its own type and cutoff.
    float crush = 0.5f, decimate = 0.4f, drive = 0.4f, filter = 0.6f;
    float crushChance = 0.25f, decimateChance = 0.15f, driveChance = 0.25f, filterChance = 0.5f;
    float depthLink = 0.5f;    // 0..1: 1 = level 1 gets little, the deepest level the full amount
    float throwChance = 0.1f;  // chance a fractal hit also goes to the throw send
    float baseDrive = 0.0f, baseCrush = 0.0f;  // on kick + snare in the mix (not their dry outputs)

    // room
    RootAngle rootAngle = ROOT_FRONT_BACK;
    float spread = 0.6f;        // 0..1: children fan out ±spread×90° at level 1, narrowing below
    float distance = 0.6f;      // -1..1: deeper levels move out to the walls (negative: inward)
    bool rotateSync = true;     // synced: one turn per rotateBars; free: rotateHz
    int rotateBars = 4;         // 1..16
    float rotateHz = 0.1f;
    float rotateOffset = 0.0f;  // 0..1 turn, added on top (CC 27: tilt)
    float baseSpread = 0.0f;    // 0..1: pushes the snare toward the back
    bool stereo = false;        // fold the room to L/R

    // play
    int speedStep = kSpeedNormal;  // index into kSpeeds
    float fine = 0.0f;          // -0.5..0.5
    bool speedFractalOnly = false;
    GateMode gateMode = GATE_TOGGLE;
    bool choke = false;         // closing the gate cuts sounding fractal hits
    Quantise quantise = Q_BEAT; // when a stop takes effect
    int lockBars = 0;           // 0 = off, else 1/2/4/8
    uint32_t seed = 1;          // fractal layer
    uint32_t baseSeed = 1;      // kick and snare
    float level = 0.8f;

    std::array<Slot, kSlots> slots{ {
        { SRC_KICK, 0.0f, 0.45f, 0.5f, 1.0f },
        { SRC_SNARE, 0.0f, 0.22f, 0.5f, 0.8f },
        { SRC_WEIER, 0.0f, 0.12f, 0.5f, 0.7f },
        { SRC_CHAOS, 0.0f, 0.08f, 0.6f, 0.5f },
        { SRC_CANTOR, 0.0f, 0.15f, 0.5f, 0.6f },
        { SRC_FOLD, 0.0f, 0.10f, 0.5f, 0.6f },
        { SRC_WEIER, 7.0f, 0.06f, 0.8f, 0.6f },
        { SRC_CHAOS, 12.0f, 0.05f, 0.9f, 0.4f },
    } };

    float speed() const;
};

// A hit that started during the last render() call.
struct Hit {
    int offset = 0;       // sample within that call
    HitKind kind = HIT_KICK;
    uint8_t slot = 0;
    uint8_t level = 0;    // burst level (1..depth), 0 for base hits
    float velocity = 0.0f;
    float angle = 0.0f;   // room angle in turns (0 = front, 0.25 = right), rotation included
    float dist = 0.0f;    // 0 = centre, 1 = wall
    // for drawing burst trees, in musical steps (position() units):
    double pos = 0.0;        // when it played
    double nodePos = 0.0;    // where its part of the tree starts (before swing / jitter)
    double parentPos = 0.0;  // where its parent part starts (level 1: the root)
    uint8_t fx = 0;          // FX_* bits it rolled
};

enum FxBit : uint8_t { FX_CRUSH = 1, FX_DECIMATE = 2, FX_DRIVE = 4, FX_FILTER = 8, FX_THROW = 16 };

class Engine {
public:
    Engine();
    void prepare(float sampleRate);
    void set(const Settings& s);          // once per block, audio thread
    void setSamplesPerStep(double n);     // the clock's 16th in samples, before speed
    void setSample(int slot, const kette::Sample* s);  // null = no sample (synth or silence)

    // External clock: call at the pulse (between render() calls). Tempo comes from
    // setSamplesPerStep (the plugin measures it); this keeps the phase: the musical position
    // follows clock position × speed, re-anchored whenever speed changes.
    void clockPulse(double stepsPerPulse);
    // Locked: the musical position never runs more than one pulse ahead of the clock, so Frond
    // halts when the clock stops, and RUN starts on the clock's next bar line (at once after
    // reset(): a MIDI start). Unlocked: pulses only pull the phase (or are not sent at all).
    void setLocked(bool locked);
    bool locked() const { return locked_; }
    bool waitingForBar() const { return pendingStart_; }

    void setRunning(bool run);  // start now; stop at the next beat/bar (Quantise)
    void stopNow();             // stop and silence everything
    void reset();               // back to bar 1, step 1
    void gate(bool high);
    void spawnNow(float velocity = 1.0f, float semis = 0.0f);  // a burst right now (gate, SPAWN button)
    // One slot on its own, in the middle of the room (kit browser, printing kits). fxKey 0 = dry,
    // else the slot's hit rolls effects from these dice. Plays even when the bursts are off.
    void audition(int slot, float velocity, uint32_t fxKey = 0);
    // Before the kit's samples go away: silences every voice playing a sample.
    void stopSampleVoices();
    void fireKick(float velocity, float semis = 0.0f);   // semis: from the slot's own pitch
    void fireSnare(float velocity, float semis = 0.0f);

    // Writes n samples into out[0..OUT_COUNT-1] (replaces what is there).
    void render(float* const* out, int n);

    bool running() const { return running_; }
    bool fractalOn() const { return fractalOn_; }
    double position() const { return pos_; }  // in steps
    double samplesPerStep() const { return samplesPerStep_; }
    double seconds() const { return time_ / double(sr_); }  // never stops
    int64_t bar() const { return pos_ >= 0 ? int64_t(pos_) / kStepsPerBar : 0; }
    float rotation() const { return rotation_; }  // turns
    const Hit* hits() const { return hitLog_.data(); }
    int hitCount() const { return hitCount_; }
    uint64_t totalHits(HitKind k) const { return totals_[k]; }
    int activeFractalVoices() const;
    int pendingEvents() const { return eventCount_; }
    int lastBurstSize() const { return lastBurstSize_; }

private:
    struct Event {
        double t = 0.0;  // in samples (time_)
        HitKind kind = HIT_KICK;
        uint8_t slot = 0, level = 0;
        float velocity = 0.0f, pitch = 0.0f, angle = 0.0f, dist = 0.0f, decayScale = 1.0f;
        uint32_t key = 0;  // base hits: dice key for the burst they may spawn; fractal hits: effects
        double nodeT = 0.0, parentT = 0.0;  // fractal hits: tree part starts, for drawing
        bool audition = false;
    };

    struct Voice {
        bool on = false;
        Source src = SRC_WEIER;
        float env = 0.0f, envMul = 1.0f, amp = 0.0f;
        float g[4] = { 0, 0, 0, 0 };
        uint32_t age = 0;
        kette::Rng noise;
        // sines as rotation oscillators: (c, s) turned by (cw, sw) each sample
        int np = 0;
        float c[kMaxPartials] = {}, s[kMaxPartials] = {}, cw[kMaxPartials] = {}, sw[kMaxPartials] = {},
              pa[kMaxPartials] = {};
        float phase = 0.0f, inc = 0.0f;      // kick sweep, chaos stepping
        float hz = 0.0f, sweep = 0.0f, penv = 0.0f, penvMul = 1.0f;
        float x = 0.5f, r = 3.9f, y = 0.0f, k = 0.5f;  // chaos map, noise filter
        float tone = 0.5f, toneEnv = 0.0f, toneMul = 1.0f, click = 0.0f;
        float fold = 1.0f;
        int depth = 3, n = 0, len = 1;      // cantor
        const kette::Sample* sample = nullptr;
        double spos = 0.0;
        float srate = 1.0f;
        // per-hit effects (0 = off): filter -> drive -> crush -> decimate, after the envelope
        bool fx = false, thr = false;
        float crushQ = 0.0f, decRatio = 0.0f, decPhase = 0.0f, decHeld = 0.0f;
        float driveG = 0.0f, driveNorm = 1.0f;
        int ftype = -1;  // 0 LP, 1 BP, 2 HP
        float fa1 = 0.0f, fa2 = 0.0f, fa3 = 0.0f, fk = 1.0f, ic1 = 0.0f, ic2 = 0.0f;
        float thrL = 0.0f, thrR = 0.0f;
    };

    void plan(int64_t step);
    void enterStep(int64_t step);
    void fire(const Event& e, int offset);
    void grow(double t, float angleTurns, float velocity, uint32_t key, float semis = 0.0f);
    void push(const Event& e);
    void popTop();
    void clearEvents(bool fractalOnly);
    void startVoice(Voice& v, int slot, float velocity, float pitch, float decayScale, uint32_t dice);
    uint8_t rollFx(Voice& v, uint32_t key, int level);
    double posAt(double t) const { return pos_ + (t - time_) / samplesPerBaseStep(); }
    void renderVoices(float* const* out, int offset, int n);
    void setGains(float* g, float angleTurns, float dist) const;
    Hit* logHit(int offset, HitKind kind, int slot, int level, float vel, float angle, float dist);
    double samplesPerBaseStep() const;
    double samplesPerBurstStep() const;
    uint32_t effectiveBar(int64_t step) const;
    void setFractalOn(bool on);

    float sr_ = 48000.0f;
    Settings s_;
    double samplesPerStep_ = 6000.0;  // 120 BPM at 48 kHz
    std::array<const kette::Sample*, kSlots> samples_{};

    bool running_ = false;
    double time_ = 0.0, pos_ = 0.0;
    int64_t nextStep_ = 0, stopAt_ = -1;
    uint32_t spawnCount_ = 0;
    bool gateHigh_ = false, fractalOn_ = true;
    float rotation_ = 0.0f, freeRot_ = 0.0f;
    double clockPos_ = 0.0, clockOffset_ = 0.0;  // last pulse's clock position (steps), anchor
    double pulseSteps_ = 1.0;                     // steps per pulse, from the last pulse
    bool clockStarted_ = false, locked_ = false, pendingStart_ = false;
    double speedBase_ = 1.0;                      // speed the anchor was taken at
    double lockLimit() const { return (clockPos_ + pulseSteps_) * speedBase_ + clockOffset_; }
    double snapTime(double t) const;
    void anchorClock();

    std::array<Event, kMaxEvents> events_{};  // binary min-heap on t
    int eventCount_ = 0;

    std::array<Voice, kFractalVoices> frac_{};
    std::array<Voice, kBaseVoices> kick_{}, snare_{};
    int nextKick_ = 0, nextSnare_ = 0;
    uint32_t age_ = 0;

    std::array<Hit, kMaxHitLog> hitLog_{};
    int hitCount_ = 0;
    uint64_t totals_[3] = { 0, 0, 0 };
    int lastBurstSize_ = 0;
    bool sounded_ = false;  // a voice rendered during this render() call
};

// Mixes integers into one well-spread 32-bit dice key.
uint32_t mixKey(uint32_t a, uint32_t b, uint32_t c = 0, uint32_t d = 0);

}  // namespace frond
