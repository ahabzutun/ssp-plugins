#include "tmpl/Engine.h"

#include <algorithm>
#include <cmath>

namespace tmpl {

namespace {
constexpr float kTwoPi = 6.2831853f;
constexpr float kBaseHz = 220.0f;
constexpr int kScale[] = { 0, 3, 5, 7, 10, 12, 15 };  // minor pentatonic over two octaves
constexpr int kScaleSize = int(sizeof(kScale) / sizeof(kScale[0]));
}  // namespace

void Engine::prepare(float sampleRate) {
    sampleRate_ = sampleRate > 0.0f ? sampleRate : 48000.0f;
    stop();
    reseed(settings_.seed);
}

void Engine::set(const Settings& s) {
    settings_ = s;
    settings_.chance = std::clamp(s.chance, 0.0f, 1.0f);
    settings_.decay = std::clamp(s.decay, 0.01f, 10.0f);
    if (s.seed != seed_) reseed(s.seed);
}

void Engine::reseed(uint32_t seed) {
    seed_ = seed;
    kette::Rng rng;
    rng.seed(seed * 2654435761u + 1u);
    for (int k = 0; k < kSteps; ++k) {
        pattern_[size_t(k)] = rng.uniform();
        degree_[size_t(k)] = int(rng.uniform() * kScaleSize) % kScaleSize;
    }
}

void Engine::reset() { step_ = 0; }

void Engine::step() {
    const int k = step_;
    step_ = (step_ + 1) % kSteps;
    if (stepFires(k)) trigger(k % 4 == 0 ? 1.0f : 0.7f, float(kScale[degree_[size_t(k)]]));
}

void Engine::trigger(float velocity, float semitones) {
    // a free voice, else the oldest one
    Voice* v = &voices_[0];
    for (auto& cand : voices_) {
        if (!cand.on) { v = &cand; break; }
        if (cand.age < v->age) v = &cand;
    }
    const float hz = kBaseHz * std::exp2((settings_.pitch + semitones) / 12.0f);
    v->on = true;
    v->phase = 0.0f;
    v->inc = std::min(hz / sampleRate_, 0.45f);
    v->pos = 0.0;  // a sound plays at its own pitch for Pitch 0 + scale degree 0
    v->rate = sound_ ? double(sound_->sampleRate) / double(sampleRate_) * double(hz / kBaseHz) : 0.0;
    v->amp = std::clamp(velocity, 0.0f, 1.0f) * 0.5f;
    // -60 dB after `decay` seconds
    v->decayMul = std::pow(0.001f, 1.0f / (settings_.decay * sampleRate_));
    v->age = ++age_;
    ++hits_;
}

void Engine::stop() {
    for (auto& v : voices_) v.on = false;
}

void Engine::setSound(const Sound* sound) {
    stop();  // voices hold positions into the old sound
    sound_ = sound && !sound->audio.empty() ? sound : nullptr;
}

void Engine::render(float* l, float* r, int n) {
    std::fill(l, l + n, 0.0f);
    for (auto& v : voices_) {
        if (!v.on) continue;
        if (sound_) {
            const float* a = sound_->audio.data();
            const double last = double(sound_->audio.size() - 1);
            for (int i = 0; i < n && v.pos < last; ++i) {
                const size_t k = size_t(v.pos);
                const float f = float(v.pos - double(k));
                l[i] += v.amp * 2.0f * (a[k] + (a[k + 1] - a[k]) * f);  // amp is 0.5 at full velocity
                v.pos += v.rate;
                v.amp *= v.decayMul;
            }
            if (v.pos >= last) v.on = false;
        } else {
            for (int i = 0; i < n; ++i) {
                l[i] += v.amp * std::sin(kTwoPi * v.phase);
                v.phase += v.inc;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                v.amp *= v.decayMul;
            }
        }
        if (v.amp < 1e-5f) v.on = false;
    }
    const float g = settings_.level;
    for (int i = 0; i < n; ++i) {
        l[i] *= g;
        r[i] = l[i];
    }
}

}  // namespace tmpl
