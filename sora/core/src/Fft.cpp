#include "sora/Fft.h"

#include <cmath>
#include <cstring>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SORA_NEON 1
#endif

extern "C" {
#include "pffft.h"
}

namespace sora {

Fft::~Fft() { release(); }

void Fft::release() {
    if (setup_) pffft_destroy_setup(static_cast<PFFFT_Setup*>(setup_));
    if (sub_) pffft_destroy_setup(static_cast<PFFFT_Setup*>(sub_));
    freeFloats(work_);
    freeFloats(tw_);
    freeFloats(post_);
    setup_ = sub_ = nullptr;
    work_ = tw_ = post_ = nullptr;
    n_ = m_ = q_ = pw_ = 0;
}

bool Fft::init(int n) {
    release();
    if (n < 128 || (n & (n - 1)) != 0) return false;
    setup_ = pffft_new_setup(n, PFFFT_REAL);
    sub_ = pffft_new_setup(n / 8, PFFFT_COMPLEX);
    if (!setup_ || !sub_) {
        release();
        return false;
    }
    work_ = allocFloats(n);
    n_ = n;
    m_ = n / 2;
    q_ = n / 8;
    pw_ = ((m_ / 2 + 1 + 3) & ~3) + 4;
    tw_ = allocFloats(6 * q_);
    post_ = allocFloats(2 * pw_);
    for (int k = 0; k < q_; ++k)
        for (int j = 1; j <= 3; ++j) {
            const double a = -2.0 * M_PI * double(j * k) / double(m_);
            tw_[(2 * j - 2) * q_ + k] = float(std::cos(a));
            tw_[(2 * j - 1) * q_ + k] = float(std::sin(a));
        }
    for (int k = 0; k <= m_ / 2; ++k) {
        const double a = -2.0 * M_PI * double(k) / double(n);
        post_[k] = float(std::cos(a));
        post_[pw_ + k] = float(std::sin(a));
    }
    return true;
}

void Fft::forward(const float* in, float* out) const {
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(setup_), in, out, work_, PFFFT_FORWARD);
}

void Fft::inverse(const float* in, float* out) const {
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(setup_), in, out, work_, PFFFT_BACKWARD);
}

// ---- split transforms ----

void Fft::fwdGather(const float* x, const float* w, float* d, int j) const {
    float* o = d + 2 * q_ * j;
    const float* s = x + 2 * j;
    if (!w) {
        for (int m = 0; m < q_; ++m) {
            o[2 * m] = s[8 * m];
            o[2 * m + 1] = s[8 * m + 1];
        }
        return;
    }
    const float* ws = w + 2 * j;
#ifdef SORA_NEON
    for (int m = 0; m < q_; m += 2) {  // two pairs per store
        const float32x2_t a = vmul_f32(vld1_f32(s + 8 * m), vld1_f32(ws + 8 * m));
        const float32x2_t b = vmul_f32(vld1_f32(s + 8 * m + 8), vld1_f32(ws + 8 * m + 8));
        vst1q_f32(o + 2 * m, vcombine_f32(a, b));
    }
#else
    for (int m = 0; m < q_; ++m) {
        o[2 * m] = s[8 * m] * ws[8 * m];
        o[2 * m + 1] = s[8 * m + 1] * ws[8 * m + 1];
    }
#endif
}

void Fft::subForward(float* d, int j) const {
    float* p = d + 2 * q_ * j;
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(sub_), p, p, work_, PFFFT_FORWARD);
}

void Fft::subInverse(float* d, int j) const {
    float* p = d + 2 * q_ * j;
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(sub_), p, p, work_, PFFFT_BACKWARD);
}

