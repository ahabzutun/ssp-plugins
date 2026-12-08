#include "schwarm/Engine.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SCHWARM_NEON 1
#endif

namespace schwarm {

namespace {

// ---- performance overhaul (Dec 2026), measured on the SSP with desktop/prof.cpp and hardware
// counters (perf_event_open works there; there is no perf binary):
// - On the Cortex-A17 a float compare that branches (vmrs), a float -> int move into an integer
//   register, or an S-register write read back as a Q register stalls the pipeline and costs more
//   than the arithmetic around it. The sample loops work from read positions prepared in arrays
//   (whole sample and fraction, four at a time with NEON) and read four samples at once.
// - Memory: each voice reads its own spot of a large pack, and the SSP's other software shares the
//   1 MB L2, so waiting for DRAM was a large part of the time. Voices prefetch what their next
//   chunk reads; the link search reads packed positions (px_ / py_ / pz_).
// - The control tick's motion and links are spread over the chunks between ticks (controlSlice).
// The plain part, the exchange, the fades and the output are bit for bit as before; grain
// positions now come from start + k * step (rounding differs, far below a sample), the link
// search's square root is NEON's estimate + Newton steps, and the slices move particles a little
// earlier or later than before (the swarm takes another, equally likely path).
struct Pos {
    alignas(16) float p[kChunk];    // position
    alignas(16) int32_t i[kChunk];  // int(p)
    alignas(16) float f[kChunk];    // p - float(i)
};

// p = p0 + s * inc for s = 0 .. m-1 (fused, as the scalar expression compiles); whole part at most maxI
inline void linePositions(float p0, float inc, int m, Pos& o, int32_t maxI = INT32_MAX) {
    int s = 0;
#ifdef SCHWARM_NEON
    static const float kRamp[4] = { 0.0f, 1.0f, 2.0f, 3.0f };
    const float32x4_t vp0 = vdupq_n_f32(p0), vinc = vdupq_n_f32(inc), four = vdupq_n_f32(4.0f);
    const int32x4_t vmax = vdupq_n_s32(maxI);
    float32x4_t vs = vld1q_f32(kRamp);
    for (; s + 4 <= m; s += 4) {
        const float32x4_t p = vfmaq_f32(vp0, vs, vinc);
        const int32x4_t i = vminq_s32(vcvtq_s32_f32(p), vmax);
        vst1q_f32(o.p + s, p);
        vst1q_s32(o.i + s, i);
        vst1q_f32(o.f + s, vsubq_f32(p, vcvtq_f32_s32(i)));
        vs = vaddq_f32(vs, four);
    }
#endif
    for (; s < m; ++s) {
        const float p = p0 + float(s) * inc;
        o.p[s] = p;
        o.i[s] = std::min(int(p), int(maxI));
        o.f[s] = p - float(o.i[s]);
    }
}

// g[s] = scale * min(1, (end - p[s]) * k): the 5 ms fades at a fragment's end (scale 1 is exact)
inline void endGains(const float* p, int m, float end, float k, float scale, float* g) {
    int s = 0;
#ifdef SCHWARM_NEON
    const float32x4_t ve = vdupq_n_f32(end), vk = vdupq_n_f32(k), one = vdupq_n_f32(1.0f), vsc = vdupq_n_f32(scale);
    for (; s + 4 <= m; s += 4)
        vst1q_f32(g + s, vmulq_f32(vsc, vminq_f32(one, vmulq_f32(vsubq_f32(ve, vld1q_f32(p + s)), vk))));
#endif
    for (; s < m; ++s) g[s] = scale * std::min(1.0f, (end - p[s]) * k);
}

// Ask for the audio a voice reads in its next chunk now, so it is in the cache by then. Each voice
// reads its own spot of a large pack, and waiting for memory line by line cost more than all the
// arithmetic (measured on the SSP). `from` is where reading starts, `samples` how far it goes
// (backwards when reversed). A prefetch never faults, and changes nothing but timing.
inline void prefetchRead(const float* from, float samples, bool reverse) {
    const int lines = std::min(8, int(samples) / 16 + 2);  // 16 floats per 64-byte line
    const uintptr_t a = reinterpret_cast<uintptr_t>(from);
    for (int l = 0; l < lines; ++l)
        __builtin_prefetch(reinterpret_cast<const void*>(reverse ? a - uintptr_t(64 * l) : a + uintptr_t(64 * l)));
}

#ifdef SCHWARM_NEON
// Four interpolated reads a + (b - a) * f at once (the same fused multiply-add as the scalar
// line): lane l reads base[i_l], base[i_l + 1], or base[-i_l], base[-i_l - 1] backwards. The two
// samples of a lane sit side by side, so each lane is one 64-bit load, and an unzip sorts them
// into a and b. (Single-float lane loads compile to S-register writes, and reading the Q
// register right after stalls the A17: those made the first NEON version no faster.)
template <bool kRev>
inline float32x4_t lerp4(const float* base, const int32_t* i, float32x4_t f) {
    const float32x2_t d0 = vld1_f32(kRev ? base - i[0] - 1 : base + i[0]);
    const float32x2_t d1 = vld1_f32(kRev ? base - i[1] - 1 : base + i[1]);
    const float32x2_t d2 = vld1_f32(kRev ? base - i[2] - 1 : base + i[2]);
    const float32x2_t d3 = vld1_f32(kRev ? base - i[3] - 1 : base + i[3]);
    const float32x4x2_t u = vuzpq_f32(vcombine_f32(d0, d1), vcombine_f32(d2, d3));  // evens, odds
    const float32x4_t a = kRev ? u.val[1] : u.val[0], b = kRev ? u.val[0] : u.val[1];
    return vfmaq_f32(a, vsubq_f32(b, a), f);
}
#endif

// how many of the (rising, non-negative) positions are below `end` (> 0): compared as integers
inline int countBelow(const float* p, int m, float end) {
    int32_t e;
    std::memcpy(&e, &end, 4);
    int c = 0;
    while (c < m) {
        int32_t b;
        std::memcpy(&b, p + c, 4);
        if (b >= e) break;
        ++c;
    }
    return c;
}

constexpr float kTwoPi = 6.28318530718f;
constexpr float kHeadroom = 0.5f;

float clampf(float v, float lo, float hi) {
    return std::min(hi, std::max(lo, v));
}

float softLimit(float x) {
    const float a = std::fabs(x);
    if (a <= 0.8f) return x;
    return std::copysign(0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f), x);
}

// Hann window, one period over kWindow steps (+1 guard point for interpolation)
constexpr int kWindow = 1024;
struct HannTable {
    float w[kWindow + 1];
    HannTable() {
        for (int i = 0; i <= kWindow; ++i) w[i] = 0.5f - 0.5f * std::cos(kTwoPi * float(i) / float(kWindow));
    }
};
const HannTable kHann;  // read as kHann.w[i] + (kHann.w[i + 1] - kHann.w[i]) * f, i = min(int(phase), kWindow - 1)


float smoothstep(float t) {
    t = clampf(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

void rotate(float cx, float cy, float a, float& x, float& y) {
    const float dx = x - cx, dy = y - cy, c = std::cos(a), s = std::sin(a);
    x = cx + dx * c - dy * s;
    y = cy + dx * s + dy * c;
}

// triangle wave 0..1..0 with period 2: moves back and forth instead of jumping when it wraps
float tri(float v) {
    v = v - 2.0f * std::floor(v * 0.5f);
    return v < 1.0f ? v : 2.0f - v;
}

// Where pattern `pat` wants particle i of n (home hx, hy) at motion time t. All bounded to the field.
// The round patterns (orbit, breathe, scatter, ring, spiral, pulse, vortex, planets) turn around
// (ox, oy), the attractor, so moving the circle moves their centre.
void patternPos(int pat, int i, int n, float hx, float hy, float t, float ox, float oy, float& x, float& y) {
    const float u = (float(i) + 0.5f) / float(std::max(1, n));  // 0..1 by fragment order (= time in the pack)
    x = hx;
    y = hy;
    switch (pat) {
        case P_ORBIT:
            x = ox + (hx - 0.5f);
            y = oy + (hy - 0.5f);
            rotate(ox, oy, t * 0.25f, x, y);
            break;
        case P_CLUSTERS: {
            const int g = i % 4;
            const float a = float(g) * kTwoPi / 4.0f + t * 0.1f;
            const float cx = 0.5f + 0.25f * std::cos(a), cy = 0.5f + 0.25f * std::sin(a);
            x = cx + (hx - 0.5f) * 0.3f;
            y = cy + (hy - 0.5f) * 0.3f;
            break;
        }
        case P_TIDE:
            x = hx + 0.12f * std::sin(kTwoPi * (0.15f * t + hy));
            y = hy + 0.08f * std::sin(kTwoPi * (0.10f * t + 2.0f * hx));
            break;
        case P_BREATHE: {
            const float k = 0.55f + 0.45f * std::sin(0.4f * t);
            x = ox + (hx - 0.5f) * k;
            y = oy + (hy - 0.5f) * k;
            break;
        }
        case P_LATTICE:
            x = (float(i % 8) + 0.5f) / 8.0f;
            y = (float((i / 8) % 8) + 0.5f) / 8.0f;
            break;
        case P_SWIRL: {
            const bool left = hx < 0.5f;
            rotate(left ? 0.28f : 0.72f, 0.5f, (left ? 1.0f : -1.0f) * t * 0.35f, x, y);
            break;
        }
        case P_SCATTER: {
            float dx = hx - 0.5f, dy = hy - 0.5f;
            float len = std::sqrt(dx * dx + dy * dy);
            if (len < 1e-3f) {
                const float a = float(i) * 2.39996f;  // golden angle
                dx = std::cos(a);
                dy = std::sin(a);
                len = 1.0f;
            }
            x = ox + dx / len * 0.45f;
            y = oy + dy / len * 0.45f;
            break;
        }
        case P_RING: {  // all on one slowly turning circle, in pack order
            const float a = kTwoPi * u + t * 0.15f;
            x = ox + 0.38f * std::cos(a);
            y = oy + 0.38f * std::sin(a);
            break;
        }
        case P_SPIRAL: {  // sunflower spiral, early fragments in the middle
            const float a = float(i) * 2.39996f + t * 0.2f, r = 0.44f * std::sqrt(u);
            x = ox + r * std::cos(a);
            y = oy + r * std::sin(a);
            break;
        }
        case P_PENDULUM:  // a slow wave across the field, left to right
            y = 0.5f + 0.36f * std::sin(0.6f * t - kTwoPi * hx);
            break;
        case P_LANES: {  // four lanes by height, each drifting at its own speed
            const int lane = std::min(3, int(hy * 4.0f));
            y = 0.2f + 0.2f * float(lane);
            x = 0.05f + 0.9f * tri(hx * 2.0f + t * 0.05f * float(lane + 1) * (lane % 2 ? -1.0f : 1.0f));
            break;
        }
        case P_SPLIT: {  // two groups swap sides
            const float side = (i % 2 ? 1.0f : -1.0f) * std::cos(0.2f * t);
            x = 0.5f + 0.3f * side + (hx - 0.5f) * 0.25f;
            y = 0.5f + (hy - 0.5f) * 0.6f;
            break;
        }
        case P_PULSE: {  // rings of the swarm breathe one after another, outwards
            const float dx = hx - 0.5f, dy = hy - 0.5f, r = std::sqrt(dx * dx + dy * dy);
            const float k = 1.0f + 0.35f * std::sin(1.2f * t - 8.0f * r);
            x = ox + dx * k;
            y = oy + dy * k;
            break;
        }
        case P_SNAKE: {  // one line through the pack, winding along a figure eight
            const float p = 0.3f * t - u * 2.2f;
            x = 0.5f + 0.4f * std::sin(p);
            y = 0.5f + 0.3f * std::sin(2.0f * p);
            break;
        }
        case P_BLOB: {  // everything in one tight crowd that wanders
            const float cx = 0.5f + 0.3f * std::sin(0.13f * t), cy = 0.5f + 0.25f * std::sin(0.21f * t + 1.0f);
            x = cx + (hx - 0.5f) * 0.18f;
            y = cy + (hy - 0.5f) * 0.18f;
            break;
        }
        case P_SHEAR:  // top and bottom slide against each other
            x = hx + 0.3f * std::sin(0.3f * t) * (hy - 0.5f) * 2.0f;
            break;
        case P_VORTEX: {  // the middle turns fastest
            const float dx = hx - 0.5f, dy = hy - 0.5f, r = std::sqrt(dx * dx + dy * dy);
            x = ox + dx;
            y = oy + dy;
            rotate(ox, oy, t * 0.5f / (0.15f + 2.0f * r), x, y);
            break;
        }
        case P_RAIN:  // falling and rising columns, brighter ones faster
            y = 0.05f + 0.9f * tri(hy * 2.0f + t * 0.08f * (0.5f + hx));
            break;
        case P_PLANETS: {  // three orbits at three speeds
            const int ring = i % 3;
            const float a = kTwoPi * u * 3.0f + t * (0.35f - 0.1f * float(ring));
            const float r = 0.14f + 0.13f * float(ring);
            x = ox + r * std::cos(a);
            y = oy + r * std::sin(a);
            break;
        }
        case P_WEAVE: {  // the lattice, rippling
            const float lx = (float(i % 12) + 0.5f) / 12.0f, ly = (float((i / 12) % 11) + 0.5f) / 11.0f;
            x = lx + 0.04f * std::sin(t + ly * 6.0f);
            y = ly + 0.04f * std::sin(0.8f * t + lx * 6.0f);
            break;
        }
        case P_MIRROR:  // the field folds over its middle and back
            x = 0.5f + (hx - 0.5f) * std::cos(0.3f * t);
            break;
        case P_TANGLE: {  // each on its own loop, from its sound
            x = 0.5f + 0.4f * std::sin(t * (0.15f + 0.3f * hx) + float(i));
            y = 0.5f + 0.4f * std::sin(t * (0.12f + 0.3f * hy) + 2.0f * float(i));
            break;
        }
        case P_COLUMNS: {  // six columns by brightness, each squeezing and opening in turn
            const float col = std::min(5.0f, std::floor(hx * 6.0f));
            x = (col + 0.5f) / 6.0f;
            y = 0.5f + (hy - 0.5f) * (0.25f + 0.75f * std::fabs(std::sin(0.3f * t + col)));
            break;
        }
        default: break;  // P_REST: home
    }
    x = clampf(x, 0.03f, 0.97f);
    y = clampf(y, 0.03f, 0.97f);
}

// Depth (0 = front, 1 = back) pattern `pat` wants for particle i at screen position (x, y).
float patternZ(int pat, int i, int n, float hz, float t, float x, float y, float ox, float oy) {
    const float u = (float(i) + 0.5f) / float(std::max(1, n));
    switch (pat) {
        case P_ORBIT:
        case P_RING:
        case P_SPIRAL:
        case P_VORTEX:
        case P_PLANETS:  // the round patterns tilt back and forth, like a turning plate
            return 0.5f + 1.1f * (y - oy) * std::sin(0.15f * t) + 0.6f * (x - ox) * std::sin(0.09f * t + 1.0f);
        case P_BREATHE:
        case P_PULSE:
        case P_SCATTER:  // breathe in depth too
            return 0.5f + (hz - 0.5f) * (0.55f + 0.45f * std::sin(0.4f * t)) * 1.6f;
        case P_TIDE:
        case P_PENDULUM:
        case P_WEAVE:
        case P_SHEAR:
        case P_LANES:  // a wave rolling through, front to back
            return hz + 0.3f * std::sin(kTwoPi * (0.1f * t + x));
        case P_LATTICE:  // two layers once there are more than 64 particles
            return n > 64 ? 0.25f + 0.5f * float((i / 64) % 2) : hz;
        case P_RAIN:
        case P_COLUMNS:
            return hz + 0.25f * std::sin(0.3f * t + 6.0f * x);
        case P_REST:
            return hz;
        default:  // the rest drift slowly in depth, each at its own phase
            return hz + 0.3f * std::sin(0.2f * t + 3.0f * u * kTwoPi);
    }
}

}  // namespace

const char* patternName(int p) {
    static const char* names[kPatterns] = { "rest",    "orbit",  "clusters", "tide",    "breathe", "lattice",
                                            "swirl",   "scatter", "ring",    "spiral",  "pendulum", "lanes",
                                            "split",   "pulse",  "snake",    "blob",    "shear",   "vortex",
                                            "rain",    "planets", "weave",   "mirror",  "tangle",  "columns" };
    return p >= 0 && p < kPatterns ? names[p] : "?";
}

const char* modeName(int m) {
    static const char* names[] = { "network", "point", "ring", "path" };
    return m >= 0 && m < 4 ? names[m] : "?";
}

const char* stateName(State s) {
    switch (s) {
        case State::Merging: return "merging";
        case State::Returning: return "returning";
        default: return "apart";
    }
}

// ---------------------------------------------------------------- follower

void Follower::prepare(float sr) {
    aAtt_ = 1.0f - std::exp(-1.0f / (0.005f * sr));
    aRel_ = 1.0f - std::exp(-1.0f / (0.100f * sr));
    aSlow_ = 1.0f - std::exp(-1.0f / (0.400f * sr));
    aLp_ = 1.0f - std::exp(-kTwoPi * 2000.0f / sr);
    aBr_ = 1.0f - std::exp(-1.0f / (0.050f * sr));
    minGap_ = int(0.06f * sr);
}

bool Follower::process(float l, float r) {
    const float x = 0.5f * (l + r), a = std::fabs(x);
    env_ += (a - env_) * (a > env_ ? aAtt_ : aRel_);
    slow_ += (env_ - slow_) * aSlow_;
    lp_ += (x - lp_) * aLp_;
    brEnv_ += (std::fabs(x - lp_) - brEnv_) * aBr_;
    level_ = std::min(1.0f, env_ * 2.0f);
    bright_ = clampf(brEnv_ / (env_ + 1e-4f) * 1.5f, 0.0f, 1.0f);
    if (gap_ > 0) --gap_;
    bool onset = false;
    if (armed_ && gap_ == 0 && env_ > gate_ && env_ > slow_ * 1.6f + 0.02f) {
        onset = true;
        armed_ = false;
        gap_ = minGap_;
    }
    if (!armed_ && env_ < slow_ * 1.2f) armed_ = true;
    return onset;
}

// ---------------------------------------------------------------- setup

Engine::Engine() {
    rng_.seed(0x5C4A12u);
    restoreAuto(1, 1);
    chunkCoef_ = 1.0f - std::exp(-float(kChunk) / (0.05f * sr_));  // as prepare() sets them, for sr_'s default
    mixStep_ = float(kChunk) / (0.02f * sr_);
}

void Engine::prepare(float sampleRate) {
    sr_ = sampleRate > 1000.0f ? sampleRate : 48000.0f;
    attackLen_ = int(0.02f * sr_);
    plainFadeLen_ = std::max(1, int(0.01f * sr_));
    chunkCoef_ = 1.0f - std::exp(-float(kChunk) / (0.05f * sr_));  // stretch smoothing per chunk
    mixStep_ = float(kChunk) / (0.02f * sr_);                       // exchange: linear, 20 ms full scale
    ctlSlices_ = std::max(1, int(sr_ / 120.0f / float(kChunk)));    // whole chunks between two ticks
}

void Engine::setPack(const Pack* pack) {
    pack_ = pack;
    n_ = pack ? std::min(int(pack->fragments.size()), kMaxFragments) : 0;
    for (auto& v : voices_) v.on = false;
    for (auto& e : queue_) e.used = false;
    for (int i = 0; i < n_; ++i) {
        const auto& f = pack->fragments[i];
        Particle& P = p_[i];
        P = Particle{};
        P.x = f.homeX;
        P.y = f.homeY;
        homeZ_[i] = 0.1f + 0.8f * (1.0f - clampf(f.feat[0], 0.0f, 1.0f));  // quiet = further back
        P.z = homeZ_[i];
        px_[size_t(i)] = P.x, py_[size_t(i)] = P.y, pz_[size_t(i)] = P.z;
    }
    for (int i = 0; i < n_; ++i)
        for (int j = 0; j < n_; ++j) {
            float s = 0.0f;
            for (int k = 0; k < kFeatures; ++k) {
                const float d = pack->fragments[i].feat[k] - pack->fragments[j].feat[k];
                s += d * d;
            }
            featDist_[i][j] = std::sqrt(s / float(kFeatures));
        }
    updateLinks();
}

void Engine::reset() {
    for (auto& e : queue_) e.used = false;
    for (int i = 0; i < n_; ++i) p_[i].charge = 0.0f;
    stepInPhrase_ = 0;
}

void Engine::stop() {
    for (auto& v : voices_)
        if (v.on) startFade(v, 0.005f);
    for (auto& e : queue_) e.used = false;
    for (int i = 0; i < n_; ++i) p_[i].charge = 0.0f;
}

// ---------------------------------------------------------------- render

void Engine::process(float* L, float* R, int n) {
    const float level = clampf(params.level, 0.0f, 2.0f) * kHeadroom;
    int pos = 0;
    while (pos < n) {
        if (chunkLeft_ == 0) {
            chunkStart();
            chunkLeft_ = kChunk;
        }
        // nothing changes the voices inside a chunk: render them one after another
        const int len = std::min(chunkLeft_, n - pos);
        float* l = L + pos;
        float* r = R + pos;
        for (int s = 0; s < len; ++s) l[s] = r[s] = 0.0f;
        if (pack_)
            for (auto& v : voices_)
                if (v.on) renderVoice(v, l, r, len);
        for (int s = 0; s < len; ++s) {
            l[s] = softLimit(l[s] * level);
            r[s] = softLimit(r[s] * level);
        }
        now_ += uint64_t(len);
        chunkLeft_ -= len;
        pos += len;
    }
}

void Engine::chunkStart() {
    ctlAcc_ += kChunk;
    const double ctlPeriod = sr_ / 120.0;
    while (ctlAcc_ >= ctlPeriod) {
        ctlAcc_ -= ctlPeriod;
        controlTick();
    }
    controlSlice();

    // due events, in queue order; the queue is only scanned when one is due (schedule() keeps
    // queueNext_ at the earliest time; events scheduled during the scan are always later)
    if (now_ >= queueNext_) {
        queueNext_ = UINT64_MAX;
        for (auto& e : queue_) {
            if (!e.used) continue;
            if (e.time > now_) {
                queueNext_ = std::min(queueNext_, e.time);
                continue;
            }
            e.used = false;
            stimulate(e.frag, e.strength, e.hops, e.pitch);
        }
    }

    // per voice: smoothed stretch and the share of grains borrowed from the nearest neighbour
    const float stretch = clampf(params.stretch, 0.0f, 1.0f) * tScale_ * (params.autoOn ? phrase_.stretchScale : 1.0f);
    const float borrow = clampf(params.borrow, 0.0f, 1.0f) * bScale_;
    const float coef = chunkCoef_, step = mixStep_;
    for (auto& v : voices_) {
        if (!v.on || v.frag >= n_) continue;
        const Particle& P = p_[v.frag];
        const float sizeK = clampf(0.2f + 0.8f * (P.size - 1.0f) / 1.25f, 0.0f, 1.0f);
        const float target = 1.0f + 7.0f * stretch * sizeK;
        v.stretchSm += (target - v.stretchSm) * coef;
        // exchange: the nearest particle in 3D, mixed in as they come close (0.28 apart: none,
        // 0.06 apart: 85 % of Exch). Its real distance is followed while the voice sounds; a new
        // neighbour starts from zero so nothing jumps.
        float xt = 0.0f;
        if (n_ > 1 && borrow > 0.0f) {
            const int j = P.nearest;
            const float ex = p_[j].x - P.x, ey = p_[j].y - P.y, ez = (p_[j].z - P.z) * clampf(params.depth, 0.0f, 1.0f);
            const float d = std::sqrt(ex * ex + ey * ey + ez * ez);
            xt = borrow * 0.85f * smoothstep((0.28f - d) / 0.22f);
            if (j != v.borrowFrag) {
                if (v.mix > 0.01f) xt = 0.0f;  // fade the old one out first
                else {
                    v.borrowFrag = j;
                    v.mix = 0.0f;
                }
            }
        }
        v.mixTarget = xt;
        v.mix += clampf(v.mixTarget - v.mix, -step, step);
        v.share = v.mix;
        if (v.mix > 0.02f && v.borrowFrag >= 0) {
            Particle& Q = p_[v.frag];
            Q.borrowAmt = std::max(Q.borrowAmt, v.mix);
            Q.borrowFrom = uint8_t(v.borrowFrag);
        }
    }
}

void Engine::spawnGrain(Voice& v) {
    Grain* g = nullptr;
    for (auto& c : v.grains)
        if (!c.on) {
            g = &c;
            break;
        }
    int len = std::max(64, int(clampf(params.grainMs, 20.0f, 120.0f) * 0.001f * sr_));
    v.grainTimer = std::max(1, len / 3);
    if (!g) return;

    const double ownLen = double(pack_->fragments[v.frag].length);
    double start = v.cursor + double((rng_.uniform() - 0.5f) * clampf(params.grainSpread, 0.0f, 1.0f) * float(len) * v.rate * 2.0f);
    const int frag = v.frag;
    (void)ownLen;
    const double fl = double(pack_->fragments[frag].length);
    const double span = double(len) * v.rate;
    if (span >= fl - 3.0) {  // fragment shorter than a grain: use all of it
        start = 0.0;
        len = int((fl - 3.0) / v.rate);
        if (len < 16) return;
    } else {
        start = std::min(std::max(start, 0.0), fl - 3.0 - span);
    }
    g->on = true;
    g->frag = frag;
    g->pos = start;
    g->inc = v.rate;
    g->len = len;
    g->age = 0;
    g->wPos = 0.0f;
    g->data = pack_->audio.data() + pack_->fragments[frag].start;
    g->flen = fl;
    g->ilen = uint32_t(pack_->fragments[frag].length);
    g->wInc = float(kWindow) / float(len);
    g->mix = 0.0f;
    g->nbData = nullptr;
    g->nbBase = nullptr;
    const int is = int(start);
    g->p = float(start - double(is));
    g->pInc = v.rate;
    g->base = v.reverse ? g->data + (int(g->ilen) - 1 - is) : g->data + is;
    const double gspan = double(len) * v.rate;
    if (v.mix > 0.005f && v.borrowFrag >= 0 && v.borrowFrag < n_) {
        const auto& nf = pack_->fragments[v.borrowFrag];
        g->nbLen = double(nf.length);
        if (g->nbLen > gspan + 5.0) {  // the neighbour at the same place, as far as it reaches
            g->nbData = pack_->audio.data() + nf.start;
            g->nbIlen = uint32_t(nf.length);
            g->nbPos = std::min(double(is), g->nbLen - 3.0 - gspan);
            const int ns = int(g->nbPos);
            g->nbBase = v.reverse ? g->nbData + (int(g->nbIlen) - 1 - ns) : g->nbData + ns;
            g->mix = v.mix;
        }
    }
}

namespace {

// adds m samples of one grain (window included) to acc; forward or backward, with or without
// the neighbour mixed in. No bounds checks: the grain was placed so it stays inside.
template <bool kRev, bool kNb>
void grainRun(const float* base, const float* nbBase, float mix, float& p, float inc, float& w, float wInc,
              float* acc, int m) {
    constexpr float kNorm = 2.0f / 3.0f;  // 3 Hann windows overlap to 1.5
    // read and window positions for the whole run (m <= kChunk), each as start + k * step: they
    // used to be summed one step at a time, and the stores of that loop, read back four at a time,
    // stalled the A17 (a wide load can't take its data from narrow stores still on their way).
    // Computed in one go they differ from the old sums only in float rounding (well below a
    // thousandth of a sample), and nothing but the sound depends on them.
    Pos P, W;
    linePositions(p, inc, m, P);
    linePositions(w, wInc, m, W, kWindow - 1);
    p = p + float(m) * inc;
    w = w + float(m) * wInc;
    int k = 0;
#ifdef SCHWARM_NEON
    {
        const float32x4_t vmix = vdupq_n_f32(mix), vnorm = vdupq_n_f32(kNorm);
        for (; k + 4 <= m; k += 4) {
            const float32x4_t fr = vld1q_f32(P.f + k);
            float32x4_t x = lerp4<kRev>(base, P.i + k, fr);
            if (kNb) {
                const float32x4_t y = lerp4<kRev>(nbBase, P.i + k, fr);
                x = vfmaq_f32(x, vmix, vsubq_f32(y, x));
            }
            const float32x4_t h = lerp4<false>(kHann.w, W.i + k, vld1q_f32(W.f + k));
            vst1q_f32(acc + k, vfmaq_f32(vld1q_f32(acc + k), vmulq_f32(x, h), vnorm));
        }
    }
#endif
    for (; k < m; ++k) {
        const int i = P.i[k];
        const float fr = P.f[k];
        float x;
        if (kRev) x = base[-i] + (base[-i - 1] - base[-i]) * fr;
        else x = base[i] + (base[i + 1] - base[i]) * fr;
        if (kNb) {
            const float y = kRev ? nbBase[-i] + (nbBase[-i - 1] - nbBase[-i]) * fr : nbBase[i] + (nbBase[i + 1] - nbBase[i]) * fr;
            x += mix * (y - x);
        }
        const int wi = W.i[k];
        const float h = kHann.w[wi] + (kHann.w[wi + 1] - kHann.w[wi]) * W.f[k];  // hann(w)
        acc[k] += x * h * kNorm;
    }
}

// the plain part's samples 0 .. run-1, raw (fades at the fragment's end included)
template <bool kRev, bool kChop, bool kNb>
void plainRun(const float* base, const float* nbBase, const Pos& P, const float* chopG, const float* nbG, int nbCount,
              int run, float* acc) {
    int s = 0;
#ifdef SCHWARM_NEON
    const int nbVec = kNb ? nbCount & ~3 : 0;  // whole groups of 4 with the neighbour
    for (; s + 4 <= run; s += 4) {
        if (kNb && s >= nbVec && s < nbCount) break;  // a group the neighbour ends in: scalar
        const float32x4_t fr = vld1q_f32(P.f + s);
        float32x4_t x = lerp4<kRev>(base, P.i + s, fr);
        if (kChop) x = vmulq_f32(x, vld1q_f32(chopG + s));
        if (kNb && s < nbVec) {
            const float32x4_t y = lerp4<kRev>(nbBase, P.i + s, fr);
            x = vfmaq_f32(x, vld1q_f32(nbG + s), vsubq_f32(y, x));
        }
        vst1q_f32(acc + s, x);
    }
#endif
    for (; s < run; ++s) {
        const int i = P.i[s];
        const float fr = P.f[s];
        float x = kRev ? base[-i] + (base[-i - 1] - base[-i]) * fr : base[i] + (base[i + 1] - base[i]) * fr;
        if (kChop) x *= chopG[s];
        if (kNb && s < nbCount) {
            const float y = kRev ? nbBase[-i] + (nbBase[-i - 1] - nbBase[-i]) * fr : nbBase[i] + (nbBase[i + 1] - nbBase[i]) * fr;
            x += nbG[s] * (y - x);
        }
        acc[s] = x;
    }
}

using PlainFn = void (*)(const float*, const float*, const Pos&, const float*, const float*, int, int, float*);
const PlainFn kPlain[8] = { plainRun<false, false, false>, plainRun<false, false, true>, plainRun<false, true, false>,
                            plainRun<false, true, true>,   plainRun<true, false, false>,  plainRun<true, false, true>,
                            plainRun<true, true, false>,   plainRun<true, true, true> };

}  // namespace

void Engine::renderVoice(Voice& v, float* L, float* R, int n) {
    const Fragment& f = pack_->fragments[v.frag];
    const float* own = pack_->audio.data() + f.start;
    // Chop: only the first chopMs of the fragment is read (end faded over 5 ms)
    const double fullLen = double(f.length);
    const double chopLen = double(clampf(params.chopMs, 20.0f, 2000.0f)) * 0.001 * double(pack_->sampleRate);
    const bool chopped = chopLen < fullLen - 1.0;
    const double len = chopped ? chopLen : fullLen;
    const uint32_t ilen = uint32_t(f.length);
    const float chopFade = float(1.0 / (0.005 * double(pack_->sampleRate)));
    const float plainFadeStep = 1.0f / float(plainFadeLen_);
    const double cursorInc = double(v.rate / std::max(1.0f, v.stretchSm));

    // exchange in the plain part: the neighbour at the same offset, its end faded over 5 ms
    const float* nb = nullptr;
    double nbLen = 0;
    uint32_t nbIlen = 0;
    if (v.mix > 0.005f && v.borrowFrag >= 0 && v.borrowFrag < n_) {
        const auto& nf = pack_->fragments[v.borrowFrag];
        nb = pack_->audio.data() + nf.start;
        nbLen = double(nf.length);
        nbIlen = uint32_t(nf.length);
    }
    const double nbFade = 0.005 * double(sr_);

    // 1. the plain (untouched) part into acc; a stretched voice turns into grains after the attack
    float acc[kChunk];
    std::fill(acc, acc + n, 0.0f);
    int gStart = v.granular ? 0 : n;
    if (v.plainOn) {
        // where the grains take over in this chunk (if they do)
        int sw = n;
        if (!v.granular && v.stretchSm > 1.05f) sw = std::clamp(attackLen_ - v.age, 0, n);
        // samples left before the fragment's end
        const double left = (len - 1.0 - v.plainPos) / double(v.rate);
        const int run = left <= 0.0 ? 0 : int(std::min(double(n), std::ceil(left)));
        // a tight run from a local base (float position inside the chunk, no bounds checks)
        const int is = int(v.plainPos);
        const float p0 = float(v.plainPos - double(is)), inc = v.rate;
        const float* base = v.reverse ? own + (int(ilen) - 1 - is) : own + is;
        const float* nbBase = nullptr;
        float nbEnd = 0.0f, invFade = 0.0f;
        if (nb && double(is) < nbLen - 3.0) {
            nbBase = v.reverse ? nb + (int(nbIlen) - 1 - is) : nb + is;
            nbEnd = float(nbLen - 2.0 - double(is));  // local position where the neighbour ends
            invFade = float(1.0 / nbFade);
        }
        const float mix = v.mix;
        float fade = v.plainFade;
        if (run > 0) {
            // raw samples first: positions, end fades, then one tight loop for this voice's case
            Pos P;
            linePositions(p0, inc, run, P);
            alignas(16) float chopG[kChunk], nbG[kChunk];
            if (chopped) endGains(P.p, run, float(len - 1.0 - double(is)), chopFade, 1.0f, chopG);
            int nbCount = 0;
            if (nbBase) {
                nbCount = countBelow(P.p, run, nbEnd);
                endGains(P.p, nbCount, nbEnd, invFade, mix, nbG);
            }
            kPlain[(v.reverse ? 4 : 0) + (chopped ? 2 : 0) + (nbCount > 0 ? 1 : 0)](base, nbBase, P, chopG, nbG, nbCount,
                                                                                      run, acc);
            // then the fade into the grains: from where they take over (or from the start)
            int from = run;
            if (v.granular) from = 0;
            else if (sw < run) {
                v.granular = true;
                v.cursor = v.plainPos + double(sw) * double(inc);
                fade = 1.0f;
                v.grainTimer = 0;
                gStart = sw;
                from = sw;
            }
            for (int s = from; s < run; ++s) {
                acc[s] *= fade;
                fade -= plainFadeStep;
                if (fade <= 0.0f) {
                    v.plainOn = false;
                    std::fill(acc + s + 1, acc + run, 0.0f);  // the plain part has ended here
                    break;
                }
            }
        }
        v.plainFade = fade;
        v.plainPos += double(run) * double(inc);
        if (run < n || v.plainPos >= len - 1.0) v.plainOn = false;
    }

    // 2. grains, in runs between grain starts
    bool grainsOn = false;
    if (v.granular) {
        int s = gStart;
        while (s < n) {
            const bool feeding = v.cursor < len - 1.0;
            if (feeding && v.grainTimer <= 0) spawnGrain(v);
            int seg = n - s;
            if (feeding) seg = std::min(seg, std::max(1, v.grainTimer));
            for (auto& g : v.grains) {
                if (!g.on) continue;
                const int m = std::min(seg, g.len - g.age);
                float* out = acc + s;
                if (g.nbBase) {
                    if (v.reverse) grainRun<true, true>(g.base, g.nbBase, g.mix, g.p, g.pInc, g.wPos, g.wInc, out, m);
                    else grainRun<false, true>(g.base, g.nbBase, g.mix, g.p, g.pInc, g.wPos, g.wInc, out, m);
                } else {
                    if (v.reverse) grainRun<true, false>(g.base, nullptr, 0.0f, g.p, g.pInc, g.wPos, g.wInc, out, m);
                    else grainRun<false, false>(g.base, nullptr, 0.0f, g.p, g.pInc, g.wPos, g.wInc, out, m);
                }
                g.age += m;
                if (g.age >= g.len) g.on = false;
            }
            if (feeding) {
                v.grainTimer -= seg;
                v.cursor += cursorInc * double(seg);
            }
            s += seg;
        }
        for (const auto& g : v.grains) grainsOn |= g.on;
    }

    // 3. velocity, depth low-pass, fade, pan
    const float gl = v.vel * v.gL, gr = v.vel * v.gR, lpA = v.lpA;
    float lp = v.lp;  // in a register: L and R might alias the voice as far as the compiler knows
    if (!v.fading) {
        for (int s = 0; s < n; ++s) {
            lp += lpA * (acc[s] - lp);
            L[s] += lp * gl;
            R[s] += lp * gr;
        }
    } else {
        float fade = v.fade;
        const float fadeStep = v.fadeStep;
        for (int s = 0; s < n; ++s) {
            lp += lpA * (acc[s] - lp);
            float x = lp;
            fade -= fadeStep;
            if (fade <= 0.0f) {
                v.lp = lp;
                v.fade = fade;
                v.on = false;
                return;
            }
            x *= fade;
            L[s] += x * gl;
            R[s] += x * gr;
        }
        v.fade = fade;
    }
    v.lp = lp;
    v.age += n;
    if (!v.plainOn && !(v.granular && (v.cursor < len - 1.0 || grainsOn))) v.on = false;
    if (!v.on) return;

    // 4. what the next chunk reads, into the cache meanwhile
    if (v.plainOn) {
        const int is = int(v.plainPos);
        const int off = v.reverse ? int(ilen) - 1 - is : is;
        const float span = float(kChunk) * v.rate;
        prefetchRead(own + off, span, v.reverse);
        if (nb && is < int(nbIlen)) prefetchRead(nb + (v.reverse ? int(nbIlen) - 1 - is : is), span, v.reverse);
    }
    for (const auto& g : v.grains) {
        if (!g.on) continue;
        const int i = int(g.p);
        const float span = float(kChunk) * g.pInc;
        prefetchRead(v.reverse ? g.base - i : g.base + i, span, v.reverse);
        if (g.nbBase) prefetchRead(v.reverse ? g.nbBase - i : g.nbBase + i, span, v.reverse);
    }
}

// ---------------------------------------------------------------- voices

void Engine::startFade(Voice& v, float seconds) {
    if (v.fading) return;
    v.fading = true;
    v.fadeStep = 1.0f / std::max(1.0f, seconds * sr_);
}

int Engine::activeVoices() const {
    int c = 0;
    for (const auto& v : voices_) c += (v.on && !v.fading);
    return c;
}

void Engine::startVoice(int frag, float vel, float pitchOffset, bool reverse) {
    if (!pack_ || frag < 0 || frag >= n_) return;

    // retrigger: the old sound of this particle fades out over 2 ms
    for (auto& v : voices_)
        if (v.on && !v.fading && v.frag == frag) startFade(v, 0.002f);

    // more than kVoices sounding: the quietest, oldest one fades out over 5 ms
    if (activeVoices() >= kVoices) {
        Voice* victim = nullptr;
        float best = 1e9f;
        for (auto& v : voices_) {
            if (!v.on || v.fading) continue;
            const float score = v.vel * (v.granular ? 0.5f : 1.0f) / (1.0f + float(v.age) / sr_);
            if (score < best) {
                best = score;
                victim = &v;
            }
        }
        if (victim) startFade(*victim, 0.005f);
    }

    Voice* slot = nullptr;
    for (auto& v : voices_)
        if (!v.on) {
            slot = &v;
            break;
        }
    if (!slot) {  // every slot is fading: take the one closest to silence
        float lowest = 2.0f;
        for (auto& v : voices_)
            if (v.fade < lowest) {
                lowest = v.fade;
                slot = &v;
            }
    }

    Voice& v = *slot;
    v = Voice{};
    v.on = true;
    v.frag = frag;
    v.vel = std::sqrt(clampf(vel, 0.0f, 1.0f));
    v.reverse = reverse;
    v.rate = std::pow(2.0f, clampf(params.pitch + pitchOffset, -36.0f, 36.0f) / 12.0f) * pack_->sampleRate / sr_;
    if (params.pan) {
        // across the swarm, not the field: two spreads left of its middle = hard left, two right =
        // hard right, so a gathered swarm still fills the stereo field
        const float u = clampf(0.5f + (p_[frag].x - panMid_) / (4.0f * panSpread_), 0.0f, 1.0f);
        const float a = u * 1.5707963f;
        v.gL = std::cos(a);
        v.gR = std::sin(a);
    }
    // depth: up to 55 % quieter and a low-pass from 16 kHz down to ~1.1 kHz at the back
    const float far = clampf(params.depth, 0.0f, 1.0f) * clampf(p_[frag].z, 0.0f, 1.0f);
    const float g = 1.0f - 0.55f * far;
    v.gL *= g;
    v.gR *= g;
    const float fc = std::min(16000.0f * std::pow(1.0f / 14.0f, far), 0.45f * sr_);
    v.lpA = far < 0.02f ? 1.0f : 1.0f - std::exp(-kTwoPi * fc / sr_);
    v.lp = 0.0f;
    // its first chunk into the cache while the other voices render
    const Fragment& fr = pack_->fragments[frag];
    const float* d = pack_->audio.data() + fr.start;
    prefetchRead(reverse ? d + (int(fr.length) - 1) : d, float(kChunk) * v.rate, reverse);
}

// ---------------------------------------------------------------- network

void Engine::touch(float x, float y, float velocity, float pitch) {
    touchFragment(pickNear(x, y), velocity, pitch);
}

// Of the 4 particles nearest (x, y), the closest that is not resting; if all rest, the nearest.
// Repeated touches on one spot move through its neighbourhood instead of replaying one fragment.
int Engine::pickNear(float x, float y, float z) const {
    int idx[4] = { -1, -1, -1, -1 };
    float dist[4] = { 1e9f, 1e9f, 1e9f, 1e9f };
    const float dz = z < 0.0f ? 0.0f : clampf(params.depth, 0.0f, 1.0f);
    for (int i = 0; i < n_; ++i) {
        const float dx = p_[i].x - x, dy = p_[i].y - y, ez = (p_[i].z - z) * dz;
        const float d = dx * dx + dy * dy + ez * ez;
        if (d >= dist[3]) continue;
        int k = 3;
        while (k > 0 && dist[k - 1] > d) {
            dist[k] = dist[k - 1];
            idx[k] = idx[k - 1];
            --k;
        }
        dist[k] = d;
        idx[k] = i;
    }
    for (int k = 0; k < 4; ++k)
        if (idx[k] >= 0 && now_ >= p_[idx[k]].restUntil) return idx[k];
    return idx[0];
}

// A particle inside the play point's radius (3D, depth-scaled), chosen by dice weighted towards
// the centre, preferring ones that are not resting. Nothing inside: the nearest to the point.
void Engine::touchPoint(float velocity, float pitch) {
    if (n_ == 0) return;
    pointHeat_ = 1.0f;
    const float ax = params.attrX, ay = params.attrY, az = params.attrZ;
    const int mode = std::clamp(params.mode, 0, 3);
    if (mode == M_RING) {
        // round the point's radius, an eighth of a turn per trigger, in the front plane
        const float r = clampf(params.radius, 0.02f, 0.6f), th = 6.2831853f * ringTurn_;
        ringTurn_ += 0.125f;
        if (ringTurn_ >= 1.0f) ringTurn_ -= 1.0f;
        const int i = pickNear(clampf(ax + r * std::cos(th), 0.0f, 1.0f), clampf(ay - r * std::sin(th), 0.0f, 1.0f), az);
        fire(i, clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false, false);
        return;
    }
    if (mode == M_PATH) {
        const int i = pickPath(velocity);
        if (i >= 0) fire(i, clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false, false);
        return;
    }
    const bool pass = mode == M_NETWORK;
    const float r = clampf(params.radius, 0.02f, 0.6f), dz = clampf(params.depth, 0.0f, 1.0f);
    float w[kMaxFragments], total = 0.0f, totalAwake = 0.0f;
    for (int i = 0; i < n_; ++i) {
        const float ex = p_[i].x - ax, ey = p_[i].y - ay, ez = (p_[i].z - az) * dz;
        const float d = std::sqrt(ex * ex + ey * ey + ez * ez);
        w[i] = d < r ? 1.0f - 0.7f * d / r : 0.0f;
        total += w[i];
        if (now_ >= p_[i].restUntil) totalAwake += w[i];
    }
    if (total <= 0.0f) {
        fire(pickNear(ax, ay, az), clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false, pass);
        return;
    }
    const bool awakeOnly = totalAwake > 0.0f;
    float u = rng_.uniform() * (awakeOnly ? totalAwake : total);
    for (int i = 0; i < n_; ++i) {
        if (w[i] <= 0.0f || (awakeOnly && now_ < p_[i].restUntil)) continue;
        u -= w[i];
        if (u <= 0.0f) {
            fire(i, clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false, pass);
            return;
        }
    }
    fire(pickNear(ax, ay, az), clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false, pass);
}

// PATH: from the current fragment to the one most like it (sound first, then nearness), not one
// of the last 8; Memory prefers routes taken before. Starts again at the point when the point
// moves more than its radius.
int Engine::pickPath(float) {
    const float ax = params.attrX, ay = params.attrY, az = params.attrZ, r = clampf(params.radius, 0.02f, 0.6f);
    const float dz = clampf(params.depth, 0.0f, 1.0f);
    const float moved = std::sqrt((ax - pathAx_) * (ax - pathAx_) + (ay - pathAy_) * (ay - pathAy_) + (az - pathAz_) * (az - pathAz_) * dz * dz);
    if (pathCur_ < 0 || pathCur_ >= n_ || moved > r) {
        pathCur_ = pickNear(ax, ay, az);
        pathLen_ = 0;
        pathAx_ = ax, pathAy_ = ay, pathAz_ = az;
    } else {
        const int c = pathCur_;
        const float memK = clampf(params.memory, 0.0f, 1.0f);
        int best = -1;
        float bd = 1e9f;
        for (int j = 0; j < n_; ++j) {
            if (j == c) continue;
            bool recent = false;
            for (int h = 0; h < std::min(pathLen_, 8); ++h) recent |= pathHist_[size_t(h)] == j;
            if (recent) continue;
            const float ex = p_[j].x - p_[c].x, ey = p_[j].y - p_[c].y, ez = (p_[j].z - p_[c].z) * dz;
            const float d = featDist_[size_t(c)][size_t(j)] + 0.35f * std::sqrt(ex * ex + ey * ey + ez * ez) -
                            0.2f * memK * mem_[size_t(c)][size_t(j)];
            if (d < bd) {
                bd = d;
                best = j;
            }
        }
        if (best >= 0) {
            float& mm = mem_[size_t(c)][size_t(best)];
            mm = std::min(1.0f, mm + 0.3f);
            pathCur_ = best;
        }
    }
    pathHist_[size_t(pathLen_ % 8)] = pathCur_;
    ++pathLen_;
    return pathCur_;
}

void Engine::touchCircle(float velocity, float pitch) {
    touchPoint(velocity, pitch);
}

void Engine::touchFragment(int i, float velocity, float pitch) {
    if (i < 0 || i >= n_) return;
    fire(i, clampf(velocity, 0.0f, 1.0f), 0, true, pitch, false);
}

int Engine::nearestAwake(float x, float y) const {
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < n_; ++i) {
        if (now_ < p_[i].restUntil) continue;
        const float dx = p_[i].x - x, dy = p_[i].y - y, d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best >= 0 ? best : nearest(x, y);
}

int Engine::nearest(float x, float y) const {
    int best = -1;
    float bd = 1e9f;
    for (int i = 0; i < n_; ++i) {
        const float dx = p_[i].x - x, dy = p_[i].y - y, d = dx * dx + dy * dy;
        if (d < bd) {
            bd = d;
            best = i;
        }
    }
    return best;
}

void Engine::stimulate(int i, float s, int hops, float pitch) {
    if (i < 0 || i >= n_ || s < kMinStimulus) return;
    Particle& P = p_[i];
    if (now_ < P.restUntil) {  // resting: keep the stimulus as charge
        P.charge = std::min(1.5f, P.charge + s);
        P.chargeHops = uint8_t(std::max<int>(P.chargeHops, hops));
        P.chargePitch = pitch;
        return;
    }
    fire(i, s, hops, false, pitch, false);
}

void Engine::schedule(int i, float s, int hops, uint64_t at, float pitch) {
    for (auto& e : queue_)
        if (!e.used) {
            e = Event{ at, s, uint8_t(i), uint8_t(hops), true, pitch };
            queueNext_ = std::min(queueNext_, at);
            return;
        }
    // queue full: the stimulus is dropped
}

void Engine::fire(int i, float s, int hops, bool forced, float pitchOffset, bool reverse, bool pass) {
    if (params.mute) return;
    if (!forced) {
        if (tokens_ < 1.0f) return;  // hit-rate guard
        tokens_ -= 1.0f;
    }
    Particle& P = p_[i];
    startVoice(i, s, pitchOffset, reverse);
    P.act = std::max(P.act, std::min(1.0f, s));
    P.restUntil = now_ + uint64_t(clampf(params.rest, 0.02f, 2.0f) * sr_);
    P.charge = 0.0f;
    if (nHits_ < kHitLog) hits_[nHits_++] = HitInfo{ now_, i, P.x, P.y, s, hops };
    ++totalHits_;

    // pass the hit on: one link, sometimes two, chosen by dice weighted towards the closest
    const float spread = clampf(params.spread, 0.0f, 1.5f) * spScale_;
    if (!pass || hops >= kMaxHops || P.nLinks == 0 || spread <= 0.0f) return;
    const int m = (P.nLinks > 1 && rng_.uniform() < 0.35f * spread) ? 2 : 1;
    const float per = s * spread / float(m);
    if (per < kMinStimulus) return;

    // closer links are likelier, and remembered ones (Memory) up to 4x
    const float memK = 3.0f * clampf(params.memory, 0.0f, 1.0f);
    float w[kMaxLinks], total = 0.0f;
    for (int k = 0; k < P.nLinks; ++k) total += (w[k] = (1.0f + memK * mem_[size_t(i)][P.link[k]]) / (P.linkDist[k] + 0.05f));
    int chosen = -1;
    for (int c = 0; c < m; ++c) {
        float u = rng_.uniform() * total;
        int k = 0;
        while (k < P.nLinks - 1 && u >= w[k]) u -= w[k++];
        if (k == chosen) k = (k + 1) % P.nLinks;
        chosen = k;

        const float d = P.linkDist[k];
        float delaySec = 0.02f + std::min(1.0f, d / 0.6f) * clampf(params.delay, 0.0f, 1.0f) * 0.98f;
        delaySec *= 0.9f + 0.2f * rng_.uniform();
        uint64_t at = now_ + uint64_t(delaySec * sr_);
        if (params.sync && haveStep_ && stepPeriod_ > 0) {
            const uint64_t steps = (at - lastStep_ + stepPeriod_ - 1) / stepPeriod_;
            at = lastStep_ + std::max<uint64_t>(1, steps) * stepPeriod_;
        }
        schedule(P.link[k], per, hops + 1, at, pitchOffset);
        float& mm = mem_[size_t(i)][P.link[k]];
        mm = std::min(1.0f, mm + 0.3f * std::min(1.0f, per));
    }
}

// Remembered routes fade: with Memory 1 over about a minute, with Memory 0 within a second.
void Engine::decayMemory(int from, int to) {
    const float tau = 1.0f + 59.0f * clampf(params.memory, 0.0f, 1.0f);
    const float k = std::exp(-0.25f / tau);
    if (to < 0 || to > n_) to = n_;
    for (int i = from; i < to; ++i)
        for (int j = 0; j < n_; ++j) mem_[size_t(i)][size_t(j)] *= k;
}

void Engine::updateLinks(int from, int to) {
    const int k = std::min(std::clamp(params.reach, 2, kMaxLinks), n_ - 1);
    const float like = clampf(params.likeness, 0.0f, 1.0f);
    const float depth = clampf(params.depth, 0.0f, 1.0f);
    const float memory = clampf(params.memory, 0.0f, 1.0f);
    if (to < 0 || to > n_) to = n_;
    // Two passes per particle: the distances to all others (arithmetic only, from the packed
    // positions), then the k best chosen by comparing the floats' bit patterns as integers (same
    // order as comparing the floats, without float compares, which stall the SSP's pipeline).
    alignas(16) float fdA[kMaxFragments], dA[kMaxFragments];
    for (int i = from; i < to; ++i) {
        Particle& P = p_[i];
        P.nLinks = 0;
        if (k <= 0) continue;
        const float px = P.x, py = P.y, pz = P.z;
        const float* fRow = featDist_[size_t(i)].data();
        const float* mRow = mem_[size_t(i)].data();
        const float memK = 0.12f * memory;
        int j = 0;
#ifdef SCHWARM_NEON
        {
            // four at a time from the packed positions; the square root as reciprocal square root
            // estimate + two Newton steps (relative error ~1e-6; ARMv7 NEON has no square root)
            const float32x4_t vx = vdupq_n_f32(px), vy = vdupq_n_f32(py), vz = vdupq_n_f32(pz);
            const float32x4_t vdepth = vdupq_n_f32(depth), vlike = vdupq_n_f32(like), vmem = vdupq_n_f32(memK);
            const float32x4_t tiny = vdupq_n_f32(1e-30f);
            for (; j < n_; j += 4) {  // up to n_ rounded up to 4: the arrays hold kMaxFragments
                const float32x4_t dx = vsubq_f32(vld1q_f32(px_.data() + j), vx);
                const float32x4_t dy = vsubq_f32(vld1q_f32(py_.data() + j), vy);
                const float32x4_t dz = vmulq_f32(vsubq_f32(vld1q_f32(pz_.data() + j), vz), vdepth);
                const float32x4_t s = vmaxq_f32(vfmaq_f32(vfmaq_f32(vmulq_f32(dx, dx), dy, dy), dz, dz), tiny);
                float32x4_t r = vrsqrteq_f32(s);
                r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(s, r), r));
                r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(s, r), r));
                const float32x4_t fd = vmulq_f32(s, r);  // s * 1/sqrt(s); 0 stays (almost) 0
                vst1q_f32(fdA + j, fd);
                vst1q_f32(dA + j, vmlsq_f32(vfmaq_f32(fd, vlike, vld1q_f32(fRow + j)), vmem, vld1q_f32(mRow + j)));
            }
        }
