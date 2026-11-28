// F4: four floats processed together, one per quad channel (lane 0..3 = FL FR RL RR).
//
// On the SSP (ARMv7, NEON) and on Apple silicon (AArch64) this is one float32x4_t register, so every
// operation handles all four channels in one instruction. Elsewhere (x86 desktop builds) it falls back
// to plain scalar code with the same results, so tests run anywhere.
//
// Only what Thrum needs: arithmetic, min/max/abs, compare + select, the two lane swaps used for
// linking, a 4x4 transpose between planar buffers and frames, and fast log2 / exp2.
#pragma once

#include <cstdint>
#include <cstring>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define THRUM_NEON 1
#else
#define THRUM_NEON 0
#endif

namespace thrum {

#if THRUM_NEON

struct F4 {
    float32x4_t v;
};
struct M4 {  // per-lane mask from a comparison
    uint32x4_t v;
};

inline F4 splat(float x) { return { vdupq_n_f32(x) }; }
inline F4 load(const float* p) { return { vld1q_f32(p) }; }
inline void store(float* p, F4 a) { vst1q_f32(p, a.v); }
inline F4 operator+(F4 a, F4 b) { return { vaddq_f32(a.v, b.v) }; }
inline F4 operator-(F4 a, F4 b) { return { vsubq_f32(a.v, b.v) }; }
inline F4 operator*(F4 a, F4 b) { return { vmulq_f32(a.v, b.v) }; }
inline F4 mla(F4 acc, F4 a, F4 b) { return { vmlaq_f32(acc.v, a.v, b.v) }; }  // acc + a*b
inline F4 vmin(F4 a, F4 b) { return { vminq_f32(a.v, b.v) }; }
inline F4 vmax(F4 a, F4 b) { return { vmaxq_f32(a.v, b.v) }; }
inline F4 vabs(F4 a) { return { vabsq_f32(a.v) }; }
inline M4 operator>(F4 a, F4 b) { return { vcgtq_f32(a.v, b.v) }; }
inline F4 select(M4 m, F4 a, F4 b) { return { vbslq_f32(m.v, a.v, b.v) }; }  // m ? a : b
// lanes 0<->1, 2<->3 (front pair, rear pair)
inline F4 swapPairs(F4 a) { return { vrev64q_f32(a.v) }; }
// lanes 0<->2, 1<->3 (left side, right side)
inline F4 swapHalves(F4 a) { return { vcombine_f32(vget_high_f32(a.v), vget_low_f32(a.v)) }; }
inline float lane(F4 a, int i) {
    float t[4];
    vst1q_f32(t, a.v);
    return t[i];
}

// 4 rows (one per channel, 4 samples each) <-> 4 frames (one per sample, 4 channels each).
// The transpose is its own inverse.
inline void transpose(F4& r0, F4& r1, F4& r2, F4& r3) {
    const float32x4x2_t a = vtrnq_f32(r0.v, r1.v);  // [a0 b0 a2 b2] [a1 b1 a3 b3]
    const float32x4x2_t b = vtrnq_f32(r2.v, r3.v);  // [c0 d0 c2 d2] [c1 d1 c3 d3]
    r0.v = vcombine_f32(vget_low_f32(a.val[0]), vget_low_f32(b.val[0]));
    r1.v = vcombine_f32(vget_low_f32(a.val[1]), vget_low_f32(b.val[1]));
    r2.v = vcombine_f32(vget_high_f32(a.val[0]), vget_high_f32(b.val[0]));
    r3.v = vcombine_f32(vget_high_f32(a.val[1]), vget_high_f32(b.val[1]));
}

// log2 for x > 0 (callers clamp to a floor first). Exponent from the bits, mantissa in [1, 2)
// through a 4th-order polynomial for ln(m), scaled: error below 2e-4 (well under 0.001 dB).
inline F4 log2f4(F4 x) {
    const int32x4_t bits = vreinterpretq_s32_f32(x.v);
    const float32x4_t e = vcvtq_f32_s32(vsubq_s32(vshrq_n_s32(bits, 23), vdupq_n_s32(127)));
    const float32x4_t m = vreinterpretq_f32_s32(
        vorrq_s32(vandq_s32(bits, vdupq_n_s32(0x007fffff)), vdupq_n_s32(0x3f800000)));
    float32x4_t p = vdupq_n_f32(-0.056570851f);
    p = vmlaq_f32(vdupq_n_f32(0.44717955f), p, m);
    p = vmlaq_f32(vdupq_n_f32(-1.4699568f), p, m);
    p = vmlaq_f32(vdupq_n_f32(2.8212026f), p, m);
    p = vmlaq_f32(vdupq_n_f32(-1.7417939f), p, m);  // ln(m)
    return { vmlaq_f32(e, p, vdupq_n_f32(1.44269504f)) };
}

// 2^x for x in [-126, 126] (clamped). Integer part into the exponent bits, fraction through a
// 5th-order polynomial: relative error below 2e-6.
inline F4 exp2f4(F4 x) {
    float32x4_t c = vmaxq_f32(vminq_f32(x.v, vdupq_n_f32(126.0f)), vdupq_n_f32(-126.0f));
    int32x4_t i = vcvtq_s32_f32(c);  // truncates toward zero
    float32x4_t fi = vcvtq_f32_s32(i);
    const uint32x4_t over = vcgtq_f32(fi, c);  // negative non-integers: floor = trunc - 1
    i = vsubq_s32(i, vreinterpretq_s32_u32(vandq_u32(over, vdupq_n_u32(1))));
    fi = vcvtq_f32_s32(i);
    const float32x4_t f = vsubq_f32(c, fi);  // [0, 1)
    float32x4_t p = vdupq_n_f32(1.8775767e-3f);
    p = vmlaq_f32(vdupq_n_f32(8.9893397e-3f), p, f);
    p = vmlaq_f32(vdupq_n_f32(5.5826318e-2f), p, f);
    p = vmlaq_f32(vdupq_n_f32(2.4015361e-1f), p, f);
    p = vmlaq_f32(vdupq_n_f32(6.9315308e-1f), p, f);
    p = vmlaq_f32(vdupq_n_f32(9.9999994e-1f), p, f);
    const int32x4_t r = vaddq_s32(vreinterpretq_s32_f32(p), vshlq_n_s32(i, 23));
    return { vreinterpretq_f32_s32(r) };
}

#else  // scalar fallback

struct F4 {
    float v[4];
};
struct M4 {
    bool v[4];
};

inline F4 splat(float x) { return { { x, x, x, x } }; }
inline F4 load(const float* p) { return { { p[0], p[1], p[2], p[3] } }; }
inline void store(float* p, F4 a) {
    for (int i = 0; i < 4; ++i) p[i] = a.v[i];
}
#define THRUM_F4_OP(name, expr)          \
    inline F4 name(F4 a, F4 b) {          \
        F4 r;                             \
        for (int i = 0; i < 4; ++i) {     \
            const float x = a.v[i], y = b.v[i]; \
            r.v[i] = (expr);              \
        }                                 \
        return r;                         \
    }
THRUM_F4_OP(operator+, x + y)
THRUM_F4_OP(operator-, x - y)
THRUM_F4_OP(operator*, x * y)
THRUM_F4_OP(vmin, x < y ? x : y)
THRUM_F4_OP(vmax, x > y ? x : y)
#undef THRUM_F4_OP
inline F4 mla(F4 acc, F4 a, F4 b) { return acc + a * b; }
inline F4 vabs(F4 a) {
    for (auto& x : a.v) x = x < 0.0f ? -x : x;
    return a;
}
inline M4 operator>(F4 a, F4 b) {
    M4 m;
    for (int i = 0; i < 4; ++i) m.v[i] = a.v[i] > b.v[i];
    return m;
}
inline F4 select(M4 m, F4 a, F4 b) {
    F4 r;
    for (int i = 0; i < 4; ++i) r.v[i] = m.v[i] ? a.v[i] : b.v[i];
    return r;
}
inline F4 swapPairs(F4 a) { return { { a.v[1], a.v[0], a.v[3], a.v[2] } }; }
inline F4 swapHalves(F4 a) { return { { a.v[2], a.v[3], a.v[0], a.v[1] } }; }
inline float lane(F4 a, int i) { return a.v[i]; }
inline void transpose(F4& r0, F4& r1, F4& r2, F4& r3) {
    F4* r[4] = { &r0, &r1, &r2, &r3 };
    for (int i = 0; i < 4; ++i)
        for (int j = i + 1; j < 4; ++j) {
            const float t = r[i]->v[j];
            r[i]->v[j] = r[j]->v[i];
            r[j]->v[i] = t;
        }
}
inline F4 log2f4(F4 x) {
    F4 r;
    for (int k = 0; k < 4; ++k) {
        int32_t bits;
        std::memcpy(&bits, &x.v[k], 4);
        const float e = float((bits >> 23) - 127);
        const int32_t mb = (bits & 0x007fffff) | 0x3f800000;
        float m;
        std::memcpy(&m, &mb, 4);
        float p = -0.056570851f;
        p = 0.44717955f + p * m;
        p = -1.4699568f + p * m;
        p = 2.8212026f + p * m;
        p = -1.7417939f + p * m;  // ln(m)
        r.v[k] = e + p * 1.44269504f;
    }
    return r;
}
inline F4 exp2f4(F4 x) {
    F4 r;
    for (int k = 0; k < 4; ++k) {
        float c = x.v[k] > 126.0f ? 126.0f : (x.v[k] < -126.0f ? -126.0f : x.v[k]);
        int32_t i = int32_t(c);
        if (float(i) > c) --i;
        const float f = c - float(i);
        float p = 1.8775767e-3f;
        p = 8.9893397e-3f + p * f;
        p = 5.5826318e-2f + p * f;
        p = 2.4015361e-1f + p * f;
        p = 6.9315308e-1f + p * f;
        p = 9.9999994e-1f + p * f;
        int32_t bits;
        std::memcpy(&bits, &p, 4);
        bits += i * (1 << 23);
        std::memcpy(&r.v[k], &bits, 4);
    }
    return r;
}

#endif

inline F4& operator+=(F4& a, F4 b) { return a = a + b; }

}  // namespace thrum
