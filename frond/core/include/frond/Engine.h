// Frond engine: a fractal percussion machine. Plain C++17: no JUCE, no SSP code, so the same
// engine runs on the SSP, in the desktop tests and in the offline renderer.
//
// Two layers:
//   base     kick and snare, each a Euclidean pattern over 16 steps (the theme), thinned by chance
//            and pushed early/late by drift. With Growth above 0 the bar grows instead: the theme
//            as a tree of cells that rewrites itself bar by bar (Grow.h).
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
// the same way every time it comes round. Lock loops the bar number over the last 1..8 bars
// (those you just heard), so the loop repeats exactly.
//
// Real-time rules (as in Surge and Hypha): no allocation, no locks, no I/O after construction.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng
#include "kette/Kit.h"     // kette::Sample (kit samples; milestone 5 loads them)
#include "frond/Grow.h"    // the grown rhythm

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
// How kick and snare are made: the grid (Euclidean theme, grown with Growth) or clusters
// (clumps of hits with silences between, no beat skeleton; the clock sets the average rate).
enum BaseForm : uint8_t { FORM_GRID, FORM_CLUSTERS, FORM_COUNT };
// What a burst is: the fractal tree, or one recognisable gesture. Mixed: each burst rolls one.
enum Shape : uint8_t { SHAPE_TREE, SHAPE_BOUNCE, SHAPE_STUTTER, SHAPE_SCATTER, SHAPE_RUSH, SHAPE_FALL, SHAPE_MIXED,
                       SHAPE_COUNT };
const char* formName(BaseForm f);
const char* shapeName(Shape s);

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
    // the slot's tone filter (on every hit it plays): cutoff 0..1 = 30 Hz .. 18 kHz (1 = open for
    // a low-pass), resonance 0..1, type 0 low-pass, 1 band-pass, 2 high-pass
    float cutoff = 1.0f, reso = 0.1f;
    int ftype = 0;
};

struct Settings {
    bool pattern = true;        // the base layer and grid roots play (off: only what comes from outside)
    Drum kick{ 4, 0, 0.7f, true, 4.0f, 0.2f, 16 };
    Drum snare{ 2, 4, 0.85f, true, 6.0f, 0.25f, 16 };
    float baseSwing = 0.0f;     // 0..0.6 of a step: every second 16th of kick and snare comes late
    // grown rhythm: the bar rewrites itself (Grow.h). growth 0 = the theme every bar.
    float growth = 0.0f;        // 0..8 rules per bar
    float gravity = 0.3f;       // 0..1: wanders far (memory 32 bars) .. stays home (1 bar)
    float offGrid = 0.3f;       // 0..1: odd splits (3, 5) and pushed hits
    float density = 0.5f;       // 0..1: grown bars thin out .. fill up
    BaseForm form = FORM_GRID;
    // clusters: how many hits a bar on average, how they clump, how many are kicks
    float clusterRate = 8.0f;   // 1..32 hits per bar
    float clump = 0.5f;         // 0..1: single scattered hits .. big tight clumps, long silences
    float kickShare = 0.5f;     // 0..1: all snares .. all kicks (a clump's first hit leans kick)

    // bursts
    Spawn spawn = SPAWN_KICK_SNARE;
    float span = 4.0f;          // steps: 0.5 .. 32
    Split split = SPLIT_MIXED;
    Shape shape = SHAPE_TREE;   // the tree, or a gesture per burst (see grow)
    // cascades: burst hits seed smaller bursts, paid from an energy pool that refills per bar
    float cascade = 0.0f;       // 0..1: chance (x the hit's velocity) a hit seeds a burst
    float energy = 0.5f;        // 0..1: the pool, 8 .. 128 hits
    float refill = 0.5f;        // 0..1 of the pool back per bar
    int generations = 3;        // 1..4: a lineage's bursts, the first included
    // inheritance: a branch passes its voice, pitch, effect colour (and a gesture its shape) on;
    // each child changes one of them with this chance. 1 = every tree hit rolls its own (as before).
    float mutation = 1.0f;
    // evolve: Frond changes by itself over minutes (0 = off). Drift: slow random walks around the
    // knobs (growth, bursts, cascade, effects, room); phrases: build, peak, breakdown and a fill.
    float evolve = 0.0f;        // 0..1: how far the walks go, and how much of Arc is heard
    float driftRate = 1.0f;     // 0.25..4: walk periods are 8..64 bars divided by this
    int phraseBars = 8;         // 4, 8, 16 or 32
    float arc = 0.5f;           // 0..1: how deep build, breakdown and fill go
    // dynamics (0 = as before)
    float accent = 0.0f;        // 0..1: kick and snare follow an accent motif (2 bars), quieter off-beats,
                                // a crescendo into a fill, softer breakdowns
    float ghosts = 0.0f;        // 0..1: soft snare notes on the off-16ths (grid and grown forms)
    float contour = 0.0f;       // 0..1: each burst a velocity shape (swell, fade, peak, last, wave)
    float velTone = 0.0f;       // 0..1: louder = brighter, longer, a touch higher; softer = darker, quieter
    // the kit as a whole
    float kitTune = 0.0f;       // -12..12 semitones on every slot
    float kitTone = 0.0f;       // -1..1: every slot's cutoff, +-3 octaves
    float kitDrift = 0.0f;      // 0..1: slots wander in pitch (+-3 st) and brightness (+-1.5 oct);
                                // lineages carry a tone that mutates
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
    uint8_t gen = 0;         // cascade generation: 0 = the first burst of a lineage
    // for drawing a lineage as one growing network: a hit's row counts on from the hit that
    // seeded its burst (a cascade grows on above it), and the row of the part it comes from
    uint8_t row = 0, parentRow = 0;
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
    // a fill right now (Fill input / note): the pool full, a bar of strong cascades, and a burst
    void fillNow(float velocity = 1.0f);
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
    // Evolve: where the phrase is, and the settings as evolved for the bar being planned.
    struct Phase {
        int64_t evoBar = 0;     // the evolve clock: stands still under Lock
        int phraseBar = 0;      // 0 .. phraseBars-1
        int phraseBars = 8;
        float intensity = 0.0f; // -1 (breakdown) .. 1 (peak, fill)
        bool breakdown = false, fill = false, kickOut = false;
    };
    const Phase& phase() const { return phase_; }
    const Settings& evolved() const { return s_; }
    int hitCount() const { return hitCount_; }
    uint64_t totalHits(HitKind k) const { return totals_[k]; }
    int activeFractalVoices() const;
    int pendingEvents() const { return eventCount_; }
    int lastBurstSize() const { return lastBurstSize_; }
    const GrownBar& grownBar() const { return grown_; }  // the last bar grown (tests, screen)

private:
    struct Event {
        double t = 0.0;  // in samples (time_)
        HitKind kind = HIT_KICK;
        uint8_t slot = 0, level = 0;
        float velocity = 0.0f, pitch = 0.0f, angle = 0.0f, dist = 0.0f, decayScale = 1.0f;
        uint32_t key = 0;  // base hits: dice key for the burst they may spawn; fractal hits: effects
        uint32_t fxKey = 0;  // gestures: one effect roll for all their hits (0 = use key)
        bool noBurst = false;  // base hits: grows no burst (the later hits of a cluster)
        uint8_t gen = 0;       // fractal hits: cascade generation
        uint8_t row = 0, parentRow = 0;  // fractal hits: for drawing (see Hit)
        float toneOct = 0.0f;  // fractal hits: the lineage's tone (octaves on the slot's cutoff)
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
        // the slot's tone filter (-1 = open), before the effects
        int ttype = -1;
        float ta1 = 0.0f, ta2 = 0.0f, ta3 = 0.0f, tk = 1.0f, tc1 = 0.0f, tc2 = 0.0f;
    };