#endif
        for (; j < n_; ++j) {
            const float dx = px_[size_t(j)] - px, dy = py_[size_t(j)] - py, dz = (pz_[size_t(j)] - pz) * depth;
            const float fd = std::sqrt(dx * dx + dy * dy + dz * dz);
            fdA[j] = fd;
            dA[j] = fd + like * fRow[j] - memK * mRow[j];
        }
        int32_t bestK[kMaxLinks];
        int bestI[kMaxLinks], cnt = 0;
        int32_t nk = INT32_MAX;  // the nearest: fd >= 0, so its bits order like the float
        int nearest = -1;
        for (int j = 0; j < n_; ++j) {
            if (j == i) continue;
            int32_t fk, dk;
            std::memcpy(&fk, fdA + j, 4);
            std::memcpy(&dk, dA + j, 4);
            if (fk < nk) {
                nk = fk;
                nearest = j;
            }
            dk ^= (dk >> 31) & 0x7fffffff;  // negative floats: reversed, below the positive ones
            if (cnt == k && dk >= bestK[k - 1]) continue;
            int pos = cnt < k ? cnt++ : k - 1;
            while (pos > 0 && bestK[pos - 1] > dk) {
                bestK[pos] = bestK[pos - 1];
                bestI[pos] = bestI[pos - 1];
                --pos;
            }
            bestK[pos] = dk;
            bestI[pos] = j;
        }
        if (nearest >= 0) {
            P.nearest = uint8_t(nearest);
            P.nearestDist = fdA[nearest];
        }
        for (int c = 0; c < cnt; ++c) {
            P.link[c] = uint8_t(bestI[c]);
            P.linkDist[c] = fdA[bestI[c]];
        }
        P.nLinks = cnt;
    }
}

