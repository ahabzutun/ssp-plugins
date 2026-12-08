// Fast approximations for the per-peak maths (the A17 has no fast libm). Accuracy:
//   atan2   ~1e-5 rad
//   log2    ~1e-6      (0.001 cent)
//   exp2    ~2e-6 relative
//   sincos  ~1e-6      (polynomials on [-pi, pi])
#pragma once

#include <cstdint>
#include <cstring>

namespace veya::fast {

// Rounding without libm: ARMv7 has no VRINT, so std::floor / nearbyint / lround are library calls.
// Float -> int conversion truncates toward zero in hardware. Valid for |x| < 2^31.
inline int roundInt(float x) {
    return int(x + (x >= 0.0f ? 0.5f : -0.5f));
}
inline float floorF(float x) {
    const float t = float(int(x));
    return t > x ? t - 1.0f : t;
}

constexpr float kPi = 3.14159265358979f;
constexpr float kHalfPi = 1.57079632679490f;

inline float atan2(float y, float x) {
    const float ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    const float mx = ax > ay ? ax : ay, mn = ax > ay ? ay : ax;
    if (mx == 0.0f) return 0.0f;
    const float z = mn / mx, z2 = z * z;
    float a = z * (0.99986600f + z2 * (-0.33029950f + z2 * (0.18014100f + z2 * (-0.08513300f + z2 * 0.02083510f))));
    if (ay > ax) a = kHalfPi - a;
    if (x < 0) a = kPi - a;
    return y < 0 ? -a : a;
}

inline float log2(float x) {  // x > 0
    uint32_t b;
    std::memcpy(&b, &x, 4);
    int e = int((b >> 23) & 0xff) - 127;
    b = (b & 0x007fffffu) | 0x3f800000u;  // mantissa in [1, 2)
    float m;
    std::memcpy(&m, &b, 4);
    if (m > 1.41421356f) {  // into [sqrt(1/2), sqrt(2)) so the series below converges fast
        m *= 0.5f;
        ++e;
    }
    // log2(m) = 2 / ln 2 * atanh(u), u = (m - 1) / (m + 1), |u| <= 0.172
    const float u = (m - 1.0f) / (m + 1.0f), u2 = u * u;
    return float(e) + 2.88539008f * u * (1.0f + u2 * (0.33333333f + u2 * (0.2f + u2 * 0.14285714f)));
}

inline float exp2(float x) {
    if (x < -126.0f) return 0.0f;
    if (x > 127.0f) x = 127.0f;
    const float fl = float(int(x) - (x < 0 && float(int(x)) != x ? 1 : 0));
    const float f = x - fl;  // [0, 1)
    const float p = 1.0f + f * (0.69314718f + f * (0.24022651f + f * (0.05550411f + f * (0.00961813f +
                         f * (0.00133336f + f * 0.00015403f)))));
    const uint32_t b = uint32_t(int(fl) + 127) << 23;
    float s;
    std::memcpy(&s, &b, 4);
    return s * p;
}

// cos and sin of a in [-pi, pi]
inline void sincos(float a, float& s, float& c) {
    // fold into [-pi/2, pi/2]: sin(pi - a) = sin a, cos(pi - a) = -cos a
    float sign = 1.0f;
    if (a > kHalfPi) {
        a = kPi - a;
        sign = -1.0f;
    } else if (a < -kHalfPi) {
        a = -kPi - a;
        sign = -1.0f;
    }
    const float a2 = a * a;
    s = a * (1.0f + a2 * (-0.16666667f + a2 * (0.00833333f + a2 * (-0.00019841f + a2 * 2.7526e-6f))));
    c = sign * (1.0f + a2 * (-0.5f + a2 * (0.04166667f + a2 * (-0.00138889f + a2 * (2.4802e-5f - a2 * 2.7114e-7f)))));
}

// Rougher and cheaper, for per-bin work: no divide, no branch (so loops of them vectorise).
// log2 of a normal x > 0, within 0.0014
inline float log2Rough(float x) {
    uint32_t b;
    std::memcpy(&b, &x, 4);
    const float e = float(int(b >> 23) - 127);
    b = (b & 0x007fffffu) | 0x3f800000u;
    float m;
    std::memcpy(&m, &b, 4);  // [1, 2)
    return e + (-2.13381654f + m * (3.01073029f + m * (-1.02949275f + m * 0.15391353f)));
}

// 2^x for x in [-30, 30], within 0.02 %
inline float exp2Rough(float x) {
    const int i = int(x + 32.0f) - 32;  // floor: x + 32 > 0
    const float f = x - float(i);       // [0, 1)
    const float p = 0.99981196f + f * (0.69683858f + f * (0.22412644f + f * 0.07901994f));
    const uint32_t b = uint32_t(i + 127) << 23;
    float s;
    std::memcpy(&s, &b, 4);
    return s * p;
}

// 1 / sqrt(x) for x > 0 (normal), within 0.0005 %: the bit guess and two Newton steps
inline float rsqrt(float x) {
    uint32_t b;
    std::memcpy(&b, &x, 4);
    b = 0x5f375a86u - (b >> 1);
    float y;
    std::memcpy(&y, &b, 4);
    y *= 1.5f - 0.5f * x * y * y;
    y *= 1.5f - 0.5f * x * y * y;
    return y;
}

}  // namespace veya::fast
