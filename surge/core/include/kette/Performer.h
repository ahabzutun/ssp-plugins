// Performer: the engine played as sound. Turns clock ticks into engine steps and hits into
// sound: roll gestures, swing, the audible side of pauses (cut, throw into reverb, tape stop,
// rush, half time), damage. Shared by the SSP plugin and the desktop renderer.
// Real-time safe after setSampleRate().
#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "kette/Engine.h"
#include "kette/Kit.h"

namespace kette {

// Stereo reverb (Freeverb: 8 combs and 4 allpasses per side) for sends and throws.
class ThrowReverb {
public:
    void setSampleRate(float sr);
    void process(float in, float size, float& outL, float& outR);
    void clear();

private:
    struct Comb {
        std::vector<float> buf;
        size_t pos = 0;
        float store = 0.0f;
    };
    struct Allpass {
        std::vector<float> buf;
        size_t pos = 0;
    };
    std::array<Comb, 16> combs_;        // 0-7 left, 8-15 right
    std::array<Allpass, 8> allpasses_;  // 0-3 left, 4-7 right
};

class Performer {
public:
    Engine engine;
    KitPlayer player;

    void setSampleRate(float sr);
    void reset();  // engine back to bar 1, scheduled hits and pause effects dropped

    // One 16th from the clock, at the sample where it happens (call before tick() for that sample).
    void clockTick();

    // A hit from outside (note, trigger input, fire button), played right now: the box and what
    // its delay-0 wires light; its delayed wires answer from the nearest step on (Engine::fireNow).
    // semis: the box's pitch for this hit (pitched notes).
    void fireNow(int box, float velocity, float semis = 0.0f);

    // Throw (dub style): every hit that starts while it is held goes to the reverb with its
    // whole tail; hits after letting go are dry again.
    void setThrow(bool held) { throwHeld_ = held; }

    struct Frame {
        float mix = 0.0f;                  // dry, after damage (no reverb in it)
        float send = 0.0f;                 // what goes into the reverb (for an external one)
        float wetL = 0.0f, wetR = 0.0f;    // the internal reverb
        std::array<float, kBoxes> box{};
        uint8_t fired = 0;                 // bit n: box n started a sound on this sample
        std::array<float, kBoxes> vel{};   // its velocity
    };
    // One sample of sound.
    void tick(Frame& f);

    double stepSamples() const { return stepSamples_; }
    int pauseShown() const;  // the pause that is audible now (for the UI), PAUSE_NONE = none

private:
    struct Pending {
        int at = 0;  // samples from now
        uint8_t box = 0;
        float velocity = 0.0f;
        int gate = 0;
        float semis = 0.0f;
    };
    static constexpr int kPending = 96;

    void engineStep();
    void schedule(int at, int box, float velocity, int gate, float semis = 0.0f);
    void applyBoxes();  // the boxes' tune, decay and level to the player

    float sr_ = 48000.0f;
    std::array<Pending, kPending> pending_{};
    int pendingCount_ = 0;
    double stepSamples_ = 48000.0 * 60.0 / 120.0 / 4.0;
    int sinceTick_ = 0;
    bool ticked_ = false;
    bool halfSkip_ = false;    // half time: every other clock tick is skipped
    int rushAt_ = -1;          // rush: the extra step this many samples from now
    // audible pause: what it is and how far along (in samples)
    int effect_ = PAUSE_NONE;
    int effectIn_ = 0;         // samples until it is heard (after the last hits before the pause)
    double effectLen_ = 1.0, effectPos_ = 0.0;
    float dry_ = 1.0f;         // follows its target quickly (no clicks)
    float send_ = 0.0f;
    bool throwHeld_ = false;
    std::array<bool, kBoxes> thrown_{};  // the box's sound now playing started during a throw
    ThrowReverb reverb_;
    Damage damage_;
};

}  // namespace kette