// ---------------------------------------------------------------- control

void Engine::controlTick() {
    const float dt = 1.0f / 120.0f;
    if (n_ > 0) {  // the swarm's middle and spread across, for panning (eased)
        float m = 0.0f, q = 0.0f;
        for (int i = 0; i < n_; ++i) m += p_[i].x;
        m /= float(n_);
        for (int i = 0; i < n_; ++i) q += (p_[i].x - m) * (p_[i].x - m);
        const float sd = std::max(0.04f, std::sqrt(q / float(n_)));
        panMid_ += (m - panMid_) * 0.05f;
        panSpread_ += (sd - panSpread_) * 0.05f;
    }
    tokens_ = std::min(float(kMaxHitsPerSecond), tokens_ + float(kMaxHitsPerSecond) * dt);
    // what the last tick left (only when chunks are longer than 1/ctlSlices_ of a tick)
    if (motionCursor_ < n_) moveParticles(motionCursor_, n_);
    if (linkCursor_ < linkEnd_) updateLinks(linkCursor_, linkEnd_);
    stepMotion(dt);  // sets mf_; the particles move in controlSlice(), this chunk and the next ones
    motionCursor_ = 0;
    // links: each particle every 4th tick (30 a second) and memory: each row every 30th tick
    // (every 0.25 s); the links in slices too
    {
        ctlCount_ = (ctlCount_ + 1) % 60;  // 60: a multiple of 4 and 30
        const int q = ctlCount_ % 4, r = ctlCount_ % 30;
        linkCursor_ = q * n_ / 4;
        linkEnd_ = (q + 1) * n_ / 4;
        decayMemory(r * n_ / 30, (r + 1) * n_ / 30);
    }

    const float actDecay = std::exp(-dt / 0.25f), chargeLeak = std::exp(-dt / 0.4f);
    const float sizeCoef = 1.0f - std::exp(-dt / 0.08f), borrowDecay = std::exp(-dt / 0.15f);
    const float swell = clampf(params.swell, 0.0f, 1.0f) * sScale_;
    pointHeat_ *= std::exp(-dt / 0.3f);
    for (int i = 0; i < n_; ++i) {
        Particle& P = p_[i];
        P.act *= actDecay;
        P.borrowAmt *= borrowDecay;
        const float target = std::min(2.25f, 1.0f + swell * (0.3f + 0.9f * P.act));
        P.size += (target - P.size) * sizeCoef;
        P.charge *= chargeLeak;
        if (now_ >= P.restUntil && P.charge >= 0.3f) {  // rest over: stored charge fires
            const float c = std::min(P.charge, 1.0f);
            P.charge = 0.0f;
            fire(i, c, P.chargeHops, false, P.chargePitch, false);
        }
    }
    updateAuto(dt);
}

