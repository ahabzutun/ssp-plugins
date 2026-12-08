// The per-peak maths of FastMath.h, four at a time (NEON) and without branches, over arrays.
// On the A17 a float compare that decides a branch, and a float <-> int move, stall the pipeline;
// the scalar versions are full of both. Same accuracy as FastMath.h (divisions: reciprocal
// estimate and two Newton steps, ~1e-7). Without NEON the scalar versions run one by one.
#pragma once

#include "veya/FastMath.h"

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define VEYA_NEON 1
#endif

namespace veya::fast {

#ifdef VEYA_NEON
inline float32x4_t recip4(float32x4_t x) {
    float32x4_t r = vrecpeq_f32(x);
    r = vmulq_f32(vrecpsq_f32(x, r), r);
    return vmulq_f32(vrecpsq_f32(x, r), r);
}

inline float32x4_t atan2_4(float32x4_t y, float32x4_t x) {
    const float32x4_t zero = vdupq_n_f32(0.0f);
    const float32x4_t ax = vabsq_f32(x), ay = vabsq_f32(y);
    const float32x4_t mx = vmaxq_f32(ax, ay), mn = vminq_f32(ax, ay);
    const float32x4_t z = vmulq_f32(mn, recip4(vmaxq_f32(mx, vdupq_n_f32(1e-30f))));  // 0 / 0 -> 0
    const float32x4_t z2 = vmulq_f32(z, z);
    float32x4_t p = vmlaq_n_f32(vdupq_n_f32(-0.08513300f), z2, 0.02083510f);
    p = vmlaq_f32(vdupq_n_f32(0.18014100f), z2, p);
    p = vmlaq_f32(vdupq_n_f32(-0.33029950f), z2, p);
    p = vmlaq_f32(vdupq_n_f32(0.99986600f), z2, p);
    float32x4_t a = vmulq_f32(z, p);
    a = vbslq_f32(vcgtq_f32(ay, ax), vsubq_f32(vdupq_n_f32(kHalfPi), a), a);
    a = vbslq_f32(vcltq_f32(x, zero), vsubq_f32(vdupq_n_f32(kPi), a), a);
    return vbslq_f32(vcltq_f32(y, zero), vnegq_f32(a), a);
}

inline float32x4_t log2_4(float32x4_t x) {  // x > 0
    const uint32x4_t b = vreinterpretq_u32_f32(x);
    int32x4_t e = vsubq_s32(vreinterpretq_s32_u32(vshrq_n_u32(b, 23)), vdupq_n_s32(127));
    float32x4_t m = vreinterpretq_f32_u32(vorrq_u32(vandq_u32(b, vdupq_n_u32(0x007fffffu)), vdupq_n_u32(0x3f800000u)));
    const uint32x4_t big = vcgtq_f32(m, vdupq_n_f32(1.41421356f));  // into [sqrt(1/2), sqrt(2))
    m = vbslq_f32(big, vmulq_n_f32(m, 0.5f), m);
    e = vsubq_s32(e, vreinterpretq_s32_u32(big));  // big lanes are -1: e + 1
    const float32x4_t one = vdupq_n_f32(1.0f);
    const float32x4_t u = vmulq_f32(vsubq_f32(m, one), recip4(vaddq_f32(m, one))), u2 = vmulq_f32(u, u);
    float32x4_t p = vmlaq_n_f32(vdupq_n_f32(0.2f), u2, 0.14285714f);
    p = vmlaq_f32(vdupq_n_f32(0.33333333f), u2, p);
    p = vmlaq_f32(one, u2, p);
    return vmlaq_f32(vcvtq_f32_s32(e), vmulq_n_f32(u, 2.88539008f), p);
}

inline float32x4_t exp2_4(float32x4_t x) {
    x = vminq_f32(vmaxq_f32(x, vdupq_n_f32(-126.0f)), vdupq_n_f32(127.0f));
    int32x4_t i = vcvtq_s32_f32(x);  // toward zero
    i = vaddq_s32(i, vreinterpretq_s32_u32(vcgtq_f32(vcvtq_f32_s32(i), x)));  // floor: -1 where it went up
    const float32x4_t f = vsubq_f32(x, vcvtq_f32_s32(i));                      // [0, 1)
    float32x4_t p = vmlaq_n_f32(vdupq_n_f32(0.00133336f), f, 0.00015403f);
    p = vmlaq_f32(vdupq_n_f32(0.00961813f), f, p);
    p = vmlaq_f32(vdupq_n_f32(0.05550411f), f, p);
    p = vmlaq_f32(vdupq_n_f32(0.24022651f), f, p);
    p = vmlaq_f32(vdupq_n_f32(0.69314718f), f, p);
    p = vmlaq_f32(vdupq_n_f32(1.0f), f, p);
    return vmulq_f32(vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(i, vdupq_n_s32(127)), 23)), p);
}