// Radix-4 decimation in time: Z[k + uQ] = sum_j W_M^{jk} (-i)^{ju} Z_j[k], in place (the four
// points k + jQ in, the same four out).
void Fft::fwdCombine(float* d, int k0, int k1) const {
    const int q = q_;
    const float *c1 = tw_, *s1 = tw_ + q, *c2 = tw_ + 2 * q, *s2 = tw_ + 3 * q, *c3 = tw_ + 4 * q, *s3 = tw_ + 5 * q;
    float *pa = d, *pb = d + 2 * q, *pc = d + 4 * q, *pd = d + 6 * q;
    int k = k0;
#ifdef SORA_NEON
    for (; k + 4 <= k1; k += 4) {
        const float32x4x2_t a = vld2q_f32(pa + 2 * k), b = vld2q_f32(pb + 2 * k);
        const float32x4x2_t c = vld2q_f32(pc + 2 * k), e = vld2q_f32(pd + 2 * k);
        const float32x4_t w1r = vld1q_f32(c1 + k), w1i = vld1q_f32(s1 + k);
        const float32x4_t w2r = vld1q_f32(c2 + k), w2i = vld1q_f32(s2 + k);
        const float32x4_t w3r = vld1q_f32(c3 + k), w3i = vld1q_f32(s3 + k);
        const float32x4_t br = vmlsq_f32(vmulq_f32(b.val[0], w1r), b.val[1], w1i);
        const float32x4_t bi = vmlaq_f32(vmulq_f32(b.val[0], w1i), b.val[1], w1r);
        const float32x4_t cr = vmlsq_f32(vmulq_f32(c.val[0], w2r), c.val[1], w2i);
        const float32x4_t ci = vmlaq_f32(vmulq_f32(c.val[0], w2i), c.val[1], w2r);
        const float32x4_t dr = vmlsq_f32(vmulq_f32(e.val[0], w3r), e.val[1], w3i);
        const float32x4_t di = vmlaq_f32(vmulq_f32(e.val[0], w3i), e.val[1], w3r);
        const float32x4_t s0r = vaddq_f32(a.val[0], cr), s0i = vaddq_f32(a.val[1], ci);
        const float32x4_t s1r = vsubq_f32(a.val[0], cr), s1i = vsubq_f32(a.val[1], ci);
        const float32x4_t s2r = vaddq_f32(br, dr), s2i = vaddq_f32(bi, di);
        const float32x4_t s3r = vsubq_f32(br, dr), s3i = vsubq_f32(bi, di);
        float32x4x2_t o;
        o.val[0] = vaddq_f32(s0r, s2r); o.val[1] = vaddq_f32(s0i, s2i); vst2q_f32(pa + 2 * k, o);
        o.val[0] = vaddq_f32(s1r, s3i); o.val[1] = vsubq_f32(s1i, s3r); vst2q_f32(pb + 2 * k, o);
        o.val[0] = vsubq_f32(s0r, s2r); o.val[1] = vsubq_f32(s0i, s2i); vst2q_f32(pc + 2 * k, o);
        o.val[0] = vsubq_f32(s1r, s3i); o.val[1] = vaddq_f32(s1i, s3r); vst2q_f32(pd + 2 * k, o);
    }
#endif
    for (; k < k1; ++k) {
        const float ar = pa[2 * k], ai = pa[2 * k + 1];
        const float br = pb[2 * k] * c1[k] - pb[2 * k + 1] * s1[k], bi = pb[2 * k] * s1[k] + pb[2 * k + 1] * c1[k];
        const float cr = pc[2 * k] * c2[k] - pc[2 * k + 1] * s2[k], ci = pc[2 * k] * s2[k] + pc[2 * k + 1] * c2[k];
        const float dr = pd[2 * k] * c3[k] - pd[2 * k + 1] * s3[k], di = pd[2 * k] * s3[k] + pd[2 * k + 1] * c3[k];
        const float s0r = ar + cr, s0i = ai + ci, s1r = ar - cr, s1i = ai - ci;
        const float s2r = br + dr, s2i = bi + di, s3r = br - dr, s3i = bi - di;
        pa[2 * k] = s0r + s2r; pa[2 * k + 1] = s0i + s2i;
        pb[2 * k] = s1r + s3i; pb[2 * k + 1] = s1i - s3r;
        pc[2 * k] = s0r - s2r; pc[2 * k + 1] = s0i - s2i;
        pd[2 * k] = s1r - s3i; pd[2 * k + 1] = s1i + s3r;
    }
}