void Engine::stepMotion(float dt) {
    // Motion sync: the clock's tempo scales the speed (120 bpm = as set), eased over ~0.5 s
    float tempo = 1.0f;
    if (params.motionSync && haveStep_ && stepPeriod_ > 0 && now_ - lastStep_ < 4 * stepPeriod_) {
        const float bpm = 15.0f * sr_ / float(stepPeriod_);  // 16th-note steps
        tempo = clampf(bpm / 120.0f, 0.25f, 4.0f);
    }
    tempoScale_ += (tempo - tempoScale_) * (1.0f - std::exp(-dt / 0.5f));
    motionTime_ += double(dt * clampf(params.rate, 0.15f, 3.0f) * tempoScale_);

    const int want = std::clamp(params.autoOn && autoPattern_ >= 0 ? autoPattern_ : params.pattern, 0, kPatterns - 1);
    if (want != patTo_) {
        patFrom_ = patTo_;
        patTo_ = want;
        blend_ = 0.0f;
    }
    blend_ = std::min(1.0f, blend_ + dt / 2.0f);
    if (blend_ >= 1.0f) patFrom_ = patTo_;  // blend done: one pattern to work out, not two
    // everything the particles' step needs, fixed for this tick
    MotionFrame& m = mf_;
    m.dt = dt;
    m.from = patFrom_;
    m.to = patTo_;
    m.one = patFrom_ == patTo_;
    m.b = smoothstep(blend_);
    m.t = float(motionTime_);
    m.motion = clampf(params.motion * mScale_, 0.0f, 1.0f);
    m.ax = clampf(params.attrX, 0.0f, 1.0f);
    m.ay = clampf(params.attrY, 0.0f, 1.0f);
    m.radius = clampf(params.radius, 0.02f, 0.6f);
    m.az = clampf(params.attrZ, 0.0f, 1.0f);
    m.pull = clampf(params.pull, 0.0f, 1.0f);
    m.dScale = clampf(params.depth, 0.0f, 1.0f);
    m.damp = std::pow(0.88f, dt * 120.0f);
    m.merge = pull_;
}

