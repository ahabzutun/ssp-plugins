// Real FFT of one fixed size (pffft underneath). All memory is allocated in init(); forward() and
// inverse() allocate nothing and may run on the audio thread.
//
// Spectrum layout (pffft "ordered", N floats):
//   [0] = X[0] (DC, real)   [1] = X[N/2] (Nyquist, real)
//   [2k], [2k+1] = Re, Im of X[k] for k = 1 .. N/2-1
// inverse() is unnormalised: inverse(forward(x)) = N * x.
#pragma once

namespace sora {

class Fft {
public:
    Fft() = default;
    ~Fft();
    Fft(const Fft&) = delete;
    Fft& operator=(const Fft&) = delete;

    bool init(int n);  // n: power of two >= 32; false if pffft refuses the size
    int size() const { return n_; }

    // in / out: N floats, 16-byte aligned (use allocFloats); in == out is allowed
    void forward(const float* in, float* out) const;
    void inverse(const float* in, float* out) const;

    static float* allocFloats(int count);  // 16-byte aligned, zeroed
    static void freeFloats(float* p);

private:
    void release();
    void* setup_ = nullptr;
    float* work_ = nullptr;
    int n_ = 0;
};

}  // namespace sora
