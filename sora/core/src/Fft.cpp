#include "sora/Fft.h"

#include <cstring>

extern "C" {
#include "pffft.h"
}

namespace sora {

Fft::~Fft() { release(); }

void Fft::release() {
    if (setup_) pffft_destroy_setup(static_cast<PFFFT_Setup*>(setup_));
    freeFloats(work_);
    setup_ = nullptr;
    work_ = nullptr;
    n_ = 0;
}

bool Fft::init(int n) {
    release();
    if (n < 32 || (n & (n - 1)) != 0) return false;
    setup_ = pffft_new_setup(n, PFFFT_REAL);
    if (!setup_) return false;
    work_ = allocFloats(n);
    n_ = n;
    return true;
}

void Fft::forward(const float* in, float* out) const {
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(setup_), in, out, work_, PFFFT_FORWARD);
}

void Fft::inverse(const float* in, float* out) const {
    pffft_transform_ordered(static_cast<PFFFT_Setup*>(setup_), in, out, work_, PFFFT_BACKWARD);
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
