// Frond's screen geometry (GLGeometry, FrondGL.h): plain C++, no GL, so the screens harness
// (tools/screens) can paint the same shapes in software.
#include "FrondGL.h"

#include <cmath>

namespace {

// a unit circle in 8 steps
const float kCos[9] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f, 1.0f };
const float kSin[9] = { 0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f };

}  // namespace

// ---- geometry ----

void GLGeometry::put(std::vector<float>& v, float x, float y, juce::Colour c, float alpha) {
    v.push_back(x);
    v.push_back(y);
    v.push_back(c.getFloatRed());
    v.push_back(c.getFloatGreen());
    v.push_back(c.getFloatBlue());
    v.push_back(c.getFloatAlpha() * alpha);
}

void GLGeometry::line(float x1, float y1, float x2, float y2, juce::Colour c, float alpha) {
    put(lines, x1, y1, c, alpha);
    put(lines, x2, y2, c, alpha);
}

void GLGeometry::rect(float x, float y, float w, float h, juce::Colour c, float alpha) {
    put(tris, x, y, c, alpha);
    put(tris, x + w, y, c, alpha);
    put(tris, x + w, y + h, c, alpha);
    put(tris, x, y, c, alpha);
    put(tris, x + w, y + h, c, alpha);
    put(tris, x, y + h, c, alpha);
}

void GLGeometry::disc(float x, float y, float r, juce::Colour c, float alpha) {
    for (int k = 0; k < 8; ++k) {
        put(tris, x, y, c, alpha);
        put(tris, x + r * kCos[k], y + r * kSin[k], c, alpha);
        put(tris, x + r * kCos[k + 1], y + r * kSin[k + 1], c, alpha);
    }
}

void GLGeometry::ring(float x, float y, float r, juce::Colour c, float alpha) {
    for (int k = 0; k < 8; ++k) line(x + r * kCos[k], y + r * kSin[k], x + r * kCos[k + 1], y + r * kSin[k + 1], c, alpha);
}

void GLGeometry::frame(float x, float y, float w, float h, juce::Colour c, float alpha) {
    line(x, y, x + w, y, c, alpha);
    line(x + w, y, x + w, y + h, c, alpha);
    line(x + w, y + h, x, y + h, c, alpha);
    line(x, y + h, x, y, c, alpha);
}

void GLGeometry::strand(float x1, float y1, float x2, float y2, float w1, float w2, juce::Colour c, float alpha,
                        uint32_t seed) {
    const float dx = x2 - x1, dy = y2 - y1;
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 0.5f) return;
    const float nx = -dy / len, ny = dx / len;  // the normal: bends and widths go along it
    auto u = [seed](uint32_t k) {               // 0..1 from the seed
        uint32_t h = seed * 2654435761u + k * 40503u;
        h ^= h >> 15;
        h *= 2246822519u;
        h ^= h >> 13;
        return float(h & 0xffffu) / 65535.0f;
    };
    const float bend = (u(1) - 0.5f) * 0.45f * len;                      // the arc to one side
    const float wave = std::min(3.0f, 0.06f * len) * (2.0f * u(2) - 1.0f);  // a small waver on it
    const float phase = 6.2831853f * u(3);
    const int n = len < 24.0f ? 3 : len < 80.0f ? 5 : 8;
    float lx = 0, ly = 0, rx = 0, ry = 0, la = 0;
    for (int k = 0; k <= n; ++k) {
        const float t = float(k) / float(n), hump = 4.0f * t * (1.0f - t);
        const float off = bend * hump + wave * std::sin(phase + 7.0f * t) * hump;
        const float px = x1 + dx * t + nx * off, py = y1 + dy * t + ny * off;
        const float hw = 0.5f * (w1 + (w2 - w1) * t);
        const float a = alpha * (1.0f - 0.55f * t);
        const float Lx = px + nx * hw, Ly = py + ny * hw, Rx = px - nx * hw, Ry = py - ny * hw;
        if (k > 0) {
            put(tris, lx, ly, c, la);
            put(tris, rx, ry, c, la);
            put(tris, Lx, Ly, c, a);
            put(tris, rx, ry, c, la);
            put(tris, Rx, Ry, c, a);
            put(tris, Lx, Ly, c, a);
        }
        lx = Lx, ly = Ly, rx = Rx, ry = Ry, la = a;
    }
}

