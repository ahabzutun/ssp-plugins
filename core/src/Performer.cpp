#include "kette/Performer.h"

#include <algorithm>
#include <cmath>

namespace kette {

// ---- reverb ----

void ThrowReverb::setSampleRate(float sr) {
    const float k = sr / 44100.0f;
    const int combLen[] = { 1116, 1188, 1277, 1356 };
    const int apLen[] = { 556, 441 };
    for (size_t i = 0; i < combs_.size(); ++i) combs_[i].buf.assign(size_t(float(combLen[i]) * k) + 1, 0.0f);
    for (size_t i = 0; i < allpasses_.size(); ++i) allpasses_[i].buf.assign(size_t(float(apLen[i]) * k) + 1, 0.0f);
    clear();
}

void ThrowReverb::clear() {
    for (auto& c : combs_) {
        std::fill(c.buf.begin(), c.buf.end(), 0.0f);
        c.pos = 0;
        c.store = 0.0f;
    }
    for (auto& a : allpasses_) {
        std::fill(a.buf.begin(), a.buf.end(), 0.0f);
        a.pos = 0;
    }
}

float ThrowReverb::process(float in) {
    if (combs_[0].buf.empty()) return 0.0f;
    constexpr float feedback = 0.86f, damp = 0.25f;
    float out = 0.0f;
    for (auto& c : combs_) {
        const float y = c.buf[c.pos];
        c.store = y * (1.0f - damp) + c.store * damp;
        c.buf[c.pos] = in * 0.25f + c.store * feedback;
        if (++c.pos >= c.buf.size()) c.pos = 0;
        out += y;
    }
    for (auto& a : allpasses_) {
        const float b = a.buf[a.pos];
        a.buf[a.pos] = out + b * 0.5f;
        out = b - out;
        if (++a.pos >= a.buf.size()) a.pos = 0;
    }
    return out;
}

// ---- performer ----

void Performer::setSampleRate(float sr) {
    sr_ = sr;
    player.setSampleRate(sr);
    reverb_.setSampleRate(sr);
    stepSamples_ = double(sr) * 60.0 / 120.0 / 4.0;
}

void Performer::reset() {
    engine.reset();
    pendingCount_ = 0;
    halfSkip_ = false;
    rushAt_ = -1;
    effect_ = PAUSE_NONE;
    effectIn_ = 0;
    player.setRate(1.0);
}

int Performer::pauseShown() const {
    return effectIn_ <= 0 ? effect_ : PAUSE_NONE;
}

void Performer::schedule(int at, int box, float velocity, int gate) {
    if (pendingCount_ >= kPending || velocity <= 0.0f) return;
    pending_[size_t(pendingCount_++)] = Pending{ std::max(at, 0), uint8_t(box), velocity, gate };
}

void Performer::clockTick() {
    if (ticked_) stepSamples_ = std::clamp(double(sinceTick_), double(sr_) * 0.02, double(sr_) * 2.0);
    ticked_ = true;
    sinceTick_ = 0;
    if (engine.pauseKind() == PAUSE_HALF) {  // half time: only every other clock moves the engine
        halfSkip_ = !halfSkip_;
        if (halfSkip_) return;
    } else {
        halfSkip_ = false;
    }
    engineStep();
    if (engine.pauseKind() == PAUSE_RUSH) rushAt_ = int(stepSamples_ * 0.5);  // rush: a second step mid-tick
}

void Performer::engineStep() {
    const int stepIndex = engine.stepInBar();
    Hit hits[kBoxes];
    const int n = engine.step(hits);
    const StepEvents& ev = engine.events();
    const int paused = engine.paused();
    const double len = stepSamples_ * (paused == PAUSE_RUSH ? 0.5 : paused == PAUSE_HALF ? 2.0 : 1.0);

    const auto& gl = engine.globals;
    for (int b = 0; b < kBoxes; ++b) {
        const auto& s = gl.boxes[size_t(b)];
        player.setBox(b, s.tune, s.decay, s.level);
    }

    if (ev.returned && effect_ != PAUSE_NONE) {
        if (effect_ == PAUSE_STOP) player.setKit(player.kit());  // stopped tape: drop what was slowing down
        effect_ = PAUSE_NONE;
        player.setRate(1.0);
    }
    if (ev.pauseStarted != PAUSE_NONE) {
        effect_ = ev.pauseStarted;
        // a pause the dice started comes after this step's hits; one from outside covers this step too
        effectIn_ = paused == PAUSE_NONE ? int(len) : 0;
        const double per = ev.pauseStarted == PAUSE_RUSH ? 0.5 : ev.pauseStarted == PAUSE_HALF ? 2.0 : 1.0;
        effectLen_ = std::max(1.0, double(ev.pauseLength) * stepSamples_ * per);
        effectPos_ = 0.0;
    }

    const bool mute = paused == PAUSE_CUT || paused == PAUSE_THROW || paused == PAUSE_STOP;
    if (mute) return;
    const double swing = (stepIndex & 1) ? double(std::clamp(gl.swing, 0.0f, 0.5f)) * len : 0.0;
    for (int i = 0; i < n; ++i) {
        GestureHit g[8];
        const int k = gesture(hits[i].roll, g);
        for (int j = 0; j < k; ++j)
            schedule(int(swing + double(g[j].offset) * len), hits[i].box, hits[i].velocity * g[j].velocity,
                     g[j].gate > 0.0f ? std::max(1, int(double(g[j].gate) * len)) : 0);
    }
}

void Performer::tick(Frame& f) {
    ++sinceTick_;
    f.fired = 0;
    for (int i = 0; i < pendingCount_;) {
        Pending& p = pending_[size_t(i)];
        if (--p.at < 0) {
            player.trigger(p.box, p.velocity, p.gate);
            f.fired |= uint8_t(1u << p.box);
            f.vel[p.box] = p.velocity;
            p = pending_[size_t(--pendingCount_)];
        } else {
            ++i;
        }
    }
    if (rushAt_ >= 0 && --rushAt_ < 0) engineStep();

    // what the pause does to the sound
    float dryTarget = 1.0f, sendTarget = 0.0f;
    if (effect_ != PAUSE_NONE) {
        if (effectIn_ > 0) {
            --effectIn_;
        } else {
            effectPos_ += 1.0;
            switch (effect_) {
                case PAUSE_CUT: dryTarget = 0.0f; break;
                case PAUSE_THROW:
                    dryTarget = 0.0f;
                    sendTarget = 1.0f;
                    break;
                case PAUSE_STOP: {
                    const double r = std::max(0.0, 1.0 - effectPos_ / effectLen_);
                    player.setRate(r);
                    dryTarget = float(r);
                    break;
                }
                default:;
            }
        }
    }
    dry_ += (dryTarget - dry_) * 0.01f;
    send_ += (sendTarget - send_) * 0.01f;

    float sum = player.tick(f.box.data());
    const float wet = reverb_.process(sum * send_) * 0.7f;
    for (auto& b : f.box) b *= dry_;
    f.mix = damage_.process(sum * dry_ + wet, engine.globals.damage);
}

}  // namespace kette