// Radix-4 decimation in frequency (the inverse of fwdCombine, unnormalised), in place:
// Y_j[k] = W_M^{-jk} sum_u i^{ju} Z[k + uQ], stored at k + jQ.
void Fft::invDif(float* d, int k0, int k1) const {
    const int q = q_;
    const float *c1 = tw_, *s1 = tw_ + q, *c2 = tw_ + 2 * q, *s2 = tw_ + 3 * q, *c3 = tw_ + 4 * q, *s3 = tw_ + 5 * q;
    float *pa = d, *pb = d + 2 * q, *pc = d + 4 * q, *pd = d + 6 * q;
    int k = k0;
#ifdef SORA_NEON
    for (; k + 4 <= k1; k += 4) {
        const float32x4x2_t a = vld2q_f32(pa + 2 * k), b = vld2q_f32(pb + 2 * k);
        const float32x4x2_t c = vld2q_f32(pc + 2 * k), e = vld2q_f32(pd + 2 * k);
        const float32x4_t t0r = vaddq_f32(a.val[0], c.val[0]), t0i = vaddq_f32(a.val[1], c.val[1]);
        const float32x4_t t1r = vsubq_f32(a.val[0], c.val[0]), t1i = vsubq_f32(a.val[1], c.val[1]);
        const float32x4_t t2r = vaddq_f32(b.val[0], e.val[0]), t2i = vaddq_f32(b.val[1], e.val[1]);
        const float32x4_t t3r = vsubq_f32(b.val[0], e.val[0]), t3i = vsubq_f32(b.val[1], e.val[1]);
        float32x4x2_t o;
        o.val[0] = vaddq_f32(t0r, t2r); o.val[1] = vaddq_f32(t0i, t2i); vst2q_f32(pa + 2 * k, o);
        // times conj(W): (ur c + ui s, ui c - ur s)
        auto put = [&](float* p, float32x4_t ur, float32x4_t ui, const float* cw, const float* sw) {
            const float32x4_t wr = vld1q_f32(cw + k), wi = vld1q_f32(sw + k);
            float32x4x2_t r;
            r.val[0] = vmlaq_f32(vmulq_f32(ur, wr), ui, wi);
            r.val[1] = vmlsq_f32(vmulq_f32(ui, wr), ur, wi);
            vst2q_f32(p + 2 * k, r);
        };
        put(pb, vsubq_f32(t1r, t3i), vaddq_f32(t1i, t3r), c1, s1);
        put(pc, vsubq_f32(t0r, t2r), vsubq_f32(t0i, t2i), c2, s2);
        put(pd, vaddq_f32(t1r, t3i), vsubq_f32(t1i, t3r), c3, s3);
    }
#endif
    for (; k < k1; ++k) {
        const float ar = pa[2 * k], ai = pa[2 * k + 1], br = pb[2 * k], bi = pb[2 * k + 1];
        const float cr = pc[2 * k], ci = pc[2 * k + 1], dr = pd[2 * k], di = pd[2 * k + 1];
        const float t0r = ar + cr, t0i = ai + ci, t1r = ar - cr, t1i = ai - ci;
        const float t2r = br + dr, t2i = bi + di, t3r = br - dr, t3i = bi - di;
        pa[2 * k] = t0r + t2r;
        pa[2 * k + 1] = t0i + t2i;
        float ur = t1r - t3i, ui = t1i + t3r;
        pb[2 * k] = ur * c1[k] + ui * s1[k];
        pb[2 * k + 1] = ui * c1[k] - ur * s1[k];
        ur = t0r - t2r;
        ui = t0i - t2i;
        pc[2 * k] = ur * c2[k] + ui * s2[k];
        pc[2 * k + 1] = ui * c2[k] - ur * s2[k];
        ur = t1r + t3i;
        ui = t1i - t3r;
        pd[2 * k] = ur * c3[k] + ui * s3[k];
        pd[2 * k + 1] = ui * c3[k] - ur * s3[k];
    }
}

