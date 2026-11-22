// Throwaway synthesized drum voices, one per box, so Kette makes sound before
// kits exist (kits arrive in milestone 6). Real-time safe, header-only.
//   box 1 kick, 2 snare, 3 closed hat, 4 open hat, 5-8 pitched blips
#pragma once

#include <array>
#include <cmath>
#include <cstdint>

#include "kette/Engine.h"

namespace kette {

class TestVoice {
public:
    void setSampleRate(float sr) { sr_ = sr; }

    void trigger(int box, float velocity) {
        box_ = box;
        vel_ = velocity;
        age_ = 0;
    }

    bool active() const { return age_ >= 0; }

    float tick() {
        if (age_ < 0) return 0.0f;
        const float t = float(age_++) / sr_;
        constexpr float twoPi = 6.28318530718f;
        float s;
        switch (box_) {
            case 0: {  // kick: sine with a falling pitch
                phase_ += (45.0f + 120.0f * std::exp(-t * 30.0f)) / sr_;
                s = std::sin(twoPi * phase_) * std::exp(-t * 6.0f);
                break;
            }
            case 1: s = (noise() * 0.7f + std::sin(twoPi * 190.0f * t) * 0.5f) * std::exp(-t * 18.0f); break;
            case 2: s = noise() * std::exp(-t * 60.0f) * 0.5f; break;
            case 3: s = noise() * std::exp(-t * 9.0f) * 0.4f; break;
            default: s = std::sin(twoPi * 300.0f * float(box_ - 2) * t) * std::exp(-t * 25.0f) * 0.5f;
        }
        if (t > 1.5f) {
            age_ = -1;
            phase_ = 0.0f;
        }
        return s * vel_;
    }

private:
    float noise() {
        noise_ ^= noise_ << 13;
        noise_ ^= noise_ >> 17;
        noise_ ^= noise_ << 5;
        return float(noise_ >> 8) * (2.0f / 16777216.0f) - 1.0f;
    }

    float sr_ = 48000.0f;
    int box_ = 0;
    float vel_ = 0.0f;
    int age_ = -1;  // samples since trigger, -1 = idle
    float phase_ = 0.0f;
    uint32_t noise_ = 22222;
};

class TestKit {
public:
    void setSampleRate(float sr) {
        for (auto& v : voices_) v.setSampleRate(sr);
    }
    void trigger(int box, float velocity) {
        if (box >= 0 && box < kBoxes) voices_[box].trigger(box, velocity);
    }
    float tick() {
        float sum = 0.0f;
        for (auto& v : voices_) sum += v.tick();
        return sum;
    }
    float tickBox(int box) { return voices_[size_t(box)].tick(); }
    bool active(int box) const { return voices_[size_t(box)].active(); }

private:
    std::array<TestVoice, kBoxes> voices_;
};

}  // namespace kette
