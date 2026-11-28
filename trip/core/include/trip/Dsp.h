// Small DSP pieces of Trip: grid morph weights, quad panning, the state-variable filter.
// Header-only and allocation-free; all of it runs on the audio thread.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>

namespace trip {

constexpr int kSlots = 16;  // a 4x4 grid: slot s sits at column s % 4, row s / 4
constexpr int kOuts = 4;    // FL, FR, RL, RR (outputs 1-4)
constexpr float kPi = 3.14159265358979f;

// ---------------------------------------------------------------- morph

// Equal-power gains of the 16 slots for a cursor at (x, y) in 0..1 over the grid.
// spread 0: the four slots around the cursor, bilinear (exactly one slot on a grid point).
// spread 1: a wide tent over the whole grid, every slot audible.
// present[s] false = an empty slot: it takes its share of the weight and stays silent, so a
// sparse pack has quiet corners instead of louder neighbours.
inline void morphGains(float x, float y, float spread, const std::array<bool, kSlots>& present,
                       std::array<float, kSlots>& g) {
    const float cx = std::clamp(x, 0.0f, 1.0f) * 3.0f, cy = std::clamp(y, 0.0f, 1.0f) * 3.0f;
    const float radius = 1.0f + 3.0f * std::clamp(spread, 0.0f, 1.0f);
    std::array<float, kSlots> w{};
    float sum = 0.0f;
    for (int s = 0; s < kSlots; ++s) {
        const float dx = std::fabs(float(s % 4) - cx) / radius, dy = std::fabs(float(s / 4) - cy) / radius;
        w[size_t(s)] = std::max(0.0f, 1.0f - dx) * std::max(0.0f, 1.0f - dy);
        sum += w[size_t(s)];
    }
    for (int s = 0; s < kSlots; ++s)
        g[size_t(s)] = sum > 0.0f && present[size_t(s)] ? std::sqrt(w[size_t(s)] / sum) : 0.0f;
}

// ---------------------------------------------------------------- room

// Gains of the four speakers for a point at angle (degrees, 0 = front, + = clockwise) and
// distance (0 = a point between the two nearest speakers, 1 = equally in all four).
// Speakers at -45 (FL), 45 (FR), -135 (RL), 135 (RR). Sum of squares is always 1.
inline std::array<float, kOuts> quadGains(float angleDeg, float distance) {
    float a = std::fmod(angleDeg + 45.0f, 360.0f);  // 0 = FL, 90 = FR, 180 = RR, 270 = RL
    if (a < 0.0f) a += 360.0f;
    const int sector = std::min(3, int(a / 90.0f));
    const float t = (a - 90.0f * float(sector)) / 90.0f * 0.5f * kPi;
    // speakers in clockwise order: FL, FR, RR, RL -> output index 0, 1, 3, 2
    static constexpr int order[4] = {0, 1, 3, 2};
    std::array<float, kOuts> p{};
    p[size_t(order[sector])] = std::cos(t);
    p[size_t(order[(sector + 1) % 4])] = std::sin(t);
    const float d = std::clamp(distance, 0.0f, 1.0f);
    for (auto& v : p) v = std::sqrt((1.0f - d) * v * v + d * 0.25f);
    return p;
}

// ---------------------------------------------------------------- filter

// Cytomic-style state-variable filter (trapezoidal), stable under fast modulation.
// mode 0..3 morphs LP -> BP -> HP -> notch.
class Svf {
public:
    void reset() { ic1_ = ic2_ = 0.0f; }
    // cutoff in Hz, res 0..1 (just short of self-oscillation)
    void setup(float cutoffHz, float res, float sampleRate) {
        const float fc = std::clamp(cutoffHz, 10.0f, 0.45f * sampleRate);
        g_ = std::tan(kPi * fc / sampleRate);
        k_ = 2.0f - 1.96f * std::clamp(res, 0.0f, 1.0f);
        a1_ = 1.0f / (1.0f + g_ * (g_ + k_));
        a2_ = g_ * a1_;
        a3_ = g_ * a2_;
    }
    // weights of LP, BP, HP for a mode (notch = LP + HP)
    static void modeWeights(float mode, float& lp, float& bp, float& hp) {
        const float m = std::clamp(mode, 0.0f, 3.0f);
        lp = bp = hp = 0.0f;
        if (m < 1.0f) {
            lp = 1.0f - m;
            bp = m;
        } else if (m < 2.0f) {
            bp = 2.0f - m;
            hp = m - 1.0f;
        } else {  // HP -> notch: add LP back
            hp = 1.0f;
            lp = m - 2.0f;
        }
    }
    float process(float v0, float wl, float wb, float wh) {
        const float v3 = v0 - ic2_;
        const float v1 = a1_ * ic1_ + a2_ * v3;
        const float v2 = ic2_ + a2_ * ic1_ + a3_ * v3;
        ic1_ = 2.0f * v1 - ic1_;
        ic2_ = 2.0f * v2 - ic2_;
        const float lp = v2, bp = v1 * k_, hp = v0 - k_ * v1 - v2;  // bp scaled to unity peak
        return wl * lp + wb * bp + wh * hp;
    }

private:
    float g_ = 0.1f, k_ = 2.0f, a1_ = 0.0f, a2_ = 0.0f, a3_ = 0.0f;
    float ic1_ = 0.0f, ic2_ = 0.0f;
};

}  // namespace trip
