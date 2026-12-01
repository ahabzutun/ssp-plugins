#include "frond/Engine.h"

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define FROND_NEON 1
#endif

#include <algorithm>
#include <cmath>

namespace frond {

// the tone filter's cutoff: 0..1 is kCutoffOctaves octaves up from 30 Hz (to about 18 kHz)
constexpr float kCutoffOctaves = 9.2f;


namespace {
constexpr float kTwoPi = 6.2831853f;
constexpr float kHalfPi = 1.5707963f;
constexpr int kMaxNodes = 384;  // burst tree nodes (sounding or not)

float clampf(float v, float lo, float hi) { return std::min(hi, std::max(lo, v)); }
float semis(float st) { return std::exp2(st / 12.0f); }
float bi(kette::Rng& r) { return r.uniform() * 2.0f - 1.0f; }
float decayMul(float seconds, float sr) { return std::pow(0.001f, 1.0f / (std::max(seconds, 0.001f) * sr)); }

// triangle wavefolder: identity for |x| <= 1, folds back beyond
float foldTri(float x) {
    float t = x * 0.25f + 0.25f;
    t -= std::floor(t);
    return 1.0f - 4.0f * std::fabs(t - 0.5f);
}

void setOsc(float* c, float* s, float* cw, float* sw, int i, float hz, float sr) {
    const float w = kTwoPi * std::min(hz, 0.49f * sr) / sr;
    c[i] = 1.0f;
    s[i] = 0.0f;  // output is s: starts at zero, no click
    cw[i] = std::cos(w);
    sw[i] = std::sin(w);
}

inline void turn(float& c, float& s, float cw, float sw) {
    const float cn = c * cw - s * sw;
    s = c * sw + s * cw;
    c = cn;
}
}  // namespace

const char* sourceName(Source s) {
    switch (s) {
        case SRC_SAMPLE: return "Sample";
        case SRC_KICK: return "Kick";
        case SRC_SNARE: return "Snare";
        case SRC_WEIER: return "Weier";
        case SRC_CHAOS: return "Chaos";
        case SRC_CANTOR: return "Cantor";
        case SRC_FOLD: return "Fold";
        default: return "?";
    }
}

const char* formName(BaseForm f) { return f == FORM_CLUSTERS ? "clusters" : "grid"; }

const char* shapeName(Shape s) {
    static const char* names[SHAPE_COUNT] = { "tree", "bounce", "stutter", "scatter", "rush", "fall", "mixed" };
    return names[std::min(int(s), int(SHAPE_COUNT) - 1)];
}

uint32_t mixKey(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    uint32_t h = a * 0x9E3779B1u;
    for (uint32_t v : { b, c, d }) h ^= v + 0x85EBCA77u + (h << 6) + (h >> 2);
    h ^= h >> 16;
    h *= 0x85EBCA6Bu;
    h ^= h >> 13;
    h *= 0xC2B2AE35u;
    h ^= h >> 16;
    return h ? h : 0x2545F491u;
}

float Settings::speed() const {
    return kSpeeds[std::clamp(speedStep, 0, kSpeedCount - 1)] * (1.0f + clampf(fine, -0.5f, 0.5f));
}

Engine::Engine() { prepare(48000.0f); }

void Engine::prepare(float sampleRate) {
    sr_ = sampleRate > 0.0f ? sampleRate : 48000.0f;
    for (auto& v : frac_) v.on = false;
    for (auto& v : kick_) v.on = false;
    for (auto& v : snare_) v.on = false;
    eventCount_ = 0;
}

void Engine::set(const Settings& in) {
    const GateMode oldMode = s_.gateMode;
    s_ = in;
    for (Drum* d : { &s_.kick, &s_.snare }) {
        d->hits = std::clamp(d->hits, 0, kStepsPerBar);
        d->rotate = std::max(0, d->rotate);
        d->chance = clampf(d->chance, 0.0f, 1.0f);
        d->driftMs = clampf(d->driftMs, 0.0f, 30.0f);
        d->velRange = clampf(d->velRange, 0.0f, 1.0f);
        d->length = std::clamp(d->length, 1, kMaxPatternLength);
        d->hits = std::min(d->hits, d->length);
        d->rotate %= d->length;
    }
    s_.baseSwing = clampf(s_.baseSwing, 0.0f, 0.6f);
    s_.flamMs = clampf(s_.flamMs, -30.0f, 30.0f);
    s_.levelDragMs = clampf(s_.levelDragMs, -10.0f, 10.0f);
    s_.snap = clampf(s_.snap, 0.0f, 1.0f);
    s_.snapGrid = clampf(s_.snapGrid, 0.125f, 4.0f);
    s_.span = clampf(s_.span, 0.5f, 32.0f);
    s_.depth = std::clamp(s_.depth, 1, kMaxDepth);
    s_.branch = clampf(s_.branch, 0.0f, 1.0f);
    s_.decay = clampf(s_.decay, 0.3f, 1.0f);
    s_.ratio = clampf(s_.ratio, 0.0f, 12.0f);
    s_.lean = clampf(s_.lean, -1.0f, 1.0f);
    s_.jitterMs = clampf(s_.jitterMs, 0.0f, 20.0f);
    s_.swing = clampf(s_.swing, 0.0f, 0.75f);
    s_.oneSlot = std::clamp(s_.oneSlot, kFirstFractalSlot, kSlots - 1);
    s_.pitchSpread = clampf(s_.pitchSpread, 0.0f, 24.0f);
    s_.spread = clampf(s_.spread, 0.0f, 1.0f);
    s_.distance = clampf(s_.distance, -1.0f, 1.0f);
    s_.rotateBars = std::clamp(s_.rotateBars, 1, 16);
    s_.baseSpread = clampf(s_.baseSpread, 0.0f, 1.0f);
    for (float* f : { &s_.crush, &s_.decimate, &s_.drive, &s_.filter, &s_.crushChance, &s_.decimateChance,
                      &s_.driveChance, &s_.filterChance, &s_.depthLink, &s_.throwChance, &s_.baseDrive,
                      &s_.baseCrush })
        *f = clampf(*f, 0.0f, 1.0f);
    if (s_.lockBars < 0) s_.lockBars = 0;
    s_.growth = clampf(s_.growth, 0.0f, 8.0f);
    s_.gravity = clampf(s_.gravity, 0.0f, 1.0f);
    s_.offGrid = clampf(s_.offGrid, 0.0f, 1.0f);
    s_.density = clampf(s_.density, 0.0f, 1.0f);
    if (s_.form >= FORM_COUNT) s_.form = FORM_GRID;
    if (s_.shape >= SHAPE_COUNT) s_.shape = SHAPE_TREE;
    s_.clusterRate = clampf(s_.clusterRate, 1.0f, 32.0f);
    s_.clump = clampf(s_.clump, 0.0f, 1.0f);
    s_.kickShare = clampf(s_.kickShare, 0.0f, 1.0f);
    s_.cascade = clampf(s_.cascade, 0.0f, 1.0f);
    s_.energy = clampf(s_.energy, 0.0f, 1.0f);
    s_.refill = clampf(s_.refill, 0.0f, 1.0f);
    s_.generations = std::clamp(s_.generations, 1, 4);
    s_.mutation = clampf(s_.mutation, 0.0f, 1.0f);
    s_.evolve = clampf(s_.evolve, 0.0f, 1.0f);
    s_.driftRate = clampf(s_.driftRate, 0.25f, 4.0f);
    s_.phraseBars = s_.phraseBars <= 4 ? 4 : s_.phraseBars <= 8 ? 8 : s_.phraseBars <= 16 ? 16 : 32;
    s_.arc = clampf(s_.arc, 0.0f, 1.0f);
    for (float* f : { &s_.accent, &s_.ghosts, &s_.contour, &s_.velTone, &s_.kitDrift }) *f = clampf(*f, 0.0f, 1.0f);
    s_.kitTune = clampf(s_.kitTune, -12.0f, 12.0f);
    s_.kitTone = clampf(s_.kitTone, -1.0f, 1.0f);
    if (s_.lockBars != lastLock_) {  // the loop is the bars just heard, the one playing included
        lastLock_ = s_.lockBars;
        lockStart_ = std::max<int64_t>(0, bar() - s_.lockBars + 1);
        // the evolve clock of the loop's first bar: the bars just heard keep what they had
        lockEvoBase_ = std::max<int64_t>(0, evoPos_ - (lastPlanBar_ - lockStart_));
    }
    for (auto& sl : s_.slots) {
        sl.decay = clampf(sl.decay, 0.005f, 4.0f);
        sl.ctrl = clampf(sl.ctrl, 0.0f, 1.0f);
        sl.pitch = clampf(sl.pitch, -48.0f, 48.0f);
        sl.cutoff = clampf(sl.cutoff, 0.0f, 1.0f);
        sl.reso = clampf(sl.reso, 0.0f, 1.0f);
        sl.ftype = std::clamp(sl.ftype, 0, 2);
    }
    base_ = s_;
    applyEvolve(evoPos_);  // knob moves are heard at once, evolved around
    pool_ = std::min(pool_, poolCap());
    const double base = s_.speedFractalOnly ? 1.0 : double(s_.speed());
    if (base != speedBase_) {
        speedBase_ = base;
        anchorClock();
    }
    if (s_.gateMode != oldMode) {
        if (s_.gateMode == GATE_HOLD) setFractalOn(gateHigh_);
        else if (s_.gateMode != GATE_TOGGLE) setFractalOn(true);
    }
}

void Engine::setSamplesPerStep(double n) { samplesPerStep_ = std::max(n, 16.0); }

void Engine::setSample(int slot, const kette::Sample* s) {
    if (slot >= 0 && slot < kSlots) samples_[size_t(slot)] = s;
}

double Engine::samplesPerBaseStep() const {
    return samplesPerStep_ / (s_.speedFractalOnly ? 1.0 : double(s_.speed()));
}

double Engine::samplesPerBurstStep() const { return samplesPerStep_ / double(s_.speed()); }

uint32_t Engine::effectiveBar(int64_t step) const {
    const int64_t bar = step >= 0 ? step / kStepsPerBar : 0;
    if (s_.lockBars <= 0 || bar < lockStart_) return uint32_t(bar);
    return uint32_t(lockStart_ + (bar - lockStart_) % s_.lockBars);
}

// ---- external clock -----------------------------------------------------------------------

void Engine::anchorClock() { clockOffset_ = pos_ - clockPos_ * speedBase_; }

void Engine::setLocked(bool locked) {
    if (locked == locked_) return;
    locked_ = locked;
    const bool wasWaiting = pendingStart_;
    pendingStart_ = false;
    anchorClock();
    if (wasWaiting && !locked) setRunning(true);  // no clock to wait for any more: start now
}

// A pulse marks the clock position clockPos_ (the first one after reset() is 0).
void Engine::clockPulse(double stepsPerPulse) {
    pulseSteps_ = std::max(stepsPerPulse, 1e-3);
    clockPos_ = clockStarted_ ? clockPos_ + pulseSteps_ : 0.0;
    clockStarted_ = true;
    if (pendingStart_) {  // RUN waits for the clock's bar line
        const double inBar = std::fmod(clockPos_, double(kStepsPerBar));
        if (inBar < 1e-6 || kStepsPerBar - inBar < 1e-6) {
            pendingStart_ = false;
            running_ = true;
            pos_ = std::ceil(pos_ / kStepsPerBar - 1e-9) * kStepsPerBar;  // from a bar line
            anchorClock();
            nextStep_ = int64_t(std::llround(pos_));
            plan(nextStep_);
        }
        return;
    }
    if (!running_) {
        anchorClock();
        return;
    }
    const double err = clockPos_ * speedBase_ + clockOffset_ - pos_;
    if (locked_) {
        if (err > 0.0 && err < 2.0 * std::max(1.0, pulseSteps_ * speedBase_))
            pos_ += err;  // behind: catch up to the pulse (the steps in between play at once)
        else if (std::fabs(err) >= 2.0 * std::max(1.0, pulseSteps_ * speedBase_))
            anchorClock();  // a jump (tempo change, restarted clock): take it as it is
        // ahead: the limit holds the position until the pulse comes
    } else if (std::fabs(err) < 0.5) {
        pos_ += 0.5 * err;  // pull halfway each pulse: smooth with jittery MIDI clock
    } else {
        anchorClock();
    }
}

// ---- transport ----------------------------------------------------------------------------

void Engine::setRunning(bool run) {
    if (run) {
        stopAt_ = -1;
        if (!running_) {
            if (locked_ && !(clockStarted_ && clockPos_ == 0.0 && pos_ == 0.0)) {
                pendingStart_ = true;  // starts on the clock's next bar line
                return;
            }
            running_ = true;
            anchorClock();
            nextStep_ = int64_t(std::ceil(pos_ - 1e-9));
            plan(nextStep_);
        }
    } else if (pendingStart_) {
        pendingStart_ = false;
    } else if (running_) {
        if (s_.quantise == Q_OFF) {
            running_ = false;
            clearEvents(false);
        } else {
            const int64_t q = s_.quantise == Q_BEAT ? 4 : kStepsPerBar;
            stopAt_ = ((nextStep_ + q - 1) / q) * q;
        }
    }
}

void Engine::stopNow() {
    running_ = false;
    pendingStart_ = false;
    stopAt_ = -1;
    clearEvents(false);
    for (auto& v : frac_) v.on = false;
    for (auto& v : kick_) v.on = false;
    for (auto& v : snare_) v.on = false;
}

void Engine::reset() {
    pos_ = 0.0;
    nextStep_ = 0;
    freeRot_ = 0.0f;
    clockPos_ = 0.0;
    clockStarted_ = false;
    clockOffset_ = 0.0;
    lockStart_ = 0;  // bar 1 again: a lock loops from here
    evoClock_ = evoPos_ = lastPlanBar_ = 0;
    freeSamples_ = 0.0;
    fillUntil_ = -1.0;
    applyEvolve(0);
    pool_ = poolCap();
    poolSaved_ = false;
    clearEvents(false);
    if (running_) plan(0);
}

void Engine::gate(bool high) {
    if (high == gateHigh_) return;
    gateHigh_ = high;
    switch (s_.gateMode) {
        case GATE_HOLD: setFractalOn(high); break;
        case GATE_TOGGLE: if (high) setFractalOn(!fractalOn_); break;
        case GATE_SPAWN: if (high) spawnNow(); break;
        case GATE_DUCK: break;  // checked when base hits fire
    }
}

void Engine::setFractalOn(bool on) {
    if (on == fractalOn_) return;
    fractalOn_ = on;
    if (!on) {
        clearEvents(true);
        if (s_.choke) {
            const float m = decayMul(0.005f, sr_);
            for (auto& v : frac_) v.envMul = std::min(v.envMul, m);
        }
    }
}

void Engine::spawnNow(float velocity, float semis) {
    ++spawnCount_;
    const uint32_t key = mixKey(s_.seed, 0x5A17u, spawnCount_);
    kette::Rng r;
    r.seed(key);
    grow(time_, r.uniform(), clampf(velocity, 0.0f, 1.0f), key, semis);
}

void Engine::audition(int slot, float velocity, uint32_t fxKey) {
    Event e;
    e.t = time_;
    e.kind = HIT_FRACTAL;
    e.level = 1;
    e.slot = uint8_t(std::clamp(slot, 0, kSlots - 1));
    e.velocity = clampf(velocity, 0.0f, 1.0f);
    e.key = fxKey;
    e.audition = true;
    push(e);
}

void Engine::stopSampleVoices() {
    for (auto& v : frac_)
        if (v.src == SRC_SAMPLE) v.on = false;
    for (auto& v : kick_)
        if (v.src == SRC_SAMPLE) v.on = false;
    for (auto& v : snare_)
        if (v.src == SRC_SAMPLE) v.on = false;
}

void Engine::fireKick(float velocity, float semis) {
    Event e;
    e.t = time_;
    e.kind = HIT_KICK;
    e.slot = 0;
    e.velocity = clampf(velocity, 0.0f, 1.0f);
    e.pitch = semis;
    e.key = mixKey(s_.seed, 0xF1u, ++spawnCount_);
    push(e);
}

void Engine::fireSnare(float velocity, float semis) {
    Event e;
    e.t = time_;
    e.kind = HIT_SNARE;
    e.slot = 1;
    e.velocity = clampf(velocity, 0.0f, 1.0f);
    e.pitch = semis;
    e.key = mixKey(s_.seed, 0xF2u, ++spawnCount_);
    push(e);
}

// ---- base layer ---------------------------------------------------------------------------

void Engine::enterStep(int64_t step) {
    if (stopAt_ >= 0 && step >= stopAt_) {
        running_ = false;
        stopAt_ = -1;
        pos_ = double(step);  // segments end on whole samples: snap to the beat
        clearEvents(false);   // tails ring, nothing new starts
        return;
    }
    plan(step + 1);
}

void Engine::plan(int64_t step) {
    if (step % kStepsPerBar == 0) barLine(step / kStepsPerBar);
    if (!s_.pattern) return;  // Triggers mode: only what comes from outside plays
    const double sps = samplesPerBaseStep();
    const int sib = int(step % kStepsPerBar);
    const uint32_t eb = effectiveBar(step);
    // every second 16th comes late by baseSwing (kick, snare and grid roots)
    const double t0 = time_ + (double(step) - pos_) * sps + ((sib & 1) ? double(s_.baseSwing) * sps : 0.0);
    // the step as the lock sees it, so polymeter patterns repeat with a locked loop too
    const int64_t lockedStep = int64_t(eb) * kStepsPerBar + sib;
    if (s_.form == FORM_CLUSTERS) {
        planClusters(step, eb, sps);
    } else if (s_.growth > 0.0f) {
        planGrown(step, eb, sps);
    } else {

    for (int d = 0; d < 2; ++d) {
        const Drum& D = d == 0 ? s_.kick : s_.snare;
        if (D.hits <= 0) continue;
        const int L = D.length;
        const int at = int(lockedStep % L);  // where this drum's own cycle is
        const int i = (at - D.rotate % L + 2 * L) % L;
        const bool euclid = (i * D.hits) % L < D.hits;
        // kick: the cycle's first step; snare: its second and fourth quarter (steps 5 and 13 of 16)
        const bool anchorStep = d == 0 ? at == 0 : (L >= 4 && (at == L / 4 || at == 3 * L / 4));
        kette::Rng r;
        r.seed(mixKey(s_.baseSeed, eb, uint32_t(sib), uint32_t(d + 1)));
        const float roll = r.uniform();
        if (!((D.anchor && anchorStep) || (euclid && roll < D.chance))) continue;
        Event e;
        e.kind = d == 0 ? HIT_KICK : HIT_SNARE;
        e.slot = uint8_t(d);
        e.velocity = clampf((1.0f - D.velRange * r.uniform()) * accentFor(eb, double(sib), d == 0), 0.0f, 1.0f);
        const double drift = std::clamp(double(bi(r)) * D.driftMs * sr_ / 1000.0, -0.45 * sps, 0.45 * sps);
        e.t = t0 + drift;
        e.key = mixKey(s_.seed, eb, uint32_t(sib), uint32_t(d + 11));
        push(e);
    }
    }  // growth 0

    // ghost notes: soft snares on the off-16ths, more often next to a beat (not in clusters)
    if (s_.ghosts > 0.0f && s_.form != FORM_CLUSTERS && (sib & 1)) {
        kette::Rng r;
        r.seed(mixKey(s_.baseSeed, eb, uint32_t(sib), 0x6405u));
        const float near = (sib % 4 == 1 || sib % 4 == 3) ? 1.0f : 0.6f;
        if (r.uniform() < 0.45f * s_.ghosts * near) {
            Event e;
            e.kind = HIT_SNARE;
            e.slot = 1;
            e.velocity = (0.14f + 0.16f * r.uniform()) * (phase_.breakdown ? 0.7f : 1.0f);
            const double drift = std::clamp(double(bi(r)) * s_.snare.driftMs * sr_ / 1000.0, -0.3 * sps, 0.3 * sps);
            e.t = std::max(time_, t0 + drift);
            e.key = mixKey(s_.seed, eb, uint32_t(sib), 0x6406u);
            e.noBurst = true;  // a ghost is the floor's, it grows nothing
            push(e);
        }
    }

    if (s_.spawn == SPAWN_GRID) {
        auto gridRoot = [&](double t, uint32_t sub) {
            Event e;
            e.t = t;
            e.kind = HIT_FRACTAL;
            e.level = 0;  // a root: grows a burst when it fires
            e.velocity = 1.0f;
            e.key = mixKey(s_.seed, eb, sub, 77u);
            push(e);
        };
        if (s_.span < 1.0f) {
            gridRoot(t0, uint32_t(sib * 2));
            gridRoot(t0 + 0.5 * sps, uint32_t(sib * 2 + 1));
        } else if (std::fmod(float(sib), s_.span) < 1e-3f) {
            gridRoot(t0, uint32_t(sib * 2));
        }
    }
}

// The grown bar (Grow.h): the theme from the Euclidean controls, rewritten; then every cell that
// starts in this step plays, thinned by chance (anchors always), pushed by its shift and drift.
// The bar is grown again on every step: cheap (a few hundred small rules) and always up to date
// with the knobs.
void Engine::planGrown(int64_t step, uint32_t eb, double sps) {
    const int sib = int(step % kStepsPerBar);
    std::array<uint8_t, kGrowSteps> theme{}, anchors{};
    for (int st = 0; st < kGrowSteps; ++st) {
        const int64_t lockedStep = int64_t(eb) * kStepsPerBar + st;
        for (int d = 0; d < 2; ++d) {
            const Drum& D = d == 0 ? s_.kick : s_.snare;
            if (D.hits <= 0) continue;
            const int L = D.length;
            const int at = int(lockedStep % L);
            const int i = (at - D.rotate % L + 2 * L) % L;
            const uint8_t bit = d == 0 ? CELL_KICK : CELL_SNARE;
            if ((i * D.hits) % L < D.hits) theme[size_t(st)] |= bit;
            const bool anchorStep = d == 0 ? at == 0 : (L >= 4 && (at == L / 4 || at == 3 * L / 4));
            if (D.anchor && anchorStep) anchors[size_t(st)] |= bit;
        }
        theme[size_t(st)] |= anchors[size_t(st)];
    }
    GrowSettings g;
    g.growth = s_.growth;
    g.gravity = s_.gravity;
    g.offGrid = s_.offGrid;
    g.density = s_.density;
    grown_.grow(theme, anchors, g, s_.baseSeed, int64_t(eb));

    const double barStart = double(step - sib);  // in steps
    for (int li = 0; li < grown_.leafCount(); ++li) {
        const GrowLeaf& l = grown_.leaf(li);
        if (l.pos < double(sib) - 1e-9 || l.pos >= double(sib + 1) - 1e-9) continue;
        const uint32_t posKey = uint32_t(std::lround(l.pos * 960.0));
        const int onStep = std::fabs(l.pos - std::round(l.pos)) < 1e-6 ? int(std::lround(l.pos)) : -1;
        // a cell on an odd 16th swings like the theme's
        const double swing = (onStep >= 0 && (onStep & 1)) ? double(s_.baseSwing) : 0.0;
        // pushed at most 0.9 step either way (base hits are planned one step ahead)
        const double shift = std::clamp(l.shift, -0.9, 0.9);
        for (int k = 0; k < 3; ++k) {
            const uint8_t bit = uint8_t(1u << k);
            if (!(l.hits & bit)) continue;
            const bool kick = bit == CELL_KICK, ghost = bit == CELL_GHOST;
            const Drum& D = kick ? s_.kick : s_.snare;
            const bool anchored = onStep >= 0 && (anchors[size_t(onStep)] & bit) && l.depth <= 2;
            kette::Rng r;
            r.seed(mixKey(s_.baseSeed, eb, posKey, uint32_t(k + 21)));
            const float roll = r.uniform();
            if (!anchored && roll >= D.chance) continue;
            Event e;
            e.kind = kick ? HIT_KICK : HIT_SNARE;
            e.slot = uint8_t(kick ? 0 : 1);
            e.velocity = clampf((1.0f - D.velRange * r.uniform()) * (ghost ? 0.35f : 1.0f) * (l.depth >= 2 ? 0.85f : 1.0f)
                                    * accentFor(eb, l.pos + shift, kick), 0.0f, 1.0f);
            const double drift = std::clamp(double(bi(r)) * D.driftMs * sr_ / 1000.0, -0.45 * sps, 0.45 * sps);
            e.t = std::max(time_, time_ + (barStart + l.pos + shift + swing - pos_) * sps + drift);
            e.key = mixKey(s_.seed, eb, posKey, uint32_t(k + 31));
            push(e);
        }
    }
}

// Clusters: the bar as clumps of hits with silences between, no beat skeleton. A clump has 1..9
// hits close together (its first the loudest, leaning kick), then a silence; the mean silence is
// set so the bar gets about clusterRate hits. The first clump starts somewhere in the first
// silence, so bars don't all start on beat 1. A pure function of (seed, bar): Lock loops it.
// Off-grid 0 puts the hits on 32nds, 1 leaves them where they fall.
void Engine::planClusters(int64_t step, uint32_t eb, double sps) {
    const int sib = int(step % kStepsPerBar);
    kette::Rng r;
    r.seed(mixKey(s_.baseSeed, eb, 0xC1u, 0x05u));
    const double clump = double(s_.clump);
    const double meanSize = 1.0 + clump * 4.5;                          // hits per clump
    const double gap = 1.0 - 0.75 * clump;                              // steps between them
    const double perClump = 16.0 * meanSize / double(s_.clusterRate);  // steps a clump and its silence take
    const double meanSilence = std::max(0.5, perClump - (meanSize - 1.0) * gap);
    auto expo = [&](double mean) { return -mean * std::log(std::max(1e-6, double(r.uniform()))); };
    const double barStart = double(step - sib);
    double t = double(r.uniform()) * meanSilence;  // inside the first silence
    int clumpNo = 0;
    while (t < double(kStepsPerBar)) {
        // clump size: 1 + a geometric count with mean meanSize - 1
        int n = 1;
        while (n < 9 && r.uniform() < (meanSize - 1.0) / meanSize) ++n;
        const double g = gap * (0.75 + 0.5 * double(r.uniform()));
        for (int i = 0; i < n && t < double(kStepsPerBar); ++i) {
            const float kindRoll = r.uniform(), velRoll = r.uniform(), driftRoll = r.uniform();
            double pos = t;
            if (s_.offGrid < 1.0f) {  // toward the 32nd grid
                const double q = std::round(pos * 2.0) * 0.5;
                pos += (q - pos) * double(1.0f - s_.offGrid);
            }
            if (pos >= double(sib) - 1e-9 && pos < double(sib + 1) - 1e-9 && pos < double(kStepsPerBar)) {
                const bool kick = s_.kickShare > 0.0f && kindRoll < (i == 0 ? std::min(1.0f, s_.kickShare + 0.25f) : s_.kickShare * 0.8f);
                const Drum& D = kick ? s_.kick : s_.snare;
                Event e;
                e.kind = kick ? HIT_KICK : HIT_SNARE;
                e.slot = uint8_t(kick ? 0 : 1);
                // the clump's first hit leads, the rest fall away: a clump reads as one figure
                e.velocity = clampf((1.0f - D.velRange * velRoll) * std::pow(0.82f, float(i)) * (i > 0 && !kick ? 0.8f : 1.0f)
                                        * accentFor(eb, pos, kick), 0.0f, 1.0f);
                const double drift = std::clamp(double(driftRoll * 2.0f - 1.0f) * D.driftMs * sr_ / 1000.0, -0.45 * sps, 0.45 * sps);
                e.t = std::max(time_, time_ + (barStart + pos - pos_) * sps + drift);
                e.key = mixKey(s_.seed, eb, uint32_t(clumpNo * 16 + i), 0xC1u);
                e.noBurst = i > 0;  // a clump answers once, with its first hit
                push(e);
            }
            t += g;
        }
        t += expo(meanSilence);
        ++clumpNo;
    }
}

// ---- bursts -------------------------------------------------------------------------------

void Engine::barLine(int64_t bar) {
    // Evolve: the clock moves one bar per bar, except under Lock, where the loop's bars take
    // their own evolve bars again (and unlocking carries on from the last one)
    if (s_.lockBars > 0 && bar >= lockStart_) evoPos_ = lockEvoBase_ + (bar - lockStart_) % s_.lockBars;
    else evoPos_ = evoClock_;
    evoClock_ = evoPos_ + 1;
    lastPlanBar_ = bar;
    applyEvolve(evoPos_);
    // the cascade pool: under lock it is set back at every turn of the loop, so the loop
    // repeats exactly; otherwise it refills a share per bar
    if (s_.lockBars > 0 && bar >= lockStart_ && (bar - lockStart_) % s_.lockBars == 0) {
        if (!poolSaved_) {
            savedPool_ = pool_;
            poolSaved_ = true;
        } else {
            pool_ = savedPool_;
        }
    } else if (s_.lockBars == 0) {
        poolSaved_ = false;
    }
    pool_ = std::min(poolCap(), pool_ + double(s_.refill) * poolCap());
    if (phase_.fill) pool_ = poolCap();  // the phrase's last bar: everything may cascade
}

// Stopped, with only outside hits playing: the bars go on in time, so the pool refills and Evolve
// moves on (Lock holds it).
void Engine::freeBarLine() {
    if (s_.lockBars == 0) {
        evoPos_ = evoClock_;
        evoClock_ = evoPos_ + 1;
        applyEvolve(evoPos_);
    }
    pool_ = std::min(poolCap(), pool_ + double(s_.refill) * poolCap());
    if (phase_.fill) pool_ = poolCap();
}

void Engine::fillNow(float velocity) {
    pool_ = poolCap();
    fillUntil_ = time_ + samplesPerBaseStep() * double(kStepsPerBar);
    spawnNow(velocity);
}


// Floor dynamics: the bar's metre (beats loud, 8ths less, 16ths and off-grid hits soft), an accent
// motif rolled per two bars (one to three accented 16ths), a crescendo through a fill and softer
// breakdowns, mixed in by Accent. Kick and snare get the same motif, the kick less of it.
float Engine::accentFor(uint32_t eb, double posInBar, bool kick) const {
    if (s_.accent <= 0.0f) return 1.0f;
    const double p = std::clamp(posInBar, 0.0, double(kStepsPerBar) - 1e-6);
    const int st = int(std::lround(p)) % kStepsPerBar;
    const bool onGrid = std::fabs(p - std::round(p)) < 0.08;
    float m = !onGrid ? 0.45f : st == 0 ? 1.0f : st % 4 == 0 ? 0.8f : st % 2 == 0 ? 0.64f : 0.5f;
    kette::Rng r;
    r.seed(mixKey(s_.baseSeed, eb / 2u, 0xACCEu));
    const int accents = 1 + int(r.uniform() * 3.0f);
    for (int k = 0; k < accents; ++k)
        if (int(r.uniform() * float(kStepsPerBar)) == st && onGrid) m = 1.1f;
    if (phase_.fill) m *= 0.55f + 0.5f * float(p / double(kStepsPerBar));  // into the fill
    if (phase_.breakdown) m *= 0.75f;
    const float a = s_.accent * (kick ? 0.6f : 1.0f);
    return std::max(0.05f, 1.0f + (m - 1.0f) * a);
}

// Burst dynamics: each burst rolls a shape for its velocities, f = 0 at its start, 1 at its end;
// Contour mixes it in.
float Engine::contourGain(uint32_t key, float f) const {
    if (s_.contour <= 0.0f) return 1.0f;
    kette::Rng r;
    r.seed(key ^ 0xD7A11u);
    f = clampf(f, 0.0f, 1.0f);
    float g = 1.0f;
    switch (std::min(4, int(r.uniform() * 5.0f))) {
        case 0: g = 0.3f + 0.75f * f; break;                         // swell
        case 1: g = 1.05f - 0.7f * f; break;                         // fade away
        case 2: g = 0.4f + 0.7f * std::sin(3.14159265f * f); break;  // peak in the middle
        case 3: g = f > 0.8f ? 1.25f : 0.55f; break;                 // the last hit accented
        default: g = 0.7f + 0.35f * std::cos(12.566371f * f); break; // waves
    }
    return std::max(0.0f, 1.0f + (g - 1.0f) * s_.contour);
}

// A slow random walk, -1..1, for one target: smooth steps between random knots, one knot every
// 8..64 bars (its own period, divided by Drift rate). Worked out from the evolve bar alone, so
// Lock and the seed decide it; nothing is stored.
float Engine::walk(uint32_t target, int64_t evoBar) const {
    kette::Rng r;
    r.seed(mixKey(base_.seed, target, 0xD21F7u));
    const double period = (8.0 + 56.0 * double(r.uniform())) / double(base_.driftRate);
    const double x = double(evoBar) / period + 16.0 * double(r.uniform());
    const int64_t k = int64_t(std::floor(x));
    const float f = float(x - double(k));
    auto knot = [&](int64_t i) {
        kette::Rng n;
        n.seed(mixKey(base_.seed, target, uint32_t(i), 0x6B6E7Fu));
        return 2.0f * n.uniform() - 1.0f;
    };
    // Catmull-Rom through four knots: smooth, no corners at the knots
    const float p0 = knot(k - 1), p1 = knot(k), p2 = knot(k + 1), p3 = knot(k + 2);
    const float v = 0.5f * (2.0f * p1 + (p2 - p0) * f + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * f * f +
                            (3.0f * p1 - p0 - 3.0f * p2 + p3) * f * f * f);
    return clampf(v, -1.0f, 1.0f);
}

// The bar's settings: the knobs (base_), walked around by Drift and bent by the phrase's arc.
void Engine::applyEvolve(int64_t evoBar) {
    s_ = base_;
    // the kit: Tune and Tone on every slot; Kit drift walks each slot's pitch and brightness
    for (int i = 0; i < kSlots; ++i) {
        Slot& sl = s_.slots[size_t(i)];
        float semis = base_.kitTune, oct = 3.0f * base_.kitTone;
        if (base_.kitDrift > 0.0f) {
            semis += 3.0f * base_.kitDrift * walk(uint32_t(40 + 2 * i), evoBar);
            oct += 1.5f * base_.kitDrift * walk(uint32_t(41 + 2 * i), evoBar);
        }
        sl.pitch = clampf(sl.pitch + semis, -48.0f, 48.0f);
        sl.cutoff = clampf(sl.cutoff + oct / kCutoffOctaves, 0.0f, 1.0f);
    }
    const float ev = base_.evolve;
    if (ev <= 0.0f) {
        phase_ = Phase{};
        phase_.evoBar = evoBar;
        phase_.phraseBars = base_.phraseBars;
        return;
    }
    // drift: each walk goes up to Evolve x half its knob's range around the knob
    auto add = [&](float& v, uint32_t t, float range, float lo, float hi) { v = clampf(v + ev * range * walk(t, evoBar), lo, hi); };
    auto mul = [&](float& v, uint32_t t, float octaves, float lo, float hi) {
        v = clampf(v * std::exp2(ev * octaves * walk(t, evoBar)), lo, hi);
    };
    add(s_.growth, 1, 4.0f, 0.0f, 8.0f);
    add(s_.branch, 2, 0.5f, 0.0f, 1.0f);
    s_.depth = std::clamp(int(std::lround(float(s_.depth) + ev * 2.0f * walk(3, evoBar))), 1, kMaxDepth);
    mul(s_.span, 4, 1.5f, 0.5f, 32.0f);
    add(s_.cascade, 5, 0.5f, 0.0f, 1.0f);
    add(s_.crush, 6, 0.5f, 0.0f, 1.0f);
    add(s_.decimate, 7, 0.5f, 0.0f, 1.0f);
    add(s_.drive, 8, 0.5f, 0.0f, 1.0f);
    add(s_.filter, 9, 0.5f, 0.0f, 1.0f);
    add(s_.spread, 10, 0.5f, 0.0f, 1.0f);
    add(s_.density, 11, 0.3f, 0.0f, 1.0f);
    add(s_.offGrid, 12, 0.4f, 0.0f, 1.0f);
    mul(s_.clusterRate, 13, 1.0f, 1.0f, 32.0f);
    add(s_.clump, 14, 0.4f, 0.0f, 1.0f);

    // the phrase: its arc is rolled per phrase. Build up to the peak, ease off, maybe a breakdown,
    // and maybe a fill on the last bar.
    const int P = base_.phraseBars;
    const int64_t ph = evoBar / P;
    const int x = int(evoBar % P);
    kette::Rng r;
    r.seed(mixKey(base_.seed, uint32_t(ph), 0xA2C0u));
    const int peak = int(std::lround((0.4f + 0.25f * r.uniform()) * float(P - 1)));
    const bool hasBreak = r.uniform() < 0.75f;
    const int breakLen = std::max(1, int(std::lround(float(P) * (0.12f + 0.13f * r.uniform()))));
    const int breakStart = std::max(peak + 1, P - 1 - breakLen);
    const bool hasFill = r.uniform() < 0.85f;
    const bool kickOut = r.uniform() < 0.35f;
    const float A = base_.arc * std::min(1.0f, 4.0f * ev);
    Phase& q = phase_;
    q = Phase{};
    q.evoBar = evoBar;
    q.phraseBar = x;
    q.phraseBars = P;
    q.fill = hasFill && x == P - 1 && A > 0.0f;
    q.breakdown = hasBreak && !q.fill && x >= breakStart && x < P - 1 && A > 0.0f;
    if (q.fill) q.intensity = 1.0f;
    else if (q.breakdown) q.intensity = -1.0f;
    else if (x <= peak) q.intensity = peak > 0 ? -0.5f + 1.5f * float(x) / float(peak) : 1.0f;
    else q.intensity = 1.0f - 0.7f * float(x - peak) / float(std::max(1, P - 1 - peak));
    if (A <= 0.0f) return;
    const float I = q.intensity;
    s_.growth = clampf(s_.growth + 3.0f * A * I, 0.0f, 8.0f);
    s_.density = clampf(s_.density + 0.3f * A * I, 0.0f, 1.0f);
    s_.clusterRate = clampf(s_.clusterRate * std::exp2(0.8f * A * I), 1.0f, 32.0f);
    for (Drum* d : { &s_.kick, &s_.snare }) d->chance = clampf(d->chance * (1.0f + 0.3f * A * I), 0.0f, 1.0f);
    if (q.breakdown) {
        // kick and snare thin out (or the kick goes), bursts get long and sparse
        q.kickOut = kickOut && A >= 0.5f;
        s_.kick.chance *= 1.0f - 0.8f * A;
        s_.snare.chance *= 1.0f - 0.6f * A;
        if (q.kickOut) {
            s_.kick.chance = 0.0f;
            s_.kick.anchor = false;
            s_.kickShare = 0.0f;
        }
        s_.clusterRate = clampf(s_.clusterRate * (1.0f - 0.5f * A), 1.0f, 32.0f);
        s_.span = clampf(s_.span * (1.0f + 1.5f * A), 0.5f, 32.0f);
        s_.branch *= 1.0f - 0.5f * A;
    } else if (q.fill) {
        // the fill: a big cascade (plan() fills the pool)
        s_.cascade = std::max(s_.cascade, 0.4f + 0.6f * A);
        s_.generations = std::max(s_.generations, 3);
        s_.branch = clampf(s_.branch + 0.2f * A, 0.0f, 1.0f);
    } else {
        s_.branch = clampf(s_.branch + 0.15f * A * I, 0.0f, 1.0f);
    }
}

void Engine::grow(double t, float angleTurns, float velocity, uint32_t key, float semis) {
    Shape shape = s_.shape;
    if (shape == SHAPE_MIXED) {  // each burst rolls its own: the tree now and then, gestures mostly
        kette::Rng pick;
        pick.seed(key ^ 0x5A4Eu);
        static const Shape kMix[] = { SHAPE_TREE, SHAPE_BOUNCE, SHAPE_BOUNCE, SHAPE_STUTTER, SHAPE_SCATTER,
                                      SHAPE_SCATTER, SHAPE_RUSH, SHAPE_FALL };
        shape = kMix[std::min(7, int(pick.uniform() * 8.0f))];
    }
    // the lineage's first gene: its voice, its effect colour, its shape
    kette::Rng g;
    g.seed(key ^ 0x9E7Eu);
    Burst b;
    b.t = t;
    b.angle = angleTurns;
    b.velocity = velocity;
    b.semis = semis;
    b.span = s_.span;
    b.key = key;
    b.depth = s_.depth;
    b.gene.shape = shape;
    b.gene.slot = uint8_t(s_.voiceMap == MAP_ONE ? s_.oneSlot
                                                  : kFirstFractalSlot + std::min(kFractalSlots - 1, int(g.uniform() * kFractalSlots)));
    b.gene.fxKey = g.next() | 1u;
    b.gene.tone = s_.kitDrift > 0.0f ? (2.0f * g.uniform() - 1.0f) * s_.kitDrift : 0.0f;
    // the burst, then the bursts its hits seed (a queue, not recursion: the audio thread's stack)
    lineageHits_ = 0;
    cascadeCount_ = 0;
    int next = 0;
    cascadeQueue_[size_t(cascadeCount_++)] = b;
    while (next < cascadeCount_) {
        const Burst cur = cascadeQueue_[size_t(next++)];
        if (cur.gene.shape == SHAPE_TREE) tree(cur);
        else gesture(cur);
    }
}

// The bursts a hit may seed: with the chance Cascade x its velocity, if the lineage has
// generations left and the pool can pay for the child's hits. The child is one level shallower,
// shorter, quieter, starts on the hit and inherits the gene (Mutation: one trait changes).
void Engine::cascadeFrom(const Burst& b, const Event& hit) {
    const bool filling = hit.t < fillUntil_;  // fillNow(): strong cascades for a bar
    const float cascade = filling ? std::max(s_.cascade, 0.9f) : s_.cascade;
    const int generations = filling ? std::max(s_.generations, 3) : s_.generations;
    if (cascade <= 0.0f || b.gen + 1 >= generations || cascadeCount_ >= kCascadeQueue) return;
    kette::Rng c;
    c.seed(hit.key ^ 0xCA5C0DEu);
    if (c.uniform() >= cascade * hit.velocity) return;
    Burst ch;
    ch.t = hit.t;
    ch.angle = hit.angle;
    ch.velocity = hit.velocity * s_.decay;
    if (ch.velocity < 2.0f * kMinVelocity) return;
    ch.semis = b.semis;
    ch.span = b.span * (0.35f + 0.4f * c.uniform());
    ch.key = c.next();
    ch.depth = std::max(1, b.depth - 1);
    ch.gen = b.gen + 1;
    ch.row0 = hit.row;
    ch.rootNodeT = hit.nodeT;
    ch.gene = c.uniform() < s_.mutation ? mutate(b.gene, c) : b.gene;
    // what it will cost: a gesture's hit count, or a tree's likely size
    const double cost = ch.gene.shape == SHAPE_TREE ? std::min(32.0, std::pow(1.0 + 2.5 * double(s_.branch), double(ch.depth)))
                                                    : double(2 + 2 * ch.depth);
    if (pool_ < cost || lineageHits_ + int(cost) > kMaxBurstHits) return;
    pool_ -= cost;
    cascadeQueue_[size_t(cascadeCount_++)] = ch;
}

// One trait changes: the voice, the pitch (a Ratio step up or down), the effect colour, or (for a
// gesture, when shapes are mixed) the shape.
Engine::Gene Engine::mutate(Gene g, kette::Rng& r) const {
    // the traits: voice, pitch, effect colour, tone (with Kit drift), shape (mixed gestures)
    const bool tone = s_.kitDrift > 0.0f, shape = s_.shape == SHAPE_MIXED && g.shape != SHAPE_TREE;
    const int traits = 3 + (tone ? 1 : 0) + (shape ? 1 : 0);
    int pick = std::min(traits - 1, int(r.uniform() * float(traits)));
    if (pick == 3 && tone) {
        g.tone = clampf(g.tone + (r.uniform() < 0.5f ? -1.0f : 1.0f) * (0.4f + 0.8f * s_.kitDrift), -3.0f, 3.0f);
        return g;
    }
    if (pick >= 3) pick = 3;  // the shape
    switch (pick) {
        case 0:
            if (s_.voiceMap != MAP_ONE)
                g.slot = uint8_t(kFirstFractalSlot + (g.slot - kFirstFractalSlot + 1 + int(r.uniform() * (kFractalSlots - 1))) % kFractalSlots);
            break;
        case 1: g.pitch += (r.uniform() < 0.5f ? -1.0f : 1.0f) * std::max(1.0f, s_.ratio); break;
        case 2: g.fxKey = r.next() | 1u; break;
        default: {
            static const Shape kG[] = { SHAPE_BOUNCE, SHAPE_STUTTER, SHAPE_SCATTER, SHAPE_RUSH, SHAPE_FALL };
            g.shape = kG[std::min(4, int(r.uniform() * 5.0f))];
            break;
        }
    }
    return g;
}

// The fractal tree: the span split into 2, 3 or 5 parts, each kept by chance and split again.
void Engine::tree(const Burst& b) {
    const double t = b.t;
    const float angleTurns = b.angle, velocity = b.velocity, semis = b.semis;
    const uint32_t key = b.key;
    const bool inherit = s_.mutation < 1.0f;  // genes down the branches (else every hit its own)
    struct Node {
        double start, len;
        float vel, angle, fan;
        int level;
        Gene gene;
    };
    Node nodes[kMaxNodes];
    int head = 0, tail = 0, count = 0;
    kette::Rng r;
    r.seed(key ^ 0xA5A5A5A5u);

    const int depth = b.depth;
    const double stepS = samplesPerBurstStep();
    const float ex = std::exp2(s_.lean * 1.6f);  // > 1: parts squeezed toward the start (rush)
    const double jitter = s_.jitterMs * sr_ / 1000.0;
    nodes[tail++] = { t, double(b.span) * stepS, velocity, angleTurns, s_.spread * 0.25f, 0, b.gene };
    // pow() is slow on the SSP: the split points (c / parts)^ex for 2, 3 and 5 parts and the
    // decay per level, once per burst instead of once per hit (the same values)
    float split[6][6];
    for (int parts : { 2, 3, 5 })
        for (int c = 0; c <= parts; ++c) split[parts][c] = std::pow(float(c) / float(parts), ex);
    float levelDecay[kMaxDepth + 1];
    for (int l = 1; l <= kMaxDepth; ++l) levelDecay[l] = std::pow(0.85f, float(l - 1));

    while (head < tail && count < kMaxBurstHits) {
        const Node p = nodes[head++];
        if (p.level >= depth) continue;
        int parts = 2;
        switch (s_.split) {
            case SPLIT_2: parts = 2; break;
            case SPLIT_3: parts = 3; break;
            case SPLIT_5: parts = 5; break;
            case SPLIT_MIXED: parts = r.uniform() < 0.5f ? 2 : 3; break;
        }
        for (int c = 0; c < parts && count < kMaxBurstHits; ++c) {
            if (r.uniform() >= s_.branch) continue;
            Node ch;
            ch.level = p.level + 1;
            const float a0 = split[parts][c];
            const float a1 = split[parts][c + 1];
            ch.start = p.start + double(a0) * p.len;
            ch.len = double(a1 - a0) * p.len;
            ch.vel = p.vel * s_.decay * (1.0f - 0.15f * r.uniform());
            if (ch.vel < kMinVelocity) continue;
            const float off = (float(c) - 0.5f * float(parts - 1)) / (0.5f * float(parts - 1));
            ch.angle = p.angle + p.fan * off;
            ch.fan = p.fan * 0.55f;
            ch.gene = p.gene;
            if (inherit) {  // own dice, so the tree's shape stays the same whatever Mutation is
                kette::Rng m;
                m.seed(mixKey(key, uint32_t(tail), 0x6E6Eu));
                if (m.uniform() < s_.mutation) ch.gene = mutate(p.gene, m);
            }
            if (tail < kMaxNodes) nodes[tail++] = ch;

            if (s_.leavesOnly && ch.level < depth) continue;
            const float lv = float(ch.level) / float(depth);
            Event e;
            e.kind = HIT_FRACTAL;
            e.level = uint8_t(ch.level);
            e.velocity = clampf(ch.vel * contourGain(key, float((ch.start - t) / std::max(1.0, double(b.span) * stepS))), 0.0f, 1.0f);
            e.t = ch.start + ((c & 1) ? double(s_.swing) * 0.5 * ch.len : 0.0)
                  + double(bi(r)) * jitter * double(lv)
                  + double(s_.flamMs + s_.levelDragMs * float(ch.level)) * sr_ / 1000.0;
            e.t = snapTime(e.t);
            e.pitch = semis + s_.ratio * float(ch.level - 1) + bi(r) * s_.pitchSpread;
            e.angle = ch.angle;
            const float D = s_.distance;
            e.dist = D >= 0.0f ? (1.0f - D) * 0.5f + D * lv : (1.0f + D) * 0.5f - D * (1.0f - lv);
            e.decayScale = levelDecay[ch.level];
            e.key = r.next();  // the hit's own effect dice
            e.nodeT = ch.start;
            e.parentT = ch.level == 1 && b.rootNodeT >= 0.0 ? b.rootNodeT : p.start;
            e.row = uint8_t(std::min(255, b.row0 + ch.level));
            e.parentRow = uint8_t(std::min(255, b.row0 + ch.level - 1));
            switch (s_.voiceMap) {
                case MAP_LEVEL: e.slot = uint8_t(kFirstFractalSlot + (ch.level - 1) % kFractalSlots); break;
                case MAP_SCATTER:
                    e.slot = uint8_t(kFirstFractalSlot + int(r.uniform() * kFractalSlots) % kFractalSlots);
                    break;
                case MAP_ONE: e.slot = uint8_t(s_.oneSlot); break;
            }
            if (inherit) {
                e.slot = ch.gene.slot;
                e.fxKey = ch.gene.fxKey;
                e.pitch += ch.gene.pitch;
                e.toneOct = ch.gene.tone;
            } else {
                e.toneOct = b.gene.tone;
            }
            e.gen = uint8_t(b.gen);
            push(e);
            ++count;
            ++lineageHits_;
            cascadeFrom(b, e);
        }
    }
    lastBurstSize_ = count;
}

// A gesture: one recognisable figure, one voice and one effect colour for all its hits, at least
// 30 ms apart, so a burst is heard as a fragment and not as a smear.
//   bounce   a dropped ball: gaps shrink by a ratio, it falls quieter and rises a little in pitch
//   stutter  even repeats, short and alike
//   scatter  a few hits strewn over the span, each its own pitch and place
//   rush     gaps shrink in a line, louder and higher toward the end, moving across the room
//   fall     the other way: slowing, quieter, lower
// Depth sets how many hits, Branch thins them (the first always plays), Span the length, Decay the
// fall in velocity, Ratio the pitch step, Lean bends the bounce and the rush.
void Engine::gesture(const Burst& b) {
    const Shape shape = b.gene.shape;
    const double t = b.t;
    const float angleTurns = b.angle, velocity = b.velocity, semis = b.semis + b.gene.pitch;
    kette::Rng r;
    r.seed(b.key ^ 0x6E57u);
    const double span = double(b.span) * samplesPerBurstStep();
    const double minGap = 0.030 * double(sr_);
    int n = shape == SHAPE_SCATTER ? 2 + b.depth : shape == SHAPE_STUTTER ? 3 + b.depth : 2 + 2 * b.depth;
    n = std::max(2, std::min(n, int(span / minGap) + 1));
    const int slot = b.gene.slot;
    const uint32_t fxKey = b.gene.fxKey;
    double lastNodeT = t;
    uint8_t lastRow = uint8_t(std::min(255, b.row0));
    const double jitter = s_.jitterMs * sr_ / 1000.0;
    const float lean = s_.lean;

    // the times, as offsets from t
    double at[32];
    n = std::min(n, 32);
    switch (shape) {
        case SHAPE_BOUNCE: {
            const double q = std::clamp(0.68 + 0.2 * double(lean), 0.45, 0.9);  // each gap q times the last
            const double g0 = span * (1.0 - q) / (1.0 - std::pow(q, n - 1));
            double x = 0.0, g = g0;
            for (int i = 0; i < n; ++i) {
                at[i] = x;
                x += g;
                g *= q;
            }
            break;
        }
        case SHAPE_STUTTER:
            for (int i = 0; i < n; ++i) at[i] = span * double(i) / double(n);
            break;
        case SHAPE_SCATTER: {
            at[0] = 0.0;
            for (int i = 1; i < n; ++i) at[i] = span * double(r.uniform());
            std::sort(at, at + n);
            break;
        }
        case SHAPE_RUSH:
        case SHAPE_FALL: {
            // gaps in a line from wide to narrow (rush) or narrow to wide (fall); lean bends it
            const double bend = 1.0 + 1.5 * double(std::fabs(lean)) + 1.0;
            double w[32], sum = 0.0;
            for (int i = 0; i < n - 1; ++i) {
                const double x = double(i) / double(std::max(1, n - 2));
                w[i] = shape == SHAPE_RUSH ? std::pow(1.0 - 0.85 * x, bend) : std::pow(0.15 + 0.85 * x, bend);
                sum += w[i];
            }
            double x = 0.0;
            for (int i = 0; i < n; ++i) {
                at[i] = x;
                if (i < n - 1) x += span * w[i] / sum;
            }
            break;
        }
        default: return;
    }

    int count = 0;
    double last = -1e9;
    const float pitchStep = s_.ratio * 0.25f;
    for (int i = 0; i < n; ++i) {
        const float keep = r.uniform(), pj = bi(r), aj = r.uniform(), tj = bi(r);
        if (i > 0 && keep >= s_.branch) continue;
        double when = at[i] + double(tj) * jitter * 0.5;
        if (when - last < minGap) continue;  // never closer than 30 ms: heard, not smeared
        last = when;
        const float f = float(i) / float(std::max(1, n - 1));  // 0 at the start, 1 at the end
        Event e;
        e.kind = HIT_FRACTAL;
        e.level = uint8_t(1 + std::min(b.depth - 1, int(f * float(b.depth))));
        e.slot = uint8_t(slot);
        float vel = velocity, pitch = semis, angle = angleTurns;
        switch (shape) {
            case SHAPE_BOUNCE:
                vel *= std::pow(s_.decay, float(i) * 0.6f);
                pitch += pitchStep * float(i);
                break;
            case SHAPE_STUTTER:
                vel *= 0.9f - 0.1f * float(i % 2);
                break;
            case SHAPE_SCATTER:
                vel *= 0.55f + 0.45f * aj;
                pitch += pj * (s_.pitchSpread + 2.0f * s_.ratio);
                angle += (aj - 0.5f) * s_.spread;
                break;
            case SHAPE_RUSH:
                vel *= 0.45f + 0.55f * f;
                pitch += s_.ratio * 2.0f * f;
                angle += (f - 0.5f) * s_.spread * 0.5f;
                break;
            case SHAPE_FALL:
                vel *= std::pow(s_.decay, float(i) * 0.5f);
                pitch -= s_.ratio * 2.0f * f;
                angle -= (f - 0.5f) * s_.spread * 0.5f;
                break;
            default: break;
        }
        vel = clampf(vel * contourGain(b.key, f), 0.0f, 1.0f);
        if (vel < kMinVelocity) continue;
        e.velocity = vel;
        e.pitch = pitch + pj * s_.pitchSpread * 0.25f;
        e.angle = angle;
        const float D = s_.distance;
        e.dist = D >= 0.0f ? (1.0f - D) * 0.5f + D * f : (1.0f + D) * 0.5f - D * (1.0f - f);
        e.decayScale = shape == SHAPE_STUTTER ? 0.5f : 1.0f;
        e.t = snapTime(t + when + double(s_.flamMs + s_.levelDragMs * float(e.level)) * sr_ / 1000.0);
        e.key = r.next();
        e.fxKey = fxKey;
        e.toneOct = b.gene.tone;
        e.nodeT = t + when;
        e.parentT = i == 0 ? (b.rootNodeT >= 0.0 ? b.rootNodeT : t) : lastNodeT;
        e.row = uint8_t(std::min(255, b.row0 + int(e.level)));
        e.parentRow = uint8_t(i == 0 ? std::min(255, b.row0) : lastRow);
        lastNodeT = e.nodeT;  // a gesture is a chain: each hit grows from the one before
        lastRow = e.row;
        e.gen = uint8_t(b.gen);
        push(e);
        ++count;
        ++lineageHits_;
        cascadeFrom(b, e);
    }
    lastBurstSize_ = count;
}

// Pulls a time toward the snap grid (in musical steps, from bar 1); only while running.
double Engine::snapTime(double t) const {
    if (s_.snap <= 0.0f || !running_) return t;
    const double sps = samplesPerBaseStep();
    const double pos = pos_ + (t - time_) / sps;
    const double g = double(s_.snapGrid);
    double nearest = std::round(pos / g) * g;
    if (nearest < pos_ - 1e-9) nearest = std::ceil(pos_ / g - 1e-9) * g;  // passed already: the next one
    return t + double(s_.snap) * (nearest - pos) * sps;
}

// ---- event heap (min on t) ----------------------------------------------------------------

void Engine::push(const Event& e) {
    if (eventCount_ >= kMaxEvents) return;  // full: drop (never happens with the 128-hit cap)
    // sift up, moving parents down into the hole (a copy each, not a swap); the same heap
    int i = eventCount_++;
    while (i > 0) {
        const int p = (i - 1) / 2;
        if (events_[size_t(p)].t <= e.t) break;
        events_[size_t(i)] = events_[size_t(p)];
        i = p;
    }
    events_[size_t(i)] = e;
}

void Engine::popTop() {
    if (eventCount_ <= 0) return;
    // the last event sifts down from the top, children moving up into the hole; the same heap
    const Event x = events_[size_t(--eventCount_)];
    int i = 0;
    for (;;) {
        const int l = 2 * i + 1, r = l + 1;
        int m = -1;
        double mt = x.t;
        if (l < eventCount_ && events_[size_t(l)].t < mt) m = l, mt = events_[size_t(l)].t;
        if (r < eventCount_ && events_[size_t(r)].t < mt) m = r;
        if (m < 0) break;
        events_[size_t(i)] = events_[size_t(m)];
        i = m;
    }
    events_[size_t(i)] = x;
}

void Engine::clearEvents(bool fractalOnly) {
    if (!fractalOnly) {
        eventCount_ = 0;
        return;
    }
    // keep base hits (and roots, which belong to the base clock); rebuild the heap
    int n = 0;
    for (int i = 0; i < eventCount_; ++i) {
        const Event& e = events_[size_t(i)];
        if (e.kind != HIT_FRACTAL || e.level == 0 || e.audition) events_[size_t(n++)] = e;
    }
    eventCount_ = 0;
    for (int i = 0; i < n; ++i) {
        const Event e = events_[size_t(i)];
        push(e);
    }
}

// ---- firing -------------------------------------------------------------------------------

void Engine::fire(const Event& e, int offset) {
    if (e.kind == HIT_KICK || e.kind == HIT_SNARE) {
        const bool kick = e.kind == HIT_KICK;
        if (!(s_.gateMode == GATE_DUCK && gateHigh_)) {
            Voice& v = kick ? kick_[size_t(nextKick_)] : snare_[size_t(nextSnare_)];
            (kick ? nextKick_ : nextSnare_) = ((kick ? nextKick_ : nextSnare_) + 1) % kBaseVoices;
            startVoice(v, e.slot, e.velocity, e.pitch, 1.0f, e.key);
            if (Hit* h = logHit(offset, e.kind, e.slot, 0, e.velocity, 0.0f, 0.0f))
                h->pos = h->nodePos = h->parentPos = pos_;
        }
        const bool answers = s_.spawn == SPAWN_KICK_SNARE || (s_.spawn == SPAWN_KICK && kick)
                             || (s_.spawn == SPAWN_SNARE && !kick);
        if (answers && !e.noBurst) {
            float angle = kick ? 0.0f : 0.5f;
            if (s_.rootAngle == ROOT_RANDOM) {
                kette::Rng r;
                r.seed(e.key ^ 0x0A11u);
                angle = r.uniform();
            }
            grow(time_, angle, e.velocity, e.key);
        }
        return;
    }
    if (e.level == 0) {  // grid root
        kette::Rng r;
        r.seed(e.key ^ 0x0A11u);
        grow(time_, s_.rootAngle == ROOT_RANDOM ? r.uniform() : 0.0f, e.velocity, e.key);
        return;
    }
    if (!fractalOn_ && !e.audition) return;
    Voice* v = &frac_[0];
    for (auto& cand : frac_) {
        if (!cand.on) { v = &cand; break; }
        if (cand.age < v->age) v = &cand;
    }
    startVoice(*v, e.slot, e.velocity, e.pitch, e.decayScale, e.key, e.toneOct);
    float angle = e.angle + rotation_;
    angle -= std::floor(angle);
    setGains(v->g, angle, e.dist);
    uint8_t fx = 0;
    if (e.audition && e.key == 0) {
        v->fx = v->thr = false;
    } else {
        fx = rollFx(*v, e.fxKey ? e.fxKey : e.key, e.level);
    }
    if (Hit* h = logHit(offset, HIT_FRACTAL, e.slot, e.level, e.velocity, angle, e.dist)) {
        h->pos = pos_;
        h->nodePos = posAt(e.nodeT);
        h->parentPos = posAt(e.parentT);
        h->fx = fx;
        h->gen = e.gen;
        h->row = e.row;
        h->parentRow = e.parentRow;
    }
}

Hit* Engine::logHit(int offset, HitKind kind, int slot, int level, float vel, float angle, float dist) {
    ++totals_[kind];
    if (hitCount_ >= kMaxHitLog) return nullptr;
    Hit& h = hitLog_[size_t(hitCount_++)];
    h.offset = offset;
    h.kind = kind;
    h.slot = uint8_t(slot);
    h.level = uint8_t(level);
    h.velocity = vel;
    h.angle = angle;
    h.dist = dist;
    h.pos = h.nodePos = h.parentPos = 0.0;
    h.fx = 0;
    return &h;
}

// Equal-power quad panning: front/back and left/right as two crossfades. dist 0 = all four
// equally (centre), 1 = at the wall. Speakers FL FR RL RR; angle 0 = front, 0.25 = right.
void Engine::setGains(float* g, float angleTurns, float dist) const {
    const float a = kTwoPi * angleTurns;
    const float x = std::sin(a) * dist, y = std::cos(a) * dist;
    const float lr = (x + 1.0f) * 0.5f, fb = (y + 1.0f) * 0.5f;
    const float gl = std::cos(lr * kHalfPi), gr = std::sin(lr * kHalfPi);
    const float gf = std::sin(fb * kHalfPi), gb = std::cos(fb * kHalfPi);
    g[0] = gl * gf;
    g[1] = gr * gf;
    g[2] = gl * gb;
    g[3] = gr * gb;
}

// Each fractal hit rolls its effects from its own dice, always in the same order, so a locked
// bar sounds the same every time.
uint8_t Engine::rollFx(Voice& v, uint32_t key, int level) {
    kette::Rng r;
    r.seed(key ^ 0xF00DF00Du);
    const float lv = float(level) / float(s_.depth);
    const float scale = 1.0f - s_.depthLink + s_.depthLink * lv;
    auto roll = [&](float amount, float chance) {
        const float u = r.uniform(), size = r.uniform();
        return amount > 0.0f && u < chance ? amount * scale * (0.5f + 0.5f * size) : 0.0f;
    };
    const float crush = roll(s_.crush, s_.crushChance);
    const float dec = roll(s_.decimate, s_.decimateChance);
    const float drive = roll(s_.drive, s_.driveChance);
    const float filt = roll(s_.filter, s_.filterChance);
    const float ftype = r.uniform(), fcut = r.uniform();
    v.thr = r.uniform() < s_.throwChance;

    v.crushQ = crush > 0.0f ? std::exp2(15.0f - 14.0f * crush) : 0.0f;  // 16 bits .. 2 bits
    v.decRatio = dec > 0.0f ? std::exp2(-5.5f * dec) : 0.0f;            // down to ~1 kHz at 48 kHz
    v.decPhase = 1.0f;
    v.decHeld = 0.0f;
    v.driveG = drive > 0.0f ? 1.0f + 15.0f * drive : 0.0f;
    v.driveNorm = v.driveG > 0.0f ? (1.0f + v.driveG) / v.driveG : 1.0f;  // full scale stays full scale
    v.ftype = -1;
    if (filt > 0.0f) {  // TPT state-variable filter, coefficients once per hit
        v.ftype = std::min(2, int(ftype * 3.0f));
        const float fc = std::min(200.0f * std::exp2(fcut * 6.5f), 0.45f * sr_);
        const float g = std::tan(3.14159265f * fc / sr_);
        v.fk = 1.0f / (0.7f + 7.0f * filt);
        v.fa1 = 1.0f / (1.0f + g * (g + v.fk));
        v.fa2 = g * v.fa1;
        v.fa3 = g * v.fa2;
        v.ic1 = v.ic2 = 0.0f;
    }
    v.fx = v.crushQ > 0.0f || v.decRatio > 0.0f || v.driveG > 0.0f || v.ftype >= 0;
    constexpr float h = 0.70710678f;  // the throw is stereo: fold the hit's quad gains
    v.thrL = (v.g[0] + v.g[2]) * h;
    v.thrR = (v.g[1] + v.g[3]) * h;
    return uint8_t((v.crushQ > 0.0f ? FX_CRUSH : 0) | (v.decRatio > 0.0f ? FX_DECIMATE : 0)
                   | (v.driveG > 0.0f ? FX_DRIVE : 0) | (v.ftype >= 0 ? FX_FILTER : 0) | (v.thr ? FX_THROW : 0));
}

int Engine::activeFractalVoices() const {
    int n = 0;
    for (const auto& v : frac_) n += v.on ? 1 : 0;
    return n;
}

// ---- voices -------------------------------------------------------------------------------
//
// Slot ctrl per source:
//   Kick    pitch sweep depth          Snare   tone (0) .. noise (1)
//   Weier   roughness: partial ratio λ 1.5..3.5 and amplitude falloff
//   Chaos   logistic map r 3.56..4 (pitched tick .. noise)
//   Cantor  Cantor-set depth 1..5      Fold    fold amount

void Engine::startVoice(Voice& v, int slot, float velocity, float pitch, float decayScale, uint32_t dice,
                        float toneOct) {
    const Slot& sl = s_.slots[size_t(slot)];
    const kette::Sample* smp = samples_[size_t(slot)];
    Source src = sl.source;
    if (src == SRC_SAMPLE && (!smp || smp->empty()))
        src = slot == 0 ? SRC_KICK : slot == 1 ? SRC_SNARE : SRC_WEIER;
    // Vel tone: a harder hit is brighter, a bit longer and a touch higher, a soft one darker and
    // quieter (0: velocity is loudness only)
    const float vt = s_.velTone, dv = velocity - 0.75f;
    const float st = clampf(sl.pitch + pitch + vt * 1.5f * dv, -48.0f, 48.0f);
    const float dec = std::max(0.005f, sl.decay * decayScale * (1.0f + vt * 0.8f * dv));
    const float ctrl = sl.ctrl;

    // the slot's tone filter: its cutoff, the lineage's tone, and the velocity's brightness
    const float cutOct = sl.cutoff * kCutoffOctaves + toneOct + vt * 2.4f * dv;
    v.ttype = -1;
    if (sl.ftype != 0 || cutOct < kCutoffOctaves - 0.05f) {  // an open low-pass costs nothing
        v.ttype = sl.ftype;
        const float fc = std::min(30.0f * std::exp2(std::max(0.0f, cutOct)), 0.45f * sr_);
        const float g = std::tan(3.14159265f * fc / sr_);
        v.tk = 1.0f / (0.6f + 9.0f * sl.reso);
        v.ta1 = 1.0f / (1.0f + g * (g + v.tk));
        v.ta2 = g * v.ta1;
        v.ta3 = g * v.ta2;
        v.tc1 = v.tc2 = 0.0f;
    }

    v.on = true;
    v.src = src;
    v.age = ++age_;
    v.env = 1.0f;
    v.envMul = decayMul(dec, sr_);
    v.amp = (vt > 0.0f ? std::pow(std::max(velocity, 0.0f), 1.0f + 0.5f * vt) : velocity) * sl.level;
    v.noise.seed(mixKey(dice, 0xB0B0u));  // from the hit's dice: a locked bar repeats exactly
    v.np = 0;
    v.phase = 0.0f;

    switch (src) {
        case SRC_KICK:
            v.hz = 48.0f * semis(st);
            v.sweep = 1.0f + ctrl * 7.0f;
            v.penv = 1.0f;
            v.penvMul = decayMul(0.03f, sr_);
            v.click = 1.0f;
            v.toneMul = decayMul(0.002f, sr_);
            break;
        case SRC_SNARE:
            v.np = 2;
            setOsc(v.c, v.s, v.cw, v.sw, 0, 185.0f * semis(st), sr_);
            setOsc(v.c, v.s, v.cw, v.sw, 1, 330.0f * semis(st), sr_);
            v.toneEnv = 1.0f;
            v.toneMul = decayMul(dec * 0.5f, sr_);
            v.tone = 1.0f - ctrl;
            v.y = 0.0f;
            v.k = 0.15f;
            break;
        case SRC_WEIER: {
            const float f0 = 900.0f * semis(st);
            const float lambda = 1.5f + 2.0f * ctrl, a = 0.4f + 0.4f * ctrl;
            float f = f0, amp = 1.0f, sum = 0.0f;
            while (v.np < kMaxPartials && f < 0.45f * sr_) {
                setOsc(v.c, v.s, v.cw, v.sw, v.np, f, sr_);
                v.pa[v.np++] = amp;
                sum += amp;
                f *= lambda;
                amp *= a;
            }
            for (int i = 0; i < v.np; ++i) v.pa[i] /= std::max(sum, 1e-3f);
            while (v.np > 1 && v.pa[v.np - 1] < 0.02f) --v.np;  // inaudible partials cost as much as loud ones
            break;
        }
        case SRC_CHAOS:
            v.inc = std::min(1.0f, 3000.0f * semis(st) / sr_);
            v.r = 3.56f + 0.44f * ctrl;
            v.x = 0.2f + 0.6f * v.noise.uniform();
            break;
        case SRC_CANTOR:
            v.len = std::max(16, int(dec * sr_));
            v.depth = 1 + int(ctrl * 4.99f);
            v.n = 0;
            v.y = 0.0f;
            v.k = clampf(0.35f * semis(st), 0.02f, 1.0f);
            v.envMul = decayMul(dec * 1.5f, sr_);
            break;
        case SRC_FOLD:
            v.np = 1;
            setOsc(v.c, v.s, v.cw, v.sw, 0, 150.0f * semis(st), sr_);
            v.fold = 1.0f + ctrl * 6.0f;
            break;
        case SRC_SAMPLE:
            v.sample = smp;
            v.spos = 0.0;
            v.srate = smp->sampleRate / sr_ * semis(st);
            break;
        default: v.on = false; break;
    }
}

namespace {

inline float softClip(float x) { return x / (1.0f + std::fabs(x)); }

inline float crushTo(float x, float q) { return std::floor(x * q + 0.5f) / q; }

constexpr int kChunk = 256;  // voices render in chunks of this many samples

// One voice, n samples (n <= kChunk), into b, envelope applied. Each source has its own tight
// loop (no per-sample switch: that branching cost more than the maths on the SSP's ARM cores).
// Turns the voice off when it is done; the rest of b is then zero.
template <typename V>
void voiceBlock(V& v, float* __restrict b, int n, float sr) {
    int m = n;  // samples that carry sound
    bool envDone = false;
    switch (v.src) {
        case SRC_KICK: {
            const float inv = 1.0f / sr;
            for (int i = 0; i < n; ++i) {
                const float f = v.hz * (1.0f + v.sweep * v.penv);
                v.penv *= v.penvMul;
                v.phase += f * inv;
                if (v.phase >= 1.0f) v.phase -= 1.0f;
                b[i] = std::sin(kTwoPi * v.phase) + (v.noise.uniform() * 2.0f - 1.0f) * v.click * 0.4f;
                v.click *= v.toneMul;
            }
            break;
        }
        case SRC_SNARE: {
            float c0 = v.c[0], s0 = v.s[0], c1 = v.c[1], s1 = v.s[1], te = v.toneEnv, y = v.y;
            const float cw0 = v.cw[0], sw0 = v.sw[0], cw1 = v.cw[1], sw1 = v.sw[1];
            const float tm = v.toneMul, k = v.k, tone = v.tone, nmix = (1.0f - 0.5f * v.tone) * 0.8f;
            for (int i = 0; i < n; ++i) {
                const float t = (s0 * 0.6f + s1 * 0.4f) * te;
                turn(c0, s0, cw0, sw0);
                turn(c1, s1, cw1, sw1);
                te *= tm;
                const float nz = v.noise.uniform() * 2.0f - 1.0f;
                y += k * (nz - y);
                b[i] = tone * t + nmix * (nz - y);
            }
            v.c[0] = c0, v.s[0] = s0, v.c[1] = c1, v.s[1] = s1, v.toneEnv = te, v.y = y;
            break;
        }
        case SRC_WEIER: {
            // all 8 partials per sample (unused ones are silent): fixed-size loops the compiler turns
            // into two NEON vectors of 4
            float c[kMaxPartials], s[kMaxPartials], cw[kMaxPartials], sw[kMaxPartials], a[kMaxPartials];
            for (int p = 0; p < kMaxPartials; ++p) {
                const bool used = p < v.np;
                c[p] = used ? v.c[p] : 1.0f;
                s[p] = used ? v.s[p] : 0.0f;
                cw[p] = used ? v.cw[p] : 1.0f;
                sw[p] = used ? v.sw[p] : 0.0f;
                a[p] = used ? v.pa[p] : 0.0f;
            }
#if FROND_NEON
            // two vectors of 4 partials turned together; a voice with 4 or fewer uses one
            float32x4_t c0 = vld1q_f32(c), s0 = vld1q_f32(s), cw0 = vld1q_f32(cw), sw0 = vld1q_f32(sw), a0 = vld1q_f32(a);
            if (v.np <= 4) {
                for (int i = 0; i < n; ++i) {
                    const float32x4_t acc = vmulq_f32(a0, s0);
                    const float32x2_t h = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
                    b[i] = vget_lane_f32(vpadd_f32(h, h), 0);
                    const float32x4_t cn = vmlsq_f32(vmulq_f32(c0, cw0), s0, sw0);
                    s0 = vmlaq_f32(vmulq_f32(c0, sw0), s0, cw0);
                    c0 = cn;
                }
            } else {
                float32x4_t c1 = vld1q_f32(c + 4), s1 = vld1q_f32(s + 4), cw1 = vld1q_f32(cw + 4),
                            sw1 = vld1q_f32(sw + 4), a1 = vld1q_f32(a + 4);
                for (int i = 0; i < n; ++i) {
                    const float32x4_t acc = vmlaq_f32(vmulq_f32(a0, s0), a1, s1);
                    const float32x2_t h = vadd_f32(vget_low_f32(acc), vget_high_f32(acc));
                    b[i] = vget_lane_f32(vpadd_f32(h, h), 0);
                    const float32x4_t cn0 = vmlsq_f32(vmulq_f32(c0, cw0), s0, sw0);
                    s0 = vmlaq_f32(vmulq_f32(c0, sw0), s0, cw0);
                    c0 = cn0;
                    const float32x4_t cn1 = vmlsq_f32(vmulq_f32(c1, cw1), s1, sw1);
                    s1 = vmlaq_f32(vmulq_f32(c1, sw1), s1, cw1);
                    c1 = cn1;
                }
                vst1q_f32(c + 4, c1);
                vst1q_f32(s + 4, s1);
            }
            vst1q_f32(c, c0);
            vst1q_f32(s, s0);
#else
            for (int i = 0; i < n; ++i) {
                float acc = 0.0f;
                for (int p = 0; p < kMaxPartials; ++p) acc += a[p] * s[p];
                for (int p = 0; p < kMaxPartials; ++p) {
                    const float cn = c[p] * cw[p] - s[p] * sw[p];
                    s[p] = c[p] * sw[p] + s[p] * cw[p];
                    c[p] = cn;
                }
                b[i] = acc;
            }
#endif
            for (int p = 0; p < v.np; ++p) v.c[p] = c[p], v.s[p] = s[p];
            break;
        }
        case SRC_CHAOS: {
            float ph = v.phase, x = v.x;
            const float inc = v.inc, r = v.r;
            for (int i = 0; i < n; ++i) {
                ph += inc;
                if (ph >= 1.0f) {
                    ph -= 1.0f;
                    x = r * x * (1.0f - x);
                    if (!(x > 0.0f && x < 1.0f)) x = 0.5f;
                }
                b[i] = (x - 0.5f) * 2.0f;
            }
            v.phase = ph, v.x = x;
            break;
        }
        case SRC_CANTOR: {
            // the gate is constant over segments of len / 3^depth samples: work per segment
            const double segLen = double(v.len) / std::pow(3.0, double(v.depth));
            float y = v.y;
            int i = 0;
            while (i < n && v.n < v.len) {
                const int k = int(double(v.n) / segLen);
                bool open = true;
                for (int d = 0, kk = k; d < v.depth; ++d, kk /= 3)
                    if (kk % 3 == 1) {
                        open = false;
                        break;
                    }
                const int end = std::max(v.n + 1, std::min(v.len, int(double(k + 1) * segLen)));
                const int cnt = std::min(n - i, end - v.n);
                if (open) {
                    for (int j = 0; j < cnt; ++j) {
                        y += v.k * ((v.noise.uniform() * 2.0f - 1.0f) - y);
                        b[i + j] = y * 1.5f;
                    }
                } else {
                    std::fill(b + i, b + i + cnt, 0.0f);
                }
                i += cnt;
                v.n += cnt;
            }
            v.y = y;
            if (v.n >= v.len) {
                m = i;
                v.on = false;
            }
            break;
        }
        case SRC_FOLD: {  // the fold amount follows the envelope: applies it itself
            float c = v.c[0], s = v.s[0], env = v.env;
            const float cw = v.cw[0], sw = v.sw[0], mul = v.envMul, extra = v.fold - 1.0f;
            for (int i = 0; i < n; ++i) {
                b[i] = foldTri(s * (1.0f + extra * env)) * env;
                turn(c, s, cw, sw);
                env *= mul;
            }
            v.c[0] = c, v.s[0] = s, v.env = env;
            envDone = true;
            break;
        }
        case SRC_SAMPLE: {
            const auto& d = v.sample->data;
            double pos = v.spos;
            const double rate = double(v.srate);
            int i = 0;
            for (; i < n; ++i) {
                const size_t k = size_t(pos);
                if (k + 1 >= d.size()) break;
                const float fr = float(pos - double(k));
                b[i] = d[k] + (d[k + 1] - d[k]) * fr;
                pos += rate;
            }
            v.spos = pos;
            if (i < n) {
                m = i;
                v.on = false;
            }
            break;
        }
        default: m = 0; v.on = false; break;
    }
    if (!envDone) {
        float env = v.env;
        const float mul = v.envMul;
        for (int i = 0; i < m; ++i) {
            b[i] *= env;
            env *= mul;
        }
        v.env = env;
    }
    if (m < n) std::fill(b + m, b + n, 0.0f);
    if (v.env < 1e-4f) v.on = false;
}

template <typename V>
void toneBlock(V& v, float* __restrict b, int n) {  // the slot's tone filter (TPT state variable)
    float ic1 = v.tc1, ic2 = v.tc2;
    const float a1 = v.ta1, a2 = v.ta2, a3 = v.ta3, k = v.tk;
    const int type = v.ttype;
    for (int i = 0; i < n; ++i) {
        const float x = b[i];
        const float v3 = x - ic2;
        const float v1 = a1 * ic1 + a2 * v3;
        const float v2 = ic2 + a2 * ic1 + a3 * v3;
        ic1 = 2.0f * v1 - ic1;
        ic2 = 2.0f * v2 - ic2;
        b[i] = type == 0 ? v2 : type == 1 ? v1 * k * 1.4f : x - k * v1 - v2;
    }
    v.tc1 = ic1, v.tc2 = ic2;
}

// The effects a hit rolled, each as its own loop: filter -> drive -> crush -> decimate.
template <class V>
void effectsBlock(V& v, float* __restrict b, int n) {
    if (v.ftype >= 0) {
        float ic1 = v.ic1, ic2 = v.ic2;
        const float a1 = v.fa1, a2 = v.fa2, a3 = v.fa3, fk = v.fk;
        for (int i = 0; i < n; ++i) {
            const float x = b[i];
            const float v3 = x - ic2;
            const float v1 = a1 * ic1 + a2 * v3;
            const float v2 = ic2 + a2 * ic1 + a3 * v3;
            ic1 = 2.0f * v1 - ic1;
            ic2 = 2.0f * v2 - ic2;
            b[i] = v.ftype == 0 ? v2 : v.ftype == 1 ? v1 : x - fk * v1 - v2;
        }
        v.ic1 = ic1, v.ic2 = ic2;
    }
    if (v.driveG > 0.0f) {
        const float g = v.driveG, norm = v.driveNorm;
        for (int i = 0; i < n; ++i) {
            const float x = b[i] * g;
            b[i] = x * norm / (1.0f + std::fabs(x));
        }
    }
    if (v.crushQ > 0.0f) {
        const float q = v.crushQ, iq = 1.0f / v.crushQ;
        for (int i = 0; i < n; ++i) b[i] = std::floor(b[i] * q + 0.5f) * iq;
    }
    if (v.decRatio > 0.0f) {
        float ph = v.decPhase, held = v.decHeld;
        const float r = v.decRatio;
        for (int i = 0; i < n; ++i) {
            ph += r;
            if (ph >= 1.0f) {
                ph -= 1.0f;
                held = b[i];
            }
            b[i] = held;
        }
        v.decPhase = ph, v.decHeld = held;
    }
}
}  // namespace

void Engine::renderVoices(float* const* out, int offset, int n) {
    float buf[kChunk];
    bool any = false;
    for (const auto& v : frac_) any = any || v.on;
    for (const auto& v : kick_) any = any || v.on;
    for (const auto& v : snare_) any = any || v.on;
    if (!any) return;  // the buffers are zero already
    sounded_ = true;
    for (int at = 0; at < n; at += kChunk) {
        const int len = std::min(kChunk, n - at);
        // separate buffers: __restrict lets the compiler vectorise the mixing loops
        float* __restrict fl = out[OUT_FRAC_FL] + offset + at;
        float* __restrict fr = out[OUT_FRAC_FR] + offset + at;
        float* __restrict rl = out[OUT_FRAC_RL] + offset + at;
        float* __restrict rr = out[OUT_FRAC_RR] + offset + at;
        float* __restrict tl = out[OUT_THROW_L] + offset + at;
        float* __restrict tr = out[OUT_THROW_R] + offset + at;
        for (auto& v : frac_) {
            if (!v.on) continue;
            voiceBlock(v, buf, len, sr_);
            if (v.ttype >= 0) toneBlock(v, buf, len);
            if (v.fx) effectsBlock(v, buf, len);
            const float a = v.amp * s_.burstLevel;
            const float g0 = v.g[0] * a, g1 = v.g[1] * a, g2 = v.g[2] * a, g3 = v.g[3] * a;
            const float* __restrict src = buf;
            for (int i = 0; i < len; ++i) {
                const float x = src[i];
                fl[i] += g0 * x;
                fr[i] += g1 * x;
                rl[i] += g2 * x;
                rr[i] += g3 * x;
            }
            if (v.thr) {
                const float t0 = v.thrL * a, t1 = v.thrR * a;
                for (int i = 0; i < len; ++i) {
                    tl[i] += t0 * src[i];
                    tr[i] += t1 * src[i];
                }
            }
        }
        float* k = out[OUT_KICK] + offset + at;
        for (auto& v : kick_) {
            if (!v.on) continue;
            voiceBlock(v, buf, len, sr_);
            if (v.ttype >= 0) toneBlock(v, buf, len);
            for (int i = 0; i < len; ++i) k[i] += v.amp * buf[i];
        }
        float* sn = out[OUT_SNARE] + offset + at;
        for (auto& v : snare_) {
            if (!v.on) continue;
            voiceBlock(v, buf, len, sr_);
            if (v.ttype >= 0) toneBlock(v, buf, len);
            for (int i = 0; i < len; ++i) sn[i] += v.amp * buf[i];
        }
    }
}

// ---- render -------------------------------------------------------------------------------

void Engine::render(float* const* out, int n) {
    for (int o = 0; o < OUT_COUNT; ++o) std::fill(out[o], out[o] + n, 0.0f);
    hitCount_ = 0;
    sounded_ = false;

    // room rotation, once per block
    if (s_.rotateSync) {
        rotation_ = float(pos_ / double(kStepsPerBar * s_.rotateBars));
    } else {
        freeRot_ += s_.rotateHz * float(n) / sr_;
        freeRot_ -= std::floor(freeRot_);
        rotation_ = freeRot_;
    }
    rotation_ += s_.rotateOffset;
    rotation_ -= std::floor(rotation_);

    int done = 0;
    while (done < n) {
        int seg = n - done;
        if (eventCount_ > 0) {
            const double dt = events_[0].t - time_;
            seg = dt <= 0.0 ? 0 : std::min(seg, int(std::ceil(dt)));
        }
        // locked: the position may not pass the next pulse; at the limit it stands still
        const bool held = running_ && locked_ && pos_ >= lockLimit() - 1e-9;
        if (running_ && !held) {
            const double sps = samplesPerBaseStep();
            const double ds = (double(nextStep_) - pos_) * sps;
            seg = ds <= 0.0 ? 0 : std::min(seg, int(std::ceil(ds)));
            if (locked_) seg = std::min(seg, std::max(1, int(std::ceil((lockLimit() - pos_) * sps))));
        }
        if (seg > 0) {
            renderVoices(out, done, seg);
            time_ += seg;
            if (!running_) {
                freeSamples_ += double(seg);
                const double bar = samplesPerBaseStep() * double(kStepsPerBar);
                while (freeSamples_ >= bar) {
                    freeSamples_ -= bar;
                    freeBarLine();
                }
            }
            if (running_ && !held) {
                pos_ += double(seg) / samplesPerBaseStep();
                if (locked_) pos_ = std::min(pos_, lockLimit());
            }
            done += seg;
        }
        if (done >= n) break;
        if (running_ && pos_ >= double(nextStep_) - 1e-9) {
            const int64_t s = nextStep_++;
            enterStep(s);
        }
        while (eventCount_ > 0 && events_[0].t <= time_ + 1e-6) {
            const Event e = events_[0];
            popTop();
            fire(e, done);
        }
    }

    if (!sounded_) return;  // silence: every output is zero already
    // mix: kick in the centre, snare pushed back by baseSpread, bursts where they landed
    const float fb = 0.5f - 0.5f * s_.baseSpread;
    const float sf = 0.70710678f * std::sin(fb * kHalfPi), sb = 0.70710678f * std::cos(fb * kHalfPi);
    const float lvl = s_.level;
    const float bg = 1.0f + 15.0f * s_.baseDrive, bnorm = (1.0f + bg) / bg;
    const float bq = std::exp2(15.0f - 14.0f * s_.baseCrush);
    const bool bDrive = s_.baseDrive > 0.0f, bCrush = s_.baseCrush > 0.0f;
    for (int i = 0; i < n; ++i) {
        float k = out[OUT_KICK][i], sn = out[OUT_SNARE][i];
        if (bDrive) {
            k = softClip(k * bg) * bnorm;
            sn = softClip(sn * bg) * bnorm;
        }
        if (bCrush) {
            k = crushTo(k, bq);
            sn = crushTo(sn, bq);
        }
        k *= 0.5f;
        out[OUT_MIX_FL][i] = (k + sf * sn + out[OUT_FRAC_FL][i]) * lvl;
        out[OUT_MIX_FR][i] = (k + sf * sn + out[OUT_FRAC_FR][i]) * lvl;
        out[OUT_MIX_RL][i] = (k + sb * sn + out[OUT_FRAC_RL][i]) * lvl;
        out[OUT_MIX_RR][i] = (k + sb * sn + out[OUT_FRAC_RR][i]) * lvl;
    }
    if (s_.stereo) {
        constexpr float h = 0.70710678f;
        for (int base : { OUT_MIX_FL, OUT_FRAC_FL }) {
            for (int i = 0; i < n; ++i) {
                const float l = (out[base][i] + out[base + 2][i]) * h;
                const float r = (out[base + 1][i] + out[base + 3][i]) * h;
                out[base][i] = l;
                out[base + 1][i] = r;
                out[base + 2][i] = 0.0f;
                out[base + 3][i] = 0.0f;
            }
        }
    }
}

}  // namespace frond