inline void sincos_4(float32x4_t a, float32x4_t& s, float32x4_t& c) {  // a in [-pi, pi]
    const uint32x4_t hi = vcgtq_f32(a, vdupq_n_f32(kHalfPi)), lo = vcltq_f32(a, vdupq_n_f32(-kHalfPi));
    a = vbslq_f32(hi, vsubq_f32(vdupq_n_f32(kPi), a), a);
    a = vbslq_f32(lo, vsubq_f32(vdupq_n_f32(-kPi), a), a);
    const float32x4_t sign = vbslq_f32(vorrq_u32(hi, lo), vdupq_n_f32(-1.0f), vdupq_n_f32(1.0f));
    const float32x4_t a2 = vmulq_f32(a, a);
    float32x4_t ps = vmlaq_n_f32(vdupq_n_f32(-0.00019841f), a2, 2.7526e-6f);
    ps = vmlaq_f32(vdupq_n_f32(0.00833333f), a2, ps);
    ps = vmlaq_f32(vdupq_n_f32(-0.16666667f), a2, ps);
    ps = vmlaq_f32(vdupq_n_f32(1.0f), a2, ps);
    s = vmulq_f32(a, ps);
    float32x4_t pc = vmlaq_n_f32(vdupq_n_f32(2.4802e-5f), a2, -2.7114e-7f);
    pc = vmlaq_f32(vdupq_n_f32(-0.00138889f), a2, pc);
    pc = vmlaq_f32(vdupq_n_f32(0.04166667f), a2, pc);
    pc = vmlaq_f32(vdupq_n_f32(-0.5f), a2, pc);
    pc = vmlaq_f32(vdupq_n_f32(1.0f), a2, pc);
    c = vmulq_f32(sign, pc);
}

// a - 2 pi round(a / 2 pi)
inline float32x4_t wrapPi_4(float32x4_t a) {
    float32x4_t t = vmulq_n_f32(a, 1.0f / (2.0f * kPi));
    t = vaddq_f32(t, vbslq_f32(vcltq_f32(t, vdupq_n_f32(0.0f)), vdupq_n_f32(-0.5f), vdupq_n_f32(0.5f)));
    return vmlsq_n_f32(a, vcvtq_f32_s32(vcvtq_s32_f32(t)), 2.0f * kPi);
}
#endif

// over arrays of n
inline void exp2N(const float* x, float* out, int n) {
    int i = 0;
#ifdef VEYA_NEON
    for (; i + 4 <= n; i += 4) vst1q_f32(out + i, exp2_4(vld1q_f32(x + i)));
#endif
    for (; i < n; ++i) out[i] = exp2(x[i]);
}

inline void sincosN(const float* a, float* s, float* c, int n) {
    int i = 0;
#ifdef VEYA_NEON
    for (; i + 4 <= n; i += 4) {
        float32x4_t sv, cv;
        sincos_4(vld1q_f32(a + i), sv, cv);
        vst1q_f32(s + i, sv);
        vst1q_f32(c + i, cv);
    }
#endif
    for (; i < n; ++i) sincos(a[i], s[i], c[i]);
}

}  // namespace veya::fast
