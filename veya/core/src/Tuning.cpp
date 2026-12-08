#include "veya/Tuning.h"

#include "veya/FastMath.h"

#include <algorithm>
#include <cmath>

namespace veya {

float Tuning::nearest(float c) const {
    if (count <= 0) return c;
    const float p = fast::floorF(c / period);  // no libm floor (a call on ARMv7)
    const float r = c - p * period;  // 0 <= r < period
    // degrees are sorted: find the first degree >= r, compare it with the one before
    const float* end = degrees + count;
    const float* hi = std::lower_bound(degrees, end, r);
    const float up = hi == end ? degrees[0] + period : *hi;
    const float down = hi == degrees ? degrees[count - 1] - period : *(hi - 1);
    return p * period + (up - r < r - down ? up : down);
}

namespace {

struct Def {
    const char* name;
    float period;
    int count;
    float cents[24];
};

// 12-EDO scales in semitones x 100, then equal divisions (count = steps, cents filled in below)
const Def kDefs[] = {
    { "Chromatic", 1200, 12, { 0, 100, 200, 300, 400, 500, 600, 700, 800, 900, 1000, 1100 } },
    { "Major", 1200, 7, { 0, 200, 400, 500, 700, 900, 1100 } },
    { "Minor", 1200, 7, { 0, 200, 300, 500, 700, 800, 1000 } },
    { "Harmonic minor", 1200, 7, { 0, 200, 300, 500, 700, 800, 1100 } },
    { "Pent. minor", 1200, 5, { 0, 300, 500, 700, 1000 } },
    { "Pent. major", 1200, 5, { 0, 200, 400, 700, 900 } },
    { "Whole tone", 1200, 6, { 0, 200, 400, 600, 800, 1000 } },
    { "5-EDO", 1200, -5, {} },
    { "7-EDO", 1200, -7, {} },
    { "19-EDO", 1200, -19, {} },
    { "24-EDO", 1200, -24, {} },
};
constexpr int kCount = int(sizeof(kDefs) / sizeof(kDefs[0]));

}  // namespace

int builtinCount() {
    return kCount;
}

const char* builtinName(int index) {
    return kDefs[std::clamp(index, 0, kCount - 1)].name;
}

Tuning builtin(int index, int root) {
    const Def& d = kDefs[std::clamp(index, 0, kCount - 1)];
    Tuning t;
    t.period = d.period;
    if (d.count < 0) {  // equal division of the period
        t.count = -d.count;
        for (int i = 0; i < t.count; ++i) t.degrees[i] = d.period * float(i) / float(t.count);
    } else {
        t.count = d.count;
        for (int i = 0; i < t.count; ++i) t.degrees[i] = d.cents[i];
    }
    // C4 = A4 * 2^(-9/12); the root sits that many semitones above it
    t.rootHz = 440.0f * std::exp2(float(std::clamp(root, 0, 11) - 9) / 12.0f);
    return t;
}

Tuning chordTuning(const float* hz, int n) {
    Tuning t;
    t.count = 0;
    if (n <= 0) return t;
    t.rootHz = hz[0];
    t.period = 1200.0f;
    float c[kMaxDegrees];
    int m = 0;
    for (int i = 0; i < n && m < kMaxDegrees; ++i) {
        float x = std::fmod(1200.0f * std::log2(hz[i] / hz[0]), 1200.0f);
        if (x < 0.0f) x += 1200.0f;
        if (x > 1199.99f) x = 0.0f;
        c[m++] = x;
    }
    std::sort(c, c + m);
    for (int i = 0; i < m; ++i)
        if (t.count == 0 || c[i] - t.degrees[t.count - 1] > 1.0f) t.degrees[t.count++] = c[i];
    return t;
}

Tuning scaleAndChord(const Tuning& scale, const float* hz, int n) {
    Tuning t = scale;
    if (n <= 0 || scale.count <= 0) return t;
    float c[kMaxDegrees];
    int m = 0;
    for (int i = 0; i < n && m < kMaxDegrees; ++i) {
        float x = std::fmod(scale.nearest(1200.0f * std::log2(hz[i] / scale.rootHz)), scale.period);
        if (x < 0.0f) x += scale.period;
        c[m++] = x;
    }
    std::sort(c, c + m);
    t.count = 0;
    for (int i = 0; i < m; ++i)
        if (t.count == 0 || c[i] - t.degrees[t.count - 1] > 0.01f) t.degrees[t.count++] = c[i];
    return t;
}

}  // namespace veya
