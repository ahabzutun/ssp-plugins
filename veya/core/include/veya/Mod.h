// Modulation for the plugin's MOD pages, worked once per audio block: one LFO (MOD 1) and a
// follower of the input level (MOD 2). Life lets the follower speed the LFO up (+) or slow it down
// (-): at +100 % a full-scale input plays it 16 times faster. Header-only, no allocation.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace veya {

enum LfoShape { kLfoSine, kLfoTriangle, kLfoSampleHold, kLfoPerlin, kLfoSteps, kLfoShapes };

class Modulators {
public:
    static constexpr int kSteps = 8;
    static constexpr float kMaxRate = 40.0f;  // Hz, after Life (a block is ~2.7 ms)

    void prepare(float sampleRate) {
        sr_ = sampleRate;
        reset();
    }
    void reset() {
        seed_ = 0x2545f491u;
        for (float& v : steps_) v = random();  // the 8-step pattern: fixed, so it repeats
        phase_ = 0.0;
        env_ = 0.0f;
        prev_ = 0.0f;
        next_ = random();
        held_ = random();
        lfo_ = 0.0f;
    }

    // n samples. peak: the input's largest magnitude over them (1 = 0 dBFS). rateHz: the LFO's
    // rate before Life; life -1 .. 1; followSec: the follower's fall time (it rises 10 times faster).
    void process(int n, float peak, float rateHz, LfoShape shape, float life, float followSec) {
        const float dt = float(n) / sr_;
        // follower: the level in dB, -60 .. 0 dBFS -> 0 .. 1
        const float lvl = peak > 0.001f ? std::clamp(1.0f + std::log10(peak) / 3.0f, 0.0f, 1.0f) : 0.0f;
        const float tau = std::max(0.001f, followSec) * (lvl > env_ ? 0.1f : 1.0f);
        env_ += (1.0f - std::exp(-dt / tau)) * (lvl - env_);
        // LFO
        rate_ = std::min(kMaxRate, std::max(0.0f, rateHz) * std::exp2(4.0f * std::clamp(life, -1.0f, 1.0f) * env_));
        phase_ += double(rate_ * dt);
        while (phase_ >= 1.0) {  // a new cycle: new random values
            phase_ -= 1.0;
            prev_ = next_;
            next_ = random();
            held_ = random();
        }
        const float ph = float(phase_);
        switch (shape) {
            case kLfoSine: lfo_ = std::sin(6.2831853f * ph); break;
            case kLfoTriangle: {
                float u = ph + 0.25f;
                if (u >= 1.0f) u -= 1.0f;
                lfo_ = 1.0f - 4.0f * std::fabs(u - 0.5f);
                break;
            }
            case kLfoSampleHold: lfo_ = held_; break;
            case kLfoPerlin: {  // smooth random: eases from one random value to the next each cycle
                const float s = ph * ph * (3.0f - 2.0f * ph);
                lfo_ = prev_ + s * (next_ - prev_);
                break;
            }
            default: lfo_ = steps_[std::min(kSteps - 1, int(ph * float(kSteps)))]; break;
        }
    }

    float lfo() const { return lfo_; }        // -1 .. 1
    float follower() const { return env_; }   // 0 .. 1 (-60 .. 0 dBFS)
    float rate() const { return rate_; }      // Hz, with Life
    float phase() const { return float(phase_); }

private:
    float random() {  // -1 .. 1
        seed_ = seed_ * 1664525u + 1013904223u;
        return float(seed_ >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }
    float sr_ = 48000.0f;
    uint32_t seed_ = 1;
    double phase_ = 0.0;
    float env_ = 0.0f, rate_ = 0.0f, lfo_ = 0.0f;
    float prev_ = 0.0f, next_ = 0.0f, held_ = 0.0f;
    float steps_[kSteps] = {};
};

}  // namespace veya
