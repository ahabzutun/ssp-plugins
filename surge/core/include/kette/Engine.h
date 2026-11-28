// Kette / Surge — chain-reaction drum engine.
// Plain C++17, no JUCE, no SSP code: the same engine runs on the SSP and on the desktop.
//
// Model (see the design spec):
//   8 boxes on a 16th-note step grid. A box fires from its start pattern, from an
//   external trigger, or because a wire from another box passed its dice roll.
//   Every wire has a probability, a delay in steps and a velocity factor.
//   A box either rolls every wire (split: one hit can become several chains) or picks
//   one of them (pick: the probability left over ends the chain there).
//   Hits can roll (flam, burst, ...): the engine rolls the dice, the player plays the gesture.
//   Pauses: now and then the beat falls away for a few steps (cut, hold, throw, tape stop,
//   rush, half time); the engine decides when and which, the player does what is audible.
//
// Real-time rules: no allocation, no locks, no I/O after construction.
#pragma once

#include <array>
#include <cstdint>

namespace kette {

constexpr int kBoxes = 8;
constexpr int kSteps = 16;       // steps per bar (16ths)
constexpr int kMaxDelay = 16;    // wire delay range 0..16 steps (a whole bar)
constexpr int kMaxHops = 16;     // a chain stops after this many wires
constexpr float kMinVelocity = 0.1f;  // quieter hits are dropped

// xorshift32: tiny, fast, fully deterministic across platforms.
class Rng {
public:
    void seed(uint32_t s) { state_ = s ? s : 0x9E3779B9u; }
    uint32_t next() {
        uint32_t x = state_;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        return state_ = x;
    }
    // uniform in [0, 1)
    float uniform() { return (next() >> 8) * (1.0f / 16777216.0f); }

private:
    uint32_t state_ = 0x9E3779B9u;
};

struct Wire {
    bool on = false;
    float prob = 0.0f;    // 0..1
    int delay = 1;        // 0..kMaxDelay steps; 0 = same step (layering)
    float velocity = 1.0f;  // 0.25..1, multiplies the source hit's velocity
};

struct Graph {
    std::array<uint16_t, kBoxes> seeds{};  // bit n = fires on step n ("pattern" start)
    std::array<std::array<Wire, kBoxes>, kBoxes> wires{};  // wires[from][to]
};

// How a box starts chains by itself.
enum Start : uint8_t { START_PATTERN, START_OFF, START_BAR, START_HALF, START_BEATS, START_OFFBEATS, START_THIRDS,
                       START_EIGHTHS, START_COUNT };
// What a rolled hit plays.
enum Roll : uint8_t { ROLL_NONE, ROLL_ROLL, ROLL_FLAM, ROLL_BURST, ROLL_ACCEL, ROLL_RIT, ROLL_STUT, ROLL_TRI, ROLL_COUNT };
// What a pause does.
enum PauseKind : int8_t { PAUSE_NONE = -1, PAUSE_CUT, PAUSE_HOLD, PAUSE_THROW, PAUSE_STOP, PAUSE_RUSH, PAUSE_HALF,
                          PAUSE_KINDS };
enum BoxMode : uint8_t { MODE_SPLIT, MODE_PICK };

const char* startName(int s);      // "pattern", "off", "bar", ...
const char* rollName(int r);       // "-", "roll", "flam", ... (index ROLL_ROLL.. names the gesture)
const char* pauseName(int k);      // "cut", "hold", ...
uint16_t startBits(int start, uint16_t pattern);  // the seed steps for a start setting

struct BoxSettings {
    uint8_t mode = MODE_SPLIT;
    uint8_t start = START_PATTERN;
    float rollChance = 0.0f;       // 0..1 per hit
    uint8_t rollType = ROLL_ROLL;  // ROLL_ROLL..ROLL_TRI
    // sound: used by the player, kept here so a pattern carries them
    float tune = 0.0f;   // semitones, -24..24
    float decay = 1.0f;  // 0.05..1: 1 = the whole sample, less fades it out sooner
    float level = 1.0f;  // 0..1
    float send = 0.0f;   // 0..1 into the reverb, all the time (throws send more)
};

struct Globals {
    float density = 1.0f;   // 0..2, scales every wire probability
    float chaos = 0.0f;     // 0..1, per-bar random offset on wire probabilities + delay slips
    int lockBars = 0;       // 0 = off, else 1, 2, 4 or 8
    uint32_t masterSeed = 1;

    int flood = 0;          // most pulses in flight at once (0 = no limit)
    int restart = 0;        // when the chain dies: 0 = nothing, n = fire the start box after n steps,
                            // -1 = after 1, 2, 3 or 5 steps (picked at random)
    int startBox = 0;       // 0..7, what restart fires

