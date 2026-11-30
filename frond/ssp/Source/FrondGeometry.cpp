// Frond's screen geometry (GLGeometry, FrondGL.h): plain C++, no GL, so the screens harness
// (tools/screens) can paint the same shapes in software.
#include "FrondGL.h"

#include <algorithm>
#include <cmath>

namespace {

// a unit circle in 8 steps
const float kCos[9] = { 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f, 0.70710678f, 1.0f };
const float kSin[9] = { 0.0f, 0.70710678f, 1.0f, 0.70710678f, 0.0f, -0.70710678f, -1.0f, -0.70710678f, 0.0f };

}  // namespace

void GLGeometry::put(std::vector<float>& v, float x, float y, juce::Colour c, float alpha, float u, float w,
                     float birth, Mode mode) {
    const float f[kStride] = { x, y, c.getFloatRed(), c.getFloatGreen(), c.getFloatBlue(), c.getFloatAlpha() * alpha,
                               u, w, birth, float(mode) };
    v.insert(v.end(), f, f + kStride);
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

// A square around (x, y), u v in units of r (from -extent to +extent), in a fixed order: the
// software fallback finds a quad by its first triangle (u -e .. +e, v -e).
void GLGeometry::quad(float x, float y, float r, float extent, juce::Colour c, float alpha, float birth, Mode mode) {
    const float h = r * extent, e = extent;
    put(tris, x - h, y - h, c, alpha, -e, -e, birth, mode);
    put(tris, x + h, y - h, c, alpha, e, -e, birth, mode);
    put(tris, x + h, y + h, c, alpha, e, e, birth, mode);
    put(tris, x - h, y - h, c, alpha, -e, -e, birth, mode);
    put(tris, x + h, y + h, c, alpha, e, e, birth, mode);
    put(tris, x - h, y + h, c, alpha, -e, e, birth, mode);
}

void GLGeometry::disc(float x, float y, float r, juce::Colour c, float alpha) { quad(x, y, r, 1.1f, c, alpha, kOld, NODE); }

void GLGeometry::node(float x, float y, float r, juce::Colour c, float alpha, float birth) {
    quad(x, y, r, 1.6f, c, alpha, birth, NODE);  // room for the pop
}

void GLGeometry::glow(float x, float y, float r, juce::Colour c, float alpha, float birth) {
    quad(x, y, r, 1.0f, c, alpha, birth, GLOW);  // the shader's falloff is nearly gone at the edge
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

void GLGeometry::sweep(float x, float y, float w, float h, juce::Colour c, float alpha, float birth, float pxPerSecond) {
    // every vertex at the left edge, its offset from it in v: the shader wraps the edge, not each corner
    put(tris, x, y, c, alpha, pxPerSecond, 0, birth, SWEEP);
    put(tris, x, y, c, alpha, pxPerSecond, w, birth, SWEEP);
    put(tris, x, y + h, c, alpha, pxPerSecond, w, birth, SWEEP);
    put(tris, x, y, c, alpha, pxPerSecond, 0, birth, SWEEP);
    put(tris, x, y + h, c, alpha, pxPerSecond, w, birth, SWEEP);
    put(tris, x, y + h, c, alpha, pxPerSecond, 0, birth, SWEEP);
}

void GLGeometry::strand(float x1, float y1, float x2, float y2, float w1, float w2, juce::Colour c, float alpha,
                        uint32_t seed, float birth) {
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
    float lx = 0, ly = 0, rx = 0, ry = 0, la = 0, lt = 0, le = 1;
    for (int k = 0; k <= n; ++k) {
        const float t = float(k) / float(n), hump = 4.0f * t * (1.0f - t);
        const float off = bend * hump + wave * std::sin(phase + 7.0f * t) * hump;
        const float px = x1 + dx * t + nx * off, py = y1 + dy * t + ny * off;
        // half its width, at least half a pixel, plus a pixel for the soft edge; v = +-1 at the
        // true edge, so the shader fades the last pixel out
        const float hw = std::max(0.5f, 0.5f * (w1 + (w2 - w1) * t));
        const float pad = hw + 1.0f, e = pad / hw;
        const float a = alpha * (1.0f - 0.55f * t);
        const float Lx = px + nx * pad, Ly = py + ny * pad, Rx = px - nx * pad, Ry = py - ny * pad;
        if (k > 0) {
            put(tris, lx, ly, c, la, lt, le, birth, STRAND);
            put(tris, rx, ry, c, la, lt, -le, birth, STRAND);
            put(tris, Lx, Ly, c, a, t, e, birth, STRAND);
            put(tris, rx, ry, c, la, lt, -le, birth, STRAND);
            put(tris, Rx, Ry, c, a, t, -e, birth, STRAND);
            put(tris, Lx, Ly, c, a, t, e, birth, STRAND);
        }
        lx = Lx, ly = Ly, rx = Rx, ry = Ry, la = a, lt = t, le = e;
    }
}
