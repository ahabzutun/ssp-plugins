// Real FFT of one fixed size (pffft underneath). All memory is allocated in init(); forward() and
// inverse() allocate nothing and may run on the audio thread.
//
// Spectrum layout (pffft "ordered", N floats):
//   [0] = X[0] (DC, real)   [1] = X[N/2] (Nyquist, real)
//   [2k], [2k+1] = Re, Im of X[k] for k = 1 .. N/2-1
// inverse() is unnormalised: inverse(forward(x)) = N * x.
//
// Split transforms (the same results, in pieces of a fifth to a tenth of the work, so an audio
// thread can spread one transform over several host blocks). In place on a buffer d of N floats
// (16-byte aligned); run the pieces of one transform in this order, nothing else may touch d between:
//   forward: fwdGather(x, w, d, j) + subForward(d, j) for j = 0..3, fwdCombine over [0, n/8),
//            fwdPost over [0, n/4] (k0, k1 multiples of 4, the last range ends at n/4 + 1)
//            -> d holds forward(x)
//   inverse: invPre over [0, n/4] (same ranges as fwdPost), invDif over [0, n/8),
//            subInverse(d, j) for j = 0..3 -> sub-block j (2 n/8 floats at j * n/4) holds
//            N * x[8m + 2j], N * x[8m + 2j + 1] at 2m, 2m + 1 (so inverse(X) = N * x, like inverse())
// Ranges may be split at multiples of 4. The real N-point transform is a complex one of M = N/2
// (even and odd samples as re / im), done as four complex transforms of M/4 (every fourth point,
// each small enough for the L1 cache) and a radix-4 pass that joins them, then the real
// post-processing (as in Numerical Recipes' realft).
#pragma once

namespace sora {

class Fft {
public:
    Fft() = default;
    ~Fft();
    Fft(const Fft&) = delete;
    Fft& operator=(const Fft&) = delete;

    bool init(int n);  // n: power of two >= 128; false if pffft refuses the size
    int size() const { return n_; }

    // in / out: N floats, 16-byte aligned (use allocFloats); in == out is allowed
    void forward(const float* in, float* out) const;
    void inverse(const float* in, float* out) const;

    // ---- split transforms (see above) ----
    int subSize() const { return q_; }  // complex points per sub-transform, N/8
    void fwdGather(const float* x, const float* w, float* d, int j) const;  // x times the window w (null: none)
    void subForward(float* d, int j) const;
    void fwdCombine(float* d, int k0, int k1) const;
    void fwdPost(float* d, int k0, int k1) const;
    void invPre(float* d, int k0, int k1) const;
    void invDif(float* d, int k0, int k1) const;
    void subInverse(float* d, int j) const;

    static float* allocFloats(int count);  // 16-byte aligned, zeroed
    static void freeFloats(float* p);

private:
    void release();
    void* setup_ = nullptr;
    void* sub_ = nullptr;  // complex, N/8
    float* work_ = nullptr;
    float* tw_ = nullptr;   // 6 rows of q_: cos, sin of -2 pi j k / M for j = 1..3
    float* post_ = nullptr; // 2 rows of pw_: cos, sin of -2 pi k / N, k = 0 .. M/2
    int n_ = 0, m_ = 0, q_ = 0, pw_ = 0;
};

}  // namespace sora