    void plan(int64_t step);
    void enterStep(int64_t step);
    void fire(const Event& e, int offset);
    void grow(double t, float angleTurns, float velocity, uint32_t key, float semis = 0.0f);
    void push(const Event& e);
    void popTop();
    void clearEvents(bool fractalOnly);
    void startVoice(Voice& v, int slot, float velocity, float pitch, float decayScale, uint32_t dice, float toneOct = 0.0f);
    float accentFor(uint32_t eb, double posInBar, bool kick) const;  // floor dynamics, a multiplier
    float contourGain(uint32_t key, float f) const;                   // burst dynamics, f 0..1 along it
    uint8_t rollFx(Voice& v, uint32_t key, int level);
    double posAt(double t) const { return pos_ + (t - time_) / samplesPerBaseStep(); }
    void planGrown(int64_t step, uint32_t eb, double sps);
    void planClusters(int64_t step, uint32_t eb, double sps);
    // A burst to grow: where, how big, which generation, and what it inherited.
    struct Gene {
        uint8_t slot = kFirstFractalSlot;
        float pitch = 0.0f;  // semitones on top
        uint32_t fxKey = 0;
        Shape shape = SHAPE_TREE;
        float tone = 0.0f;  // octaves on the slot's cutoff
    };
    struct Burst {
        double t = 0.0;
        float angle = 0.0f, velocity = 1.0f, semis = 0.0f, span = 4.0f;  // span in steps
        uint32_t key = 0;
        int depth = 4, gen = 0;
        Gene gene;
        int row0 = 0;           // drawing: the seeding hit's row (0: the root on the base line)
        double rootNodeT = -1;  // drawing: the seeding hit's part (-1: the burst's own start)
    };
    void applyEvolve(int64_t evoBar);
    void barLine(int64_t bar);  // evolve and the pool, at every bar line of the transport
    void freeBarLine();         // the same while stopped (outside triggers only), a bar per bar of time
    double freeSamples_ = 0.0, fillUntil_ = -1.0;
    float walk(uint32_t target, int64_t evoBar) const;
    Settings base_;  // as set(); s_ is base_ evolved for the bar
    Phase phase_;
    int64_t evoClock_ = 0, evoPos_ = 0, lockEvoBase_ = 0, lastPlanBar_ = 0;
    void tree(const Burst& b);
    void gesture(const Burst& b);
    void cascadeFrom(const Burst& b, const Event& hit);
    Gene mutate(Gene g, kette::Rng& r) const;
    double poolCap() const { return 8.0 + 120.0 * double(s_.energy); }
    static constexpr int kCascadeQueue = 32;
    std::array<Burst, kCascadeQueue> cascadeQueue_{};
    int cascadeCount_ = 0;
    int lineageHits_ = 0;
    double pool_ = 64.0, savedPool_ = 0.0;
    bool poolSaved_ = false;
    void renderVoices(float* const* out, int offset, int n);
    void setGains(float* g, float angleTurns, float dist) const;
    Hit* logHit(int offset, HitKind kind, int slot, int level, float vel, float angle, float dist);
    double samplesPerBaseStep() const;
    double samplesPerBurstStep() const;
    uint32_t effectiveBar(int64_t step) const;
    int64_t lockStart_ = 0;  // the first bar of the locked loop
    int lastLock_ = 0;
    GrownBar grown_;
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
