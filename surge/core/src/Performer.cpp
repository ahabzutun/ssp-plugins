#include "kette/Performer.h"

#include <algorithm>
#include <cmath>

namespace kette {

// ---- reverb ----

void ThrowReverb::setSampleRate(float sr) {
    const float k = sr / 44100.0f;
    const int combLen[] = { 1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617 };
    const int apLen[] = { 556, 441, 341, 225 };
    constexpr int spread = 23;
    for (size_t i = 0; i < 16; ++i)
        combs_[i].buf.assign(size_t(float(combLen[i % 8] + (i >= 8 ? spread : 0)) * k) + 1, 0.0f);
    for (size_t i = 0; i < 8; ++i)
        allpasses_[i].buf.assign(size_t(float(apLen[i % 4] + (i >= 4 ? spread : 0)) * k) + 1, 0.0f);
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

void ThrowReverb::process(float in, float size, float& outL, float& outR) {
    outL = outR = 0.0f;
    if (combs_[0].buf.empty()) return;
    const float feedback = 0.70f + 0.28f * std::clamp(size, 0.0f, 1.0f);
    const float damp = 0.4f - 0.2f * std::clamp(size, 0.0f, 1.0f);
    const float x = in * 0.015f;  // Freeverb's fixed input gain
    float out[2] = { 0.0f, 0.0f };
    for (size_t i = 0; i < 16; ++i) {
        auto& c = combs_[i];
        const float y = c.buf[c.pos];
        c.store = y * (1.0f - damp) + c.store * damp;
        c.buf[c.pos] = x + c.store * feedback;
        if (++c.pos >= c.buf.size()) c.pos = 0;
        out[i >= 8] += y;
    }
    for (size_t i = 0; i < 8; ++i) {
        auto& a = allpasses_[i];
        float& o = out[i >= 4];
        const float b = a.buf[a.pos];
        a.buf[a.pos] = o + b * 0.5f;
        o = b - o;
        if (++a.pos >= a.buf.size()) a.pos = 0;
    }
    outL = out[0] * 3.0f;
    outR = out[1] * 3.0f;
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
    thrown_.fill(false);
    player.setRate(1.0);
}

int Performer::pauseShown() const {
    return effectIn_ <= 0 ? effect_ : PAUSE_NONE;
}

void Performer::schedule(int at, int box, float velocity, int gate, float semis) {
    if (pendingCount_ >= kPending || velocity <= 0.0f) return;
    pending_[size_t(pendingCount_++)] = Pending{ std::max(at, 0), uint8_t(box), velocity, gate, semis };
}

void Performer::applyBoxes() {
    const auto& gl = engine.globals;
    for (int b = 0; b < kBoxes; ++b) {
        const auto& s = gl.boxes[size_t(b)];
        player.setBox(b, s.tune, s.decay, s.level);
    }
}

void Performer::fireNow(int box, float velocity, float semis) {
    // closer to the coming step than to the last one: its delayed wires count from the coming one
    const bool next = ticked_ && double(sinceTick_) > 0.5 * stepSamples_;
    Hit hits[kBoxes];
    const int n = engine.fireNow(box, velocity, next, hits);
    applyBoxes();
    for (int i = 0; i < n; ++i) schedule(0, hits[i].box, hits[i].velocity, 0, i == 0 ? semis : 0.0f);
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
    applyBoxes();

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
            player.trigger(p.box, p.velocity, p.gate, p.semis);
            thrown_[p.box] = throwHeld_;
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
    const auto& gl = engine.globals;
    float send = 0.0f;
    for (int b = 0; b < kBoxes; ++b) {
        const float amount = thrown_[size_t(b)] ? 1.0f : std::max(gl.boxes[size_t(b)].send, send_);
        send += f.box[size_t(b)] * amount;
    }
    f.send = send;
    float l, r;
    reverb_.process(send, gl.verbSize, l, r);
    f.wetL = l * gl.verbLevel;
    f.wetR = r * gl.verbLevel;
    for (auto& b : f.box) b *= dry_;
    f.mix = damage_.process(sum * dry_, gl.damage);
}

}  // namespace kette