void Engine::controlSlice() {
    if (motionCursor_ < n_) {
        const int to = std::min(n_, motionCursor_ + (n_ + ctlSlices_ - 1) / ctlSlices_);
        moveParticles(motionCursor_, to);
        motionCursor_ = to;
    }
    if (linkCursor_ < linkEnd_) {
        const int to = std::min(linkEnd_, linkCursor_ + (n_ / 4 + ctlSlices_ - 1) / ctlSlices_);
        updateLinks(linkCursor_, to);
        linkCursor_ = to;
    }
}

void Engine::moveParticles(int from, int to) {
    const MotionFrame& m = mf_;
    const float dt = m.dt, b = m.b, t = m.t, motion = m.motion, ax = m.ax, ay = m.ay, az = m.az;
    const float radius = m.radius, pull = m.pull, dScale = m.dScale, damp = m.damp, maxSpeed = 0.8f;
    const bool onePattern = m.one;
    to = std::min(to, n_);
    for (int i = from; i < to; ++i) {
        Particle& P = p_[i];
        const auto& f = pack_->fragments[i];
        float fx, fy, tx, ty;
        patternPos(m.to, i, n_, f.homeX, f.homeY, t, ax, ay, tx, ty);
        if (onePattern) fx = tx, fy = ty;
        else patternPos(m.from, i, n_, f.homeX, f.homeY, t, ax, ay, fx, fy);
        float gx = f.homeX + ((fx + (tx - fx) * b) - f.homeX) * motion;
        float gy = f.homeY + ((fy + (ty - fy) * b) - f.homeY) * motion;
        const float hz = homeZ_[i];
        const float tz = patternZ(m.to, i, n_, hz, t, tx, ty, ax, ay);
        const float fz = onePattern ? tz : patternZ(m.from, i, n_, hz, t, fx, fy, ax, ay);
        float gz = hz + ((fz + (tz - fz) * b) - hz) * motion;
        gx += (ax - gx) * m.merge;  // merging: the swarm gathers at the attractor
        gy += (ay - gy) * m.merge;
        gz += (az - gz) * m.merge;
        // gravity of the play point: full pull inside its radius, fading out to twice it (3D)
        if (pull > 0.0f) {
            const float dx = P.x - ax, dy = P.y - ay, dz = (P.z - az) * dScale;
            const float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < 4.0f * radius * radius) {
                const float k = pull * smoothstep(2.0f - std::sqrt(d2) / radius);
                gx += (ax - gx) * k;
                gy += (ay - gy) * k;
                gz += (az - gz) * k;
            }
        }
        P.vz = (P.vz + (gz - P.z) * 16.0f * dt) * damp;
        P.z = clampf(P.z + P.vz * dt, 0.0f, 1.0f);
        P.vx = (P.vx + (gx - P.x) * 16.0f * dt) * damp;
        P.vy = (P.vy + (gy - P.y) * 16.0f * dt) * damp;
        const float sp = std::sqrt(P.vx * P.vx + P.vy * P.vy);
        if (sp > maxSpeed) {
            P.vx *= maxSpeed / sp;
            P.vy *= maxSpeed / sp;
        }
        P.x = clampf(P.x + P.vx * dt, 0.02f, 0.98f);
        P.y = clampf(P.y + P.vy * dt, 0.02f, 0.98f);
        px_[size_t(i)] = P.x, py_[size_t(i)] = P.y, pz_[size_t(i)] = P.z;
    }
}

