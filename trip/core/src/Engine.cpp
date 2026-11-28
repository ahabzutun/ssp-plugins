#include "trip/Engine.h"

#include <algorithm>
#include <cmath>

namespace trip {

namespace {

constexpr double kNever = 1e18;
constexpr float kDeckSeconds = 2.0f;   // slot crossfade when a new loop arrives (pack change)
constexpr float kWanderFade = 2.0f;    // seconds of the wander crossfade
constexpr float kSilent = 1e-5f;

float smooth(float cur, float target, float a) { return cur + a * (target - cur); }

}  // namespace

Engine::Engine() { reseed(1); }

Engine::~Engine() {
    for (auto& sl : slots_) {
        delete sl.cur;
        delete sl.next;
        delete sl.pending.exchange(nullptr);
    }
    collect();
}

void Engine::prepare(float sampleRate) {
    sampleRate_ = sampleRate;
    for (auto& f : filters_) f.reset();
    degrade_.prepare(sampleRate, seed_);
    first_ = true;
}

void Engine::set(const Settings& s) {
    settings_ = s;
    if (s.seed != seed_) reseed(s.seed);
}

void Engine::reseed(uint32_t seed) {
    seed_ = seed;
    rng_.seed(seed * 2654435761u + 17u);
    for (auto& sl : slots_) sl.drift = rng_.uniform() * 2.0f - 1.0f;
}

void Engine::scatter() { scatterReq_.store(true, std::memory_order_relaxed); }

void Engine::setRotation(float degrees) { rot_ = degrees; }

// ---------------------------------------------------------------- worker side

bool Engine::offer(int slot, SlotStream* stream) {
    if (slot < 0 || slot >= kSlots) return false;
    Slot& sl = slots_[size_t(slot)];
    if (sl.pending.load(std::memory_order_acquire) != nullptr || sl.clearReq.load(std::memory_order_acquire))
        return false;
    if (stream)
        sl.pending.store(stream, std::memory_order_release);
    else
        sl.clearReq.store(true, std::memory_order_release);
    return true;
}

int Engine::service() {
    int total = 0;
    for (auto& sl : slots_) {
        SlotStream* p[3] = {sl.pubCur.load(std::memory_order_acquire), sl.pubNext.load(std::memory_order_acquire),
                            sl.pending.load(std::memory_order_acquire)};
        for (int i = 0; i < 3; ++i) {
            if (!p[i] || (i > 0 && p[i] == p[0]) || (i > 1 && p[i] == p[1])) continue;
            total += p[i]->service();
        }
    }
    return total;
}

void Engine::collect() {
    uint32_t tail = retireTail_.load(std::memory_order_relaxed);
    const uint32_t head = retireHead_.load(std::memory_order_acquire);
    while (tail != head) {
        delete retired_[tail % kRetire].exchange(nullptr);
        ++tail;
    }
    retireTail_.store(tail, std::memory_order_release);
}

void Engine::retire(SlotStream* s) {
    if (!s) return;
    const uint32_t head = retireHead_.load(std::memory_order_relaxed);
    if (head - retireTail_.load(std::memory_order_acquire) >= uint32_t(kRetire)) return;  // full: leak, never block
    retired_[head % kRetire].store(s, std::memory_order_relaxed);
    retireHead_.store(head + 1, std::memory_order_release);
}

// ---------------------------------------------------------------- wander

void Engine::scheduleWander(SlotStream& st) {
    const float w = settings_.wander;
    if (w <= 0.0f) {
        st.wanderTimer = kNever;
        return;
    }
    // mean interval: 2 minutes at the bottom of the knob, 3 s at the top
    const double mean = 120.0 * std::pow(3.0 / 120.0, double(w));
    const double u = double(rng_.uniform());
    st.wanderTimer = std::max(2.5, -std::log(1.0 - u) * mean) * double(sampleRate_);
}

void Engine::updateWander(SlotStream& st, int n) {
    using W = SlotStream::Wander;
    if (st.wander == W::Fade && st.wanderFade >= 1.0) {
        st.main = 1 - st.main;
        st.wander = W::Idle;
        scheduleWander(st);
    }
    if (st.wander == W::Idle) {
        if (settings_.wander > 0.0f && st.wanderTimer >= kNever) scheduleWander(st);
        if (settings_.wander <= 0.0f && st.wanderTimer > 0.0) st.wanderTimer = kNever;
        st.wanderTimer -= n;
        if (st.wanderTimer <= 0.0) {
            const int64_t len = st.length();
            const int64_t target = len > 0 ? int64_t(rng_.next() % uint32_t(len)) : 0;
            st.taps[1 - st.main].requestSeek(target);
            st.wander = W::Prefetch;
            st.wanderWait = 0.0;
        }
    } else if (st.wander == W::Prefetch) {
        Tap& alt = st.taps[1 - st.main];
        st.wanderWait += n;
        if (alt.ready() && alt.available() > 0.25 * double(sampleRate_)) {
            st.wander = W::Fade;
            st.wanderFade = 0.0;
            st.tapGain[1 - st.main] = 1.0f;
        } else if (st.wanderWait > 5.0 * double(sampleRate_)) {  // the card never delivered: give up
            st.wander = W::Idle;
            scheduleWander(st);
        }
    }
}

// ---------------------------------------------------------------- playing one stream

void Engine::playStream(SlotStream& st, float g0, float g1, double rate, int n) {
    using W = SlotStream::Wander;
    const int a = st.main, b = 1 - st.main;
    const bool fade = st.wander == W::Fade;
    const double fadeInc = 1.0 / (double(kWanderFade) * double(sampleRate_));
    const bool rearOn = rear_ > 0.001f;

    if (g0 < kSilent && g1 < kSilent) {  // inaudible: keep the playheads moving, read nothing
        const double frames = rate * n;
        if (!st.taps[a].skip(frames)) underruns_.fetch_add(1, std::memory_order_relaxed);
        if (fade) {
            st.taps[b].skip(frames);
            st.wanderFade += fadeInc * n;
        }
        st.taps[2].skip(frames);
        return;
    }

    // room: four points (main L/R, rear L/R) -> four speakers
    const float base = st.angle + rot_, half = width_ * 90.0f;
    const float mainG = st.gain * std::sqrt(1.0f - 0.5f * rear_) * (st.source().stereo() ? 1.0f : 0.7071f);
    const float rearG = st.gain * std::sqrt(0.5f * rear_) * (st.source().stereo() ? 1.0f : 0.7071f);
    std::array<float, kOuts> pts[4] = {quadGains(base - half, st.distance), quadGains(base + half, st.distance),
                                       quadGains(base + 180.0f + half, st.distance),
                                       quadGains(base + 180.0f - half, st.distance)};
    for (int c = 0; c < kOuts; ++c) {
        pts[0][size_t(c)] *= mainG;
        pts[1][size_t(c)] *= mainG;
        pts[2][size_t(c)] *= rearG;
        pts[3][size_t(c)] *= rearG;
    }

    // one tap into la / ra for the whole chunk; an underrun lets the last value die away instead
    // of a hard cut, and the tap fades back in over 10 ms when the card catches up
    auto readTap = [&](int k, float* la, float* ra) {
        const int got = st.taps[k].read(rate, n, la, ra);
        if (got > 0 && st.tapGain[k] < 1.0f) {
            for (int i = 0; i < got; ++i) {
                st.tapGain[k] = std::min(1.0f, st.tapGain[k] + 1.0f / 480.0f);
                la[i] *= st.tapGain[k];
                ra[i] *= st.tapGain[k];
            }
        }
        if (got > 0) {
            st.lastL[k] = la[got - 1];
            st.lastR[k] = ra[got - 1];
        }
        if (got < n) {
            if (st.tapGain[k] > 0.0f) underruns_.fetch_add(1, std::memory_order_relaxed);
            st.tapGain[k] = 0.0f;
            for (int i = got; i < n; ++i) {
                st.lastL[k] *= 0.995f;
                st.lastR[k] *= 0.995f;
                la[i] = st.lastL[k];
                ra[i] = st.lastR[k];
            }
        }
    };

    float l[kControl], r[kControl];
    readTap(a, l, r);
    if (fade) {  // wander: equal-power from the main tap to the one it jumped to
        float l2[kControl], r2[kControl];
        readTap(b, l2, r2);
        const float t0 = float(st.wanderFade) * 0.5f * kPi;
        st.wanderFade = std::min(1.0, st.wanderFade + fadeInc * n);
        const float t1 = float(st.wanderFade) * 0.5f * kPi;
        const float co0 = std::cos(t0), si0 = std::sin(t0);
        const float dco = (std::cos(t1) - co0) / float(n), dsi = (std::sin(t1) - si0) / float(n);
        for (int i = 0; i < n; ++i) {
            const float co = co0 + dco * float(i + 1), si = si0 + dsi * float(i + 1);
            l[i] = l[i] * co + l2[i] * si;
            r[i] = r[i] * co + r2[i] * si;
        }
    }

    const float step = (g1 - g0) / float(n);
    if (rearOn) {
        float rl[kControl], rr[kControl];
        readTap(2, rl, rr);
        for (int c = 0; c < kOuts; ++c) {
            const float a0 = pts[0][size_t(c)], a1 = pts[1][size_t(c)], a2 = pts[2][size_t(c)], a3 = pts[3][size_t(c)];
            float* m = mix_[c];
            for (int i = 0; i < n; ++i)
                m[i] += (g0 + step * float(i + 1)) * (l[i] * a0 + r[i] * a1 + rl[i] * a2 + rr[i] * a3);
        }
    } else {
        for (int c = 0; c < kOuts; ++c) {
            const float a0 = pts[0][size_t(c)], a1 = pts[1][size_t(c)];
            float* m = mix_[c];
            for (int i = 0; i < n; ++i) m[i] += (g0 + step * float(i + 1)) * (l[i] * a0 + r[i] * a1);
        }
        st.taps[2].skip(rate * n);
    }
}

// ---------------------------------------------------------------- render

void Engine::render(float* const* out, int n) {
    const Settings& s = settings_;
    if (first_) {
        x_ = s.x;
        y_ = s.y;
        spread_ = s.spread;
        width_ = s.width;
        rear_ = s.rear;
        speed_ = s.speed;
        level_ = s.level;
        cutoff_ = s.cutoff;
        res_ = s.res;
        drive_ = s.drive;
        mode_ = s.mode;
        wet_ = s.filterOn ? 1.0f : 0.0f;
        first_ = false;
    }
    const bool scatterNow = scatterReq_.exchange(false, std::memory_order_relaxed);

    for (int off = 0; off < n; off += kControl) {
        const int m = std::min(kControl, n - off);
        const float dt = float(m) / sampleRate_;

        // ---- controls
        const float glideTau = std::max(0.01f, s.glide / 3.0f);  // ~95 % there after `glide` seconds
        const float ag = 1.0f - std::exp(-dt / glideTau);
        const float af = 1.0f - std::exp(-dt / 0.02f);  // knobs: 20 ms
        x_ = smooth(x_, s.x, ag);
        y_ = smooth(y_, s.y, ag);
        spread_ = smooth(spread_, s.spread, af);
        width_ = smooth(width_, s.width, af);
        rear_ = smooth(rear_, s.rear, af);
        speed_ = smooth(speed_, std::clamp(s.speed, 0.25f, 2.0f), af);
        cutoff_ = smooth(cutoff_, s.cutoff, af);
        res_ = smooth(res_, s.res, af);
        drive_ = smooth(drive_, s.drive, af);
        mode_ = smooth(mode_, s.mode, af);
        wet_ = smooth(wet_, s.filterOn ? 1.0f : 0.0f, af);
        const float level0 = level_;
        level_ = smooth(level_, s.level, af);
        rot_ = std::fmod(rot_ + s.rotate * 360.0f * dt, 360.0f);

        // ---- slots: new streams, morph
        std::array<bool, kSlots> present{};
        for (int k = 0; k < kSlots; ++k) {
            Slot& sl = slots_[size_t(k)];
            if (!sl.fading) {
                if (SlotStream* p = sl.pending.exchange(nullptr, std::memory_order_acq_rel)) {
                    sl.next = p;
                    sl.fading = true;
                    sl.deck = 0.0f;
                    scheduleWander(*p);
                } else if (sl.clearReq.load(std::memory_order_acquire)) {
                    sl.clearReq.store(false, std::memory_order_release);
                    if (sl.cur) {
                        sl.next = nullptr;
                        sl.fading = true;
                        sl.deck = 0.0f;
                    }
                }
                sl.pubNext.store(sl.next, std::memory_order_release);
            }
            present[size_t(k)] = sl.cur || sl.next;
        }
        std::array<float, kSlots> target{};
        morphGains(x_, y_, spread_, present, target);

        for (int c = 0; c < kOuts; ++c) std::fill(mix_[c], mix_[c] + m, 0.0f);
        for (int k = 0; k < kSlots; ++k) {
            Slot& sl = slots_[size_t(k)];
            const float g0 = sl.morph, g1 = target[size_t(k)];
            sl.morph = g1;
            const double rate = double(speed_) * (1.0 + double(s.drift) * 0.005 * double(sl.drift));
            float d0 = 0.0f, d1 = 0.0f;
            if (sl.fading) {
                d0 = sl.deck;
                sl.deck = std::min(1.0f, sl.deck + dt / kDeckSeconds);
                d1 = sl.deck;
            }
            if (sl.cur) {
                if (scatterNow) sl.cur->wanderTimer = 0.0;
                updateWander(*sl.cur, m);
                const float c0 = std::cos(d0 * 0.5f * kPi), c1 = std::cos(d1 * 0.5f * kPi);
                playStream(*sl.cur, g0 * c0, g1 * c1, rate, m);
            }
            if (sl.fading && sl.next) {
                updateWander(*sl.next, m);
                playStream(*sl.next, g0 * std::sin(d0 * 0.5f * kPi), g1 * std::sin(d1 * 0.5f * kPi), rate, m);
            }
            if (sl.fading && sl.deck >= 1.0f) {
                SlotStream* old = sl.cur;
                sl.cur = sl.next;
                sl.next = nullptr;
                sl.fading = false;
                // tell the worker first, then hand the old stream over to be freed: the other
                // order lets the worker free it and still service it once from pubCur
                sl.pubCur.store(sl.cur, std::memory_order_release);
                sl.pubNext.store(nullptr, std::memory_order_release);
                retire(old);
            }
            SlotStream* shown = sl.cur ? sl.cur : sl.next;
            sl.uiLevel.store(shown ? g1 : 0.0f, std::memory_order_relaxed);
            sl.uiFilled.store(shown != nullptr, std::memory_order_relaxed);
            if (shown) {
                sl.uiAngle.store(shown->angle, std::memory_order_relaxed);
                sl.uiDistance.store(shown->distance, std::memory_order_relaxed);
            }
            if (shown && shown->length() > 0)
                sl.uiPhase.store(float(shown->taps[shown->main].loopPosition(shown->length())) /
                                     float(shown->length()),
                                 std::memory_order_relaxed);
        }

        // ---- master: drive -> filter -> degrade, then level
        float wl, wb, wh;
        Svf::modeWeights(mode_, wl, wb, wh);
        const float fc = 20.0f * std::pow(1000.0f, std::clamp(cutoff_, 0.0f, 1.0f));
        const float dg = 1.0f + 15.0f * drive_, dNorm = 1.0f / std::sqrt(dg);
        for (int c = 0; c < kOuts; ++c) {
            filters_[c].setup(fc, res_, sampleRate_);
            float* o = out[c] + off;
            for (int i = 0; i < m; ++i) {
                const float dry = mix_[c][i];
                const float driven = drive_ > 0.0f ? (1.0f - drive_) * dry + drive_ * std::tanh(dg * dry) * dNorm : dry;
                const float f = filters_[c].process(driven, wl, wb, wh);
                o[i] = wet_ * f + (1.0f - wet_) * dry;
            }
        }
        float* chunk[kOuts] = {out[0] + off, out[1] + off, out[2] + off, out[3] + off};
        degrade_.set(s.degrade);
        degrade_.process(chunk, m);
        const float lstep = (level_ - level0) / float(m);
        for (int c = 0; c < kOuts; ++c)
            for (int i = 0; i < m; ++i) chunk[c][i] *= level0 + lstep * float(i + 1);
    }
    uiX_.store(x_, std::memory_order_relaxed);
    uiY_.store(y_, std::memory_order_relaxed);
    uiRot_.store(rot_, std::memory_order_relaxed);
}

}  // namespace trip