// Real post-processing: Z (the complex transform of the even / odd pairs) -> X, in place, for the
// pairs k and M - k with k in [k0, k1). With y = conj Z[M-k]: E = (Z[k] + y) / 2, O = (Z[k] - y) / 2i,
// X[k] = E + W_N^k O, X[M-k] = conj(E - W_N^k O); X[0] and X[M] (real) go to [0] and [1].
void Fft::fwdPost(float* d, int k0, int k1) const {
    const int m = m_;
    const float *wc = post_, *ws = post_ + pw_;
    auto one = [&](int k) {
        if (k == 0) {
            const float zr = d[0], zi = d[1];
            d[0] = zr + zi;
            d[1] = zr - zi;
            return;
        }
        const int r = m - k;
        const float zr = d[2 * k], zi = d[2 * k + 1], yr = d[2 * r], yi = -d[2 * r + 1];
        const float er = 0.5f * (zr + yr), ei = 0.5f * (zi + yi);
        const float orr = 0.5f * (zi - yi), oi = -0.5f * (zr - yr);
        const float pr = wc[k] * orr - ws[k] * oi, pi = wc[k] * oi + ws[k] * orr;
        d[2 * k] = er + pr;
        d[2 * k + 1] = ei + pi;
        if (r != k) {
            d[2 * r] = er - pr;
            d[2 * r + 1] = pi - ei;
        }
    };
    int k = k0;
    for (; k < k1 && k < 4; ++k) one(k);
#ifdef SORA_NEON
    const float32x4_t half = vdupq_n_f32(0.5f);
    for (; k + 4 <= k1 && k + 3 < m / 2; k += 4) {
        const int r0 = m - k - 3;  // lanes of the mirror, reversed below
        const float32x4x2_t z = vld2q_f32(d + 2 * k);
        float32x4x2_t y = vld2q_f32(d + 2 * r0);
        y.val[0] = vrev64q_f32(y.val[0]);
        y.val[0] = vcombine_f32(vget_high_f32(y.val[0]), vget_low_f32(y.val[0]));
        y.val[1] = vrev64q_f32(y.val[1]);
        y.val[1] = vcombine_f32(vget_high_f32(y.val[1]), vget_low_f32(y.val[1]));
        const float32x4_t yr = y.val[0], yi = vnegq_f32(y.val[1]);
        const float32x4_t er = vmulq_f32(half, vaddq_f32(z.val[0], yr)), ei = vmulq_f32(half, vaddq_f32(z.val[1], yi));
        const float32x4_t orr = vmulq_f32(half, vsubq_f32(z.val[1], yi));
        const float32x4_t oi = vmulq_f32(half, vsubq_f32(yr, z.val[0]));
        const float32x4_t wr = vld1q_f32(wc + k), wi = vld1q_f32(ws + k);
        const float32x4_t pr = vmlsq_f32(vmulq_f32(wr, orr), wi, oi), pi = vmlaq_f32(vmulq_f32(wr, oi), wi, orr);
        float32x4x2_t o;
        o.val[0] = vaddq_f32(er, pr);
        o.val[1] = vaddq_f32(ei, pi);
        vst2q_f32(d + 2 * k, o);
        float32x4_t xr = vsubq_f32(er, pr), xi = vsubq_f32(pi, ei);
        xr = vrev64q_f32(xr);
        xi = vrev64q_f32(xi);
        o.val[0] = vcombine_f32(vget_high_f32(xr), vget_low_f32(xr));
        o.val[1] = vcombine_f32(vget_high_f32(xi), vget_low_f32(xi));
        vst2q_f32(d + 2 * r0, o);
    }
#endif
    for (; k < k1; ++k) one(k);
}