// ---------------------------------------------------------------- autonomous

void Engine::clockStep() {
    if (haveStep_) {
        const uint64_t per = now_ - lastStep_;
        if (per > 0 && per < uint64_t(2.0f * sr_)) stepPeriod_ = per;
    }
    lastStep_ = now_;
    haveStep_ = true;
    if (!params.autoOn || n_ == 0) return;
    const int bars = std::clamp(params.phraseBars, 1, 16);
    if (wantNext_ || (!params.hold && stepInPhrase_ >= bars * kPhraseSteps)) {
        advancePhrase();
        stepInPhrase_ = 0;
        wantNext_ = false;
    }
    playStep();
    ++stepInPhrase_;
}

void Engine::playStep() {
    const int step = stepInPhrase_ % kPhraseSteps;
    const auto& st = phrase_.steps[step];
    if (!st.on) return;
    if (state_ == State::Returning && step % 4 != 0) return;  // returning: only on the beat
    // the nearest particle that is not resting: a repeated step moves on to the neighbours
    // instead of playing the same fragment every time
    const int i = nearestAwake(st.x, st.y);
    if (i < 0) return;
    float offset = 0.0f;
    if (phrase_.pitchSet == 1) {
        const float set[3] = { 0.0f, 12.0f, -12.0f };
        offset = set[rng_.next() % 3];
    } else if (phrase_.pitchSet == 2) {
        offset = (rng_.next() & 1) ? 7.0f : 0.0f;
    }
    fire(i, st.vel * clampf(params.velocity, 0.0f, 1.0f), 0, true, offset, phrase_.reverse);
}

