// Kette — chain-reaction drum engine.
// Plain C++17, no JUCE, no SSP code: the same engine runs on the SSP and on the desktop.
//
// Model (see the design spec):
//   8 boxes on a 16th-note step grid. A box fires from its seed pattern, from an
//   external trigger, or because a wire from another box passed its dice roll.
//   Every wire has a probability, a delay in steps and a velocity factor.
//
// Real-time rules: no allocation, no locks, no I/O after construction.
#pragma once

#include <array>
#include <cstdint>

namespace kette {

constexpr int kBoxes = 8;
constexpr int kSteps = 16;       // steps per bar (16ths)
constexpr int kMaxDelay = 7;     // wire delay range 0..7 steps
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
    std::array<uint16_t, kBoxes> seeds{};  // bit n = fires on step n
    std::array<std::array<Wire, kBoxes>, kBoxes> wires{};  // wires[from][to]
};

struct Globals {
    float density = 1.0f;   // 0..2, scales every wire probability
    float chaos = 0.0f;     // 0..1, per-bar random offset on wire probabilities + delay slips
    int lockBars = 0;       // 0 = off, else 1, 2, 4 or 8
    uint32_t masterSeed = 1;
};

struct Hit {
    uint8_t box;
    float velocity;
    uint8_t hops;  // 0 = seed or external, n = n wires deep
};

class Engine {
public:
    Engine() { reset(); }

    Graph graph;
    Globals globals;

    // Back to step 1 of bar 1, forget everything scheduled.
    void reset();

    // Fire a box from outside (trigger input, MIDI). Lands on the next step() call.
    void fire(int box, float velocity);

    // Advance one 16th step. Writes the hits fired on this step to out (room for kBoxes)
    // and returns how many there were. Each box fires at most once per step.
    int step(Hit* out);

    int stepInBar() const { return step_; }      // step about to be played, 0..15
    uint32_t bar() const { return bar_; }        // bars since reset
    uint32_t loopBar() const;                    // bar inside the lock loop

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

    void beginBar();
    static void keepLouder(Slot& s, float velocity, uint8_t hops);
};

uint32_t hashSeed(uint32_t masterSeed, uint32_t bar);

}  // namespace kette
