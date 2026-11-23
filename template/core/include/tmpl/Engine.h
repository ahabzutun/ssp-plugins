// Tmpl engine. Plain C++17: no JUCE, no SSP code, so the same engine runs on the SSP, in the
// desktop tests and in the offline renderer.
//
// The template's example: a seeded 16-step pattern of decaying sine "pings". Each step of the
// pattern fires with the probability Chance; which steps fire and at what pitch comes from the
// seed, so the same seed and Chance always give the same pattern. Replace it with your own engine.
//
// Real-time rules (as in Surge and Hypha): no allocation, no locks, no I/O after construction.
// Everything a block needs is sized in the constructor / prepare().
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng, Surge's deterministic xorshift dice

namespace tmpl {

constexpr int kSteps = 16;   // steps per bar (16ths)
constexpr int kVoices = 4;   // voices are stolen oldest-first

struct Settings {
    float decay = 0.3f;    // seconds to -60 dB
    float pitch = 0.0f;    // semitones, added to every ping
    float chance = 0.5f;   // 0..1, probability that a step of the pattern fires
    float level = 1.0f;    // output gain
    uint32_t seed = 1;     // picks the pattern
};

class Engine {
public:
    void prepare(float sampleRate);
    void set(const Settings& s);  // once per block, audio thread; reseeds only when the seed changed

    void reset();              // pattern back to step 1
    void step();               // one 16th of the clock: plays the current step (if it fires), moves on
    void trigger(float velocity, float semitones = 0.0f);  // play now (button, gate, MIDI note)
    void stop();               // silence all voices now

    // Writes n samples (replaces what is in l / r).
    void render(float* l, float* r, int n);

    int currentStep() const { return step_; }
    bool stepFires(int k) const { return pattern_[size_t(k)] < settings_.chance; }
    uint32_t hits() const { return hits_; }  // counts every ping started (for trigger outputs, tests)

private:
    void reseed(uint32_t seed);

    struct Voice {
        bool on = false;
        float phase = 0.0f, inc = 0.0f;
        float amp = 0.0f, decayMul = 1.0f;
        uint32_t age = 0;
    };

    float sampleRate_ = 48000.0f;
    Settings settings_;
    uint32_t seed_ = 0;
    std::array<float, kSteps> pattern_{};  // per step: fires when below chance
    std::array<int, kSteps> degree_{};     // per step: scale degree
    std::array<Voice, kVoices> voices_{};
    int step_ = 0;
    uint32_t hits_ = 0, age_ = 0;
};

}  // namespace tmpl