void Engine::nextPhrase() {
    wantNext_ = true;
}

Engine::Phrase Engine::makePhrase() {
    Phrase ph;
    float axs[4], ays[4];
    const int nA = 2 + int(autoRng_.next() % 3);
    for (int a = 0; a < nA; ++a) {
        axs[a] = 0.1f + 0.8f * autoRng_.uniform();
        ays[a] = 0.1f + 0.8f * autoRng_.uniform();
    }
    const float density = 0.2f + 0.5f * autoRng_.uniform();
    int on = 0;
    float mx = 0, my = 0;
    for (int s = 0; s < kPhraseSteps; ++s) {
        auto& st = ph.steps[s];
        st.on = s == 0 || autoRng_.uniform() < density;
        const int a = int(autoRng_.next() % uint32_t(nA));
        st.x = clampf(axs[a] + (autoRng_.uniform() - 0.5f) * 0.1f, 0.0f, 1.0f);
        st.y = clampf(ays[a] + (autoRng_.uniform() - 0.5f) * 0.1f, 0.0f, 1.0f);
        st.vel = std::min(1.0f, 0.55f + 0.35f * autoRng_.uniform() + (s % 4 == 0 ? 0.1f : 0.0f));
        if (st.on) {
            ++on;
            mx += st.x;
            my += st.y;
        }
    }
    ph.reverse = autoRng_.uniform() < 0.25f;
    ph.pitchSet = int(autoRng_.next() % 3);
    ph.stretchScale = 0.3f + 0.7f * autoRng_.uniform();
    mx /= float(on);
    my /= float(on);
    float spread = 0.0f;
    for (const auto& st : ph.steps)
        if (st.on) spread += std::sqrt((st.x - mx) * (st.x - mx) + (st.y - my) * (st.y - my));
    spread = std::min(1.0f, 2.0f * spread / float(on));
    ph.desc = { float(on) / float(kPhraseSteps), mx, my, spread, float(ph.pitchSet) / 2.0f, ph.reverse ? 1.0f : 0.0f,
                ph.stretchScale };
    return ph;
}