// The inverse of fwdPost (times 2, so the complex inverse gives N x): with y = conj X[M-k],
// S = X[k] + y, Dw = (X[k] - y) conj(W_N^k): Z[k] = S + i Dw, Z[M-k] = conj S + i conj Dw.
void Fft::invPre(float* d, int k0, int k1) const {
    const int m = m_;
    const float *wc = post_, *ws = post_ + pw_;
    auto one = [&](int k) {
        if (k == 0) {
            const float x0 = d[0], xm = d[1];
            d[0] = x0 + xm;
            d[1] = x0 - xm;
            return;
        }
        const int r = m - k;
        const float xr = d[2 * k], xi = d[2 * k + 1], yr = d[2 * r], yi = -d[2 * r + 1];
        const float sr = xr + yr, si = xi + yi, dr = xr - yr, di = xi - yi;
        const float wr = dr * wc[k] + di * ws[k], wi = di * wc[k] - dr * ws[k];
        d[2 * k] = sr - wi;
        d[2 * k + 1] = si + wr;
        if (r != k) {
            d[2 * r] = sr + wi;
            d[2 * r + 1] = wr - si;
        }
    };
    int k = k0;
    for (; k < k1 && k < 4; ++k) one(k);
#ifdef SORA_NEON
    for (; k + 4 <= k1 && k + 3 < m / 2; k += 4) {
        const int r0 = m - k - 3;
        const float32x4x2_t x = vld2q_f32(d + 2 * k);
        float32x4x2_t y = vld2q_f32(d + 2 * r0);
        y.val[0] = vrev64q_f32(y.val[0]);
        y.val[0] = vcombine_f32(vget_high_f32(y.val[0]), vget_low_f32(y.val[0]));
        y.val[1] = vrev64q_f32(y.val[1]);
        y.val[1] = vcombine_f32(vget_high_f32(y.val[1]), vget_low_f32(y.val[1]));
        const float32x4_t yr = y.val[0], yi = vnegq_f32(y.val[1]);
        const float32x4_t sr = vaddq_f32(x.val[0], yr), si = vaddq_f32(x.val[1], yi);
        const float32x4_t dr = vsubq_f32(x.val[0], yr), di = vsubq_f32(x.val[1], yi);
        const float32x4_t c = vld1q_f32(wc + k), s = vld1q_f32(ws + k);
        const float32x4_t wr = vmlaq_f32(vmulq_f32(dr, c), di, s), wi = vmlsq_f32(vmulq_f32(di, c), dr, s);
        float32x4x2_t o;
        o.val[0] = vsubq_f32(sr, wi);
        o.val[1] = vaddq_f32(si, wr);
        vst2q_f32(d + 2 * k, o);
        float32x4_t rr = vaddq_f32(sr, wi), ri = vsubq_f32(wr, si);
        rr = vrev64q_f32(rr);
        ri = vrev64q_f32(ri);
        o.val[0] = vcombine_f32(vget_high_f32(rr), vget_low_f32(rr));
        o.val[1] = vcombine_f32(vget_high_f32(ri), vget_low_f32(ri));
        vst2q_f32(d + 2 * r0, o);
    }
#endif
    for (; k < k1; ++k) one(k);
}

float* Fft::allocFloats(int count) {
    auto* p = static_cast<float*>(pffft_aligned_malloc(sizeof(float) * size_t(count)));
    if (p) std::memset(p, 0, sizeof(float) * size_t(count));
    return p;
}

void Fft::freeFloats(float* p) {
    if (p) pffft_aligned_free(p);
}

}  // namespace sora