    float pauses = 0.0f;    // 0..1: how often the beat falls away (0.5 = one in 20 hits); above 0.7 longer too
    int pauseGap = 8;       // least steps between pauses
    int pauseMax = 8;       // longest pause in steps (lengths 2, 3, 4, 6, 8, 12, 16 up to this)
    std::array<float, PAUSE_KINDS> pauseMix{ 1.0f, 1.0f, 0.6f, 0.4f, 0.3f, 0.3f };  // weight per kind
    float returnChance = 0.0f;  // chance of a hard hit when the beat comes back
    uint8_t returnBoxes = 0b101;  // which boxes that hits (bit n = box n+1; default kick + snare)

    // for the player
    float swing = 0.0f;     // 0..0.5 of a step, on every second 16th
    float damage = 0.0f;    // 0..1: saturation, then bit-crush
    float bpm = 0.0f;       // internal tempo a pattern asks for, 0 = leave it as it is
    float verbSize = 0.6f;  // 0..1, internal reverb: room size (tail length)
    float verbLevel = 0.7f; // 0..1, internal reverb: how loud the wet signal comes back
    bool pattern = true;    // the start boxes and restarts light the chain (off: only outside hits do)

    std::array<BoxSettings, kBoxes> boxes{};
};

struct Hit {
    uint8_t box;
    float velocity;
    uint8_t hops;     // 0 = start pattern, external or restart; n = n wires deep
    uint8_t roll = ROLL_NONE;  // the gesture this hit plays, ROLL_NONE = one plain hit
};

// What happened on the last step besides the hits.
struct StepEvents {
    int8_t pauseStarted = PAUSE_NONE;  // a pause starts after this step (its hits are the last ones before it)
    int pauseLength = 0;               // in steps
    bool returned = false;             // a pause ended on this step
};

class Engine {
public:
    Engine() { reset(); }

    Graph graph;
    Globals globals;

    // Back to step 1 of bar 1, forget everything scheduled and any pause.
    void reset();

    // Fire a box from outside (trigger input, MIDI). Lands on the next step() call.
    void fire(int box, float velocity);

    // Fire a box from outside right now, between steps. Writes the hits that sound now to out (the
    // box itself and what its delay-0 wires light; room for kBoxes) and returns how many. Its
    // delayed wires count from the step it is closest to: the one just played, or (nextStep) the
    // one about to come. Uses its own dice: outside hits don't shift the pattern's.
    int fireNow(int box, float velocity, bool nextStep, Hit* out);

    // Start a pause on the next step (pause input), unless one is running.
    // kind PAUSE_NONE = pick one by the mix; steps 0 = pick a length.
    void pauseNow(int kind, int steps);

    // Advance one 16th step. Writes the hits fired on this step to out (room for kBoxes)
    // and returns how many there were. Each box fires at most once per step.
    // During a hold pause nothing moves: no hits, the step does not advance.
    int step(Hit* out);

    const StepEvents& events() const { return events_; }
    int paused() const { return paused_; }  // the pause the step just played is in (PAUSE_NONE = none)
    int pauseKind() const { return pauseLeft_ > 0 ? pauseKind_ : PAUSE_NONE; }  // the running pause
    int pauseLeft() const { return pauseLeft_; }

    int stepInBar() const { return step_; }      // step about to be played, 0..15
    uint32_t bar() const { return bar_; }        // bars since reset
    uint32_t loopBar() const;                    // bar inside the lock loop
    int inFlight() const;                        // pulses scheduled for later steps

    // Pick a new master seed (for the re-roll control). Deterministic from the old one.
    void reroll();

private:
    struct Slot {
        float velocity = 0.0f;
        uint8_t hops = 0;
    };
    // pending_[ring][box]: hits scheduled by earlier wires, indexed by (ringPos_ + delay)
    std::array<std::array<Slot, kBoxes>, kMaxDelay + 1> pending_{};
    std::array<float, kBoxes> external_{};
    std::array<std::array<float, kBoxes>, kBoxes> chaosOffset_{};
    int ringPos_ = 0;
    int step_ = 0;
    uint32_t bar_ = 0;
    Rng rng_;
    Rng pauseRng_;          // pauses and restarts: their own dice, so they don't shift the chain's
    Rng outsideRng_;        // hits fired from outside between steps (fireNow)
    int pauseKind_ = PAUSE_NONE;
    int pauseLeft_ = 0;
    int paused_ = PAUSE_NONE;
    bool lastPaused_ = false;  // the step before was paused
    int sincePause_ = 1 << 20;
    int restartWait_ = -1;  // steps until the start box is lit again, -1 = not waiting
    bool forced_ = false;   // pauseNow() waiting for the next step
    int forcedKind_ = PAUSE_NONE;
    int forcedSteps_ = 0;
    StepEvents events_;

    void beginBar();
    void startPause(int kind, int steps);
    int pickPauseKind();
    int pickPauseLength();
    static void keepLouder(Slot& s, float velocity, uint8_t hops);
};

uint32_t hashSeed(uint32_t masterSeed, uint32_t bar);

}  // namespace kette