float Engine::descDistance(const std::array<float, 7>& a, const std::array<float, 7>& b) {
    float s = 0.0f;
    for (size_t k = 0; k < a.size(); ++k) s += (a[k] - b[k]) * (a[k] - b[k]);
    return std::sqrt(s / float(a.size()));
}

// Picks the candidate least like the recent phrases, as long as it is not too far from the current one.
void Engine::advancePhrase() {
    Phrase best{};
    float bestScore = -1e9f;
    for (int c = 0; c < kCandidates; ++c) {
        Phrase cand = makePhrase();
        float novelty = 1.0f;
        for (int h = 0; h < nHistory_; ++h) novelty = std::min(novelty, descDistance(cand.desc, history_[h]));
        const float change = phraseIndex_ > 0 ? descDistance(cand.desc, phrase_.desc) : 0.0f;
        // Explore: 0 = the candidate nearest the current phrase, 1 = the one least like the recent ones
        const float e = clampf(params.explore, 0.0f, 1.0f);
        const float score = e * novelty - (1.0f - e) * change - std::max(0.0f, change - 0.6f) * 2.0f * (1.0f - e);
        if (score > bestScore) {
            bestScore = score;
            best = cand;
        }
    }
    if (phraseIndex_ > 0) {
        history_[historyPos_] = phrase_.desc;
        historyPos_ = (historyPos_ + 1) % kHistory;
        nHistory_ = std::min(nHistory_ + 1, kHistory);
    }
    phrase_ = best;
    ++phraseIndex_;
    pickAutoPattern();
}

// Auto picks the swarm's movement from the state it is in: spread-out patterns while apart, gathering
// ones while merging, the base pattern (Pattern) on the way back. Explore: how often it leaves the
// base and how far it wanders (low = mostly the base and neighbours of it).
void Engine::pickAutoPattern() {
    static const int kSpread[] = { P_SCATTER, P_LATTICE, P_LANES, P_SPLIT, P_RAIN, P_COLUMNS, P_WEAVE, P_SHEAR, P_TIDE, P_MIRROR };
    static const int kGather[] = { P_CLUSTERS, P_BLOB, P_VORTEX, P_SPIRAL, P_PULSE, P_PLANETS, P_TANGLE, P_BREATHE };
    static const int kFlow[] = { P_ORBIT, P_SWIRL, P_RING, P_PENDULUM, P_SNAKE, P_TIDE, P_BREATHE };
    const int base = std::clamp(params.pattern, 0, kPatterns - 1);
    const float explore = clampf(params.explore, 0.0f, 1.0f);
    if (state_ == State::Returning || autoRng_.uniform() > 0.25f + 0.75f * explore) {
        autoPattern_ = base;
        return;
    }
    const int* set = kFlow;
    int n = int(sizeof(kFlow) / sizeof(int));
    if (state_ == State::Merging) set = kGather, n = int(sizeof(kGather) / sizeof(int));
    else if (autoRng_.uniform() < 0.5f) set = kSpread, n = int(sizeof(kSpread) / sizeof(int));
    for (int tries = 0; tries < 6; ++tries) {
        const int p = set[autoRng_.next() % uint32_t(n)];
        bool recent = p == autoPattern_;
        for (int r : recentPat_) recent |= r == p;
        if (recent && tries < 5) continue;
        recentPat_[2] = recentPat_[1];
        recentPat_[1] = recentPat_[0];
        recentPat_[0] = p;
        autoPattern_ = p;
        return;
    }
}

void Engine::restoreAuto(uint32_t seed, uint32_t count) {
    autoSeed_ = seed;
    autoRng_.seed(seed * 2654435761u + 0x9E37u);
    nHistory_ = historyPos_ = 0;
    phraseIndex_ = 0;
    phrase_ = Phrase{};
    stepInPhrase_ = 0;
    const uint32_t n = std::min<uint32_t>(std::max<uint32_t>(count, 1), 4096);
    for (uint32_t i = 0; i < n; ++i) advancePhrase();
}

// Energy is spent by sound and recovers in quiet; it moves the swarm between three states.
void Engine::updateAuto(float dt) {
    const float rate = float(totalHits_ - lastTotalHits_) / dt;
    lastTotalHits_ = totalHits_;
    hitShort_ += (rate - hitShort_) * (1.0f - std::exp(-dt / 0.5f));
    hitLong_ += (rate - hitLong_) * (1.0f - std::exp(-dt / 4.0f));

    int voices = 0, grains = 0;
    float borrow = 0.0f;
    for (const auto& v : voices_) {
        if (!v.on || v.fading) continue;
        ++voices;
        borrow += v.share;
        for (const auto& g : v.grains) grains += g.on;
    }
    // measured against the 0.2 voice count (16), so more voices do not change how fast energy drains
    const float work = float(voices) / 16.0f * 0.6f + float(grains) / (16.0f * kGrains) * 0.4f +
                       (voices ? borrow / float(voices) : 0.0f) * 0.3f;
    // spent by work above a quiet baseline, recovered by everything below full load
    // merging is expensive in itself, so it always ends; returning rests
    const float mergeCost = state_ == State::Merging ? 0.05f : 0.0f;
    energy_ = clampf(energy_ + dt * (-0.15f * std::max(0.0f, work - 0.25f) - mergeCost +
                                     0.06f * (1.0f - std::min(1.0f, work))),
                     0.0f, 1.0f);

    stateTime_ += dt;
    if (params.autoOn && state_ != patState_) {
        patState_ = state_;
        pickAutoPattern();
    }
    if (params.autoOn) {
        switch (state_) {
            case State::Apart:
                if (energy_ > 0.7f && hitShort_ > hitLong_ * 1.1f && stateTime_ > 2.0f) {
                    state_ = State::Merging;
                    stateTime_ = 0.0f;
                }
                break;
            case State::Merging:
                if ((energy_ < 0.25f && stateTime_ > 2.0f) || stateTime_ > 60.0f) {  // 60 s: safety cap
                    state_ = State::Returning;
                    stateTime_ = 0.0f;
                }
                break;
            case State::Returning:  // 20 s cap: a steady stream of outside touches keeps energy down for good
                if ((energy_ > 0.65f && stateTime_ > 3.0f) || stateTime_ > 20.0f) {
                    state_ = State::Apart;
                    stateTime_ = 0.0f;
                }
                break;
        }
    }

    // motion, swell, borrow, stretch and spread scales and pull to the centre, per state
    float m = 1, s = 1, b = 1, t = 1, sp = 1, pull = 0;
    if (params.autoOn) {
        switch (state_) {
            case State::Apart: m = 0.5f, s = 0.3f, b = 0.2f, t = 0.5f, sp = 0.8f, pull = 0.0f; break;
            case State::Merging: m = 1.0f, s = 1.0f, b = 1.0f, t = 1.0f, sp = 1.0f, pull = 0.35f; break;
            case State::Returning: m = 0.15f, s = 0.0f, b = 0.0f, t = 0.2f, sp = 0.4f, pull = 0.0f; break;
        }
    }
    spScale_ = sp;  // applied per hit, no smoothing needed
    const float c = 1.0f - std::exp(-dt / 1.5f);
    mScale_ += (m - mScale_) * c;
    sScale_ += (s - sScale_) * c;
    bScale_ += (b - bScale_) * c;
    tScale_ += (t - tScale_) * c;
    pull_ += (pull - pull_) * c;
}

// ---------------------------------------------------------------- snapshot

void Engine::snapshot(Snapshot& s) const {
    s.n = n_;
    s.nBorrows = 0;
    s.nLinks = n_ > 0 ? p_[0].nLinks : 0;
    for (int i = 0; i < n_; ++i) {
        const Particle& P = p_[i];
        s.x[i] = P.x;
        s.z[i] = P.z;
        s.y[i] = P.y;
        s.size[i] = P.size;
        s.act[i] = P.act;
        for (int k = 0; k < kMaxLinks; ++k) s.links[i][k] = k < P.nLinks ? P.link[k] : uint8_t(i);
        if (P.borrowAmt > 0.02f && s.nBorrows < kVoices)
            s.borrows[s.nBorrows++] = Snapshot::Borrow{ P.borrowFrom, uint8_t(i), P.borrowAmt };
    }
    s.attrX = params.attrX;
    s.attrY = params.attrY;
    s.radius = params.radius;
    s.energy = energy_;
    s.state = int(state_);
    s.phraseStep = stepInPhrase_ % kPhraseSteps;
    s.phraseIndex = phraseIndex_;
    s.activeVoices = activeVoices();
    s.autoOn = params.autoOn;
    s.hold = params.hold;
    s.pattern = patTo_;
    s.patternFrom = patFrom_;
    s.blend = blend_;
    s.mode = params.mode;
    s.tempo = tempoScale_;
    s.depth = params.depth;
    s.attrZ = params.attrZ;
    s.pointHeat = pointHeat_;
    {
        float st = 0.0f, mx = 0.0f;
        int c = 0;
        for (const auto& v : voices_)
            if (v.on && !v.fading) {
                st += v.stretchSm;
                mx += v.mix;
                ++c;
            }
        s.stretchNow = c ? st / float(c) : 1.0f;
        s.mixNow = c ? mx / float(c) : 0.0f;
    }
}

}  // namespace schwarm
