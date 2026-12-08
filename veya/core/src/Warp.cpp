#include "veya/Warp.h"

#include <algorithm>
#include <cmath>

#include "veya/FastMath.h"

namespace veya {

namespace {

constexpr float kBumpWidth = 0.35f;  // octaves (the Size bump falls to 1/e this far from its point)

float uOf(float hz) { return std::log2(std::max(hz, 1e-3f) / kWarpLoHz); }
float hzOf(float u) { return kWarpLoHz * std::exp2(u); }

// the curve's nodes in log-log (u, v), sorted by u, ends pinned
int nodes(const WarpSettings& w, float* u, float* v) {
    int n = 0;
    u[n] = 0.0f;
    v[n] = 0.0f;
    ++n;
    WarpPoint p[kMaxPoints];
    const int c = std::clamp(w.count, 0, kMaxPoints);
    std::copy(w.points, w.points + c, p);
    std::sort(p, p + c, [](const WarpPoint& a, const WarpPoint& b) { return a.inHz < b.inHz; });
    for (int i = 0; i < c; ++i) {
        float pu = std::clamp(uOf(p[i].inHz), 0.0f, kWarpOctaves);
        pu = std::clamp(pu, u[n - 1] + 1e-3f, kWarpOctaves - 1e-3f * float(c - i));  // keep them apart
        u[n] = pu;
        v[n] = std::clamp(uOf(p[i].outHz), 0.0f, kWarpOctaves);
        ++n;
    }
    u[n] = kWarpOctaves;
    v[n] = kWarpOctaves;
    return n + 1;
}

// the curve at u: straight segments blended with a cubic (Catmull-Rom tangents) by smooth
float curveU(const float* u, const float* v, int n, float smooth, float x) {
    x = std::clamp(x, 0.0f, kWarpOctaves);
    int i = 0;
    while (i + 2 < n && x > u[i + 1]) ++i;
    const float h = u[i + 1] - u[i];
    const float t = std::clamp((x - u[i]) / h, 0.0f, 1.0f);
    const float lin = v[i] + t * (v[i + 1] - v[i]);
    if (smooth <= 0.0f) return lin;
    auto slope = [&](int k) {
        if (k == 0) return (v[1] - v[0]) / (u[1] - u[0]);
        if (k == n - 1) return (v[n - 1] - v[n - 2]) / (u[n - 1] - u[n - 2]);
        return (v[k + 1] - v[k - 1]) / (u[k + 1] - u[k - 1]);
    };
    const float m0 = slope(i), m1 = slope(i + 1);
    const float t2 = t * t, t3 = t2 * t;
    const float cub = (2 * t3 - 3 * t2 + 1) * v[i] + (t3 - 2 * t2 + t) * h * m0 + (-2 * t3 + 3 * t2) * v[i + 1] +
                      (t3 - t2) * h * m1;
    return lin + std::clamp(smooth, 0.0f, 1.0f) * (cub - lin);
}

// the whole map in log-log: curve, Warp, Bend, Shift
float mapU(const WarpSettings& w, const float* u, const float* v, int n, float x) {
    const float c = curveU(u, v, n, w.smooth, x);
    float y = x + std::clamp(w.warp, 0.0f, 1.0f) * (c - x);
    const float p = uOf(std::clamp(w.pivotHz, 20.0f, 20000.0f));
    y = p + (y - p) * std::exp2(std::clamp(w.bend, -1.0f, 1.0f));
    return y + w.shift / 12.0f;
}

}  // namespace

bool WarpSettings::operator==(const WarpSettings& o) const {
    if (count != o.count || warp != o.warp || shift != o.shift || bend != o.bend || pivotHz != o.pivotHz ||
        smooth != o.smooth)
        return false;
    for (int i = 0; i < std::clamp(count, 0, kMaxPoints); ++i)
        if (points[i].inHz != o.points[i].inHz || points[i].outHz != o.points[i].outHz ||
            points[i].size != o.points[i].size)
            return false;
    return true;
}

float curveHz(const WarpSettings& w, float inHz) {
    float u[kMaxPoints + 2], v[kMaxPoints + 2];
    const int n = nodes(w, u, v);
    return hzOf(curveU(u, v, n, w.smooth, uOf(inHz)));
}

float warpHz(const WarpSettings& w, float inHz) {
    float u[kMaxPoints + 2], v[kMaxPoints + 2];
    const int n = nodes(w, u, v);
    const float x = uOf(inHz);
    // outside 20 Hz .. 20 kHz the move at the nearest end applies
    const float xc = std::clamp(x, 0.0f, kWarpOctaves);
    return hzOf(x + mapU(w, u, v, n, xc) - xc);
}

float warpGain(const WarpSettings& w, float inHz) {
    const float x = uOf(inHz);
    const float amt = std::clamp(w.warp, 0.0f, 1.0f);
    float g = 1.0f;
    for (int i = 0; i < std::clamp(w.count, 0, kMaxPoints); ++i) {
        const float s = std::clamp(w.points[i].size, -1.0f, 1.0f) * amt;
        if (s == 0.0f) continue;
        const float d = (x - uOf(w.points[i].inHz)) / kBumpWidth;
        const float b = std::exp(-d * d);
        g *= s > 0.0f ? std::exp2(2.0f * s * b) : std::max(0.0f, 1.0f + s * b);
    }
    return g;
}

WarpTable::~WarpTable() {
    delete[] gain;
    delete[] binPos;
}

void WarpTable::prepare(float binHz, int nBins) {
    delete[] gain;
    delete[] binPos;
    bins = nBins;
    gain = new float[size_t(bins) + 1];
    binPos = new float[size_t(bins) + 1];
    for (int k = 0; k <= bins; ++k) {
        const float x = uOf(std::max(float(k) * binHz, kWarpLoHz)) * (float(kWarpTable) / kWarpOctaves);
        binPos[k] = std::clamp(x, 0.0f, float(kWarpTable));
        gain[k] = 1.0f;
    }
    gains = false;
}

void WarpTable::build(const WarpSettings& w) {
    float u[kMaxPoints + 2], v[kMaxPoints + 2];
    const int n = nodes(w, u, v);
    moves = false;
    const float amt = std::clamp(w.warp, 0.0f, 1.0f);
    const float p = uOf(std::clamp(w.pivotHz, 20.0f, 20000.0f));
    const float stretch = std::exp2(std::clamp(w.bend, -1.0f, 1.0f));
    const float sh = w.shift / 12.0f;
    // as curveU, walking the grid in order: each segment's width and slopes worked out once
    // (divisions are slow on the SSP's CPU and this runs in the audio thread)
    float ih[kMaxPoints + 1], m[kMaxPoints + 2];
    for (int k = 0; k < n; ++k)
        m[k] = k == 0 ? (v[1] - v[0]) / (u[1] - u[0])
             : k == n - 1 ? (v[n - 1] - v[n - 2]) / (u[n - 1] - u[n - 2])
                          : (v[k + 1] - v[k - 1]) / (u[k + 1] - u[k - 1]);
    for (int k = 0; k + 1 < n; ++k) ih[k] = 1.0f / (u[k + 1] - u[k]);
    const float sm = std::clamp(w.smooth, 0.0f, 1.0f);
    int seg = 0;
    for (int i = 0; i <= kWarpTable; ++i) {
        const float x = float(i) * (kWarpOctaves / float(kWarpTable));
        while (seg + 2 < n && x > u[seg + 1]) ++seg;
        const float hh = u[seg + 1] - u[seg];
        const float t = std::clamp((x - u[seg]) * ih[seg], 0.0f, 1.0f);
        const float lin = v[seg] + t * (v[seg + 1] - v[seg]);
        float c = lin;
        if (sm > 0.0f) {
            const float t2 = t * t, t3 = t2 * t;
            const float cub = (2 * t3 - 3 * t2 + 1) * v[seg] + (t3 - 2 * t2 + t) * hh * m[seg] +
                              (-2 * t3 + 3 * t2) * v[seg + 1] + (t3 - t2) * hh * m[seg + 1];
            c = lin + sm * (cub - lin);
        }
        float y = x + amt * (c - x);
        y = p + (y - p) * stretch + sh;
        ratio[i] = y - x;
        if (std::fabs(ratio[i]) > 1e-5f) moves = true;
    }
    // Size bumps on the grid, then read per bin
    bool any = false;
    for (int i = 0; i < std::clamp(w.count, 0, kMaxPoints); ++i) any |= w.points[i].size * amt != 0.0f;
    gains = false;
    if (!any) {
        if (gain)
            for (int k = 0; k <= bins; ++k) gain[k] = 1.0f;
        return;
    }
    // as warpGain, without a log or exp per grid step (this runs in the audio thread)
    float pu[kMaxPoints], ps[kMaxPoints];
    int np = 0;
    for (int i = 0; i < std::clamp(w.count, 0, kMaxPoints); ++i) {
        const float s = std::clamp(w.points[i].size, -1.0f, 1.0f) * amt;
        if (s == 0.0f) continue;
        pu[np] = uOf(w.points[i].inHz);
        ps[np] = s;
        ++np;
    }
    // every 4th grid step (1/13 octave; a bump is a third of an octave wide), straight between
    constexpr float kLog2e = 1.442695f;
    constexpr int kStep = 4;
    static_assert(kWarpTable % kStep == 0, "grid");
    for (int i = 0; i <= kWarpTable; i += kStep) {
        const float x = float(i) * (kWarpOctaves / float(kWarpTable));
        float g = 1.0f;
        for (int j = 0; j < np; ++j) {
            const float d = (x - pu[j]) * (1.0f / kBumpWidth);
            if (d * d > 18.0f) continue;  // the bump is below 1e-8 there
            const float b = fast::exp2(-d * d * kLog2e);
            g *= ps[j] > 0.0f ? fast::exp2(2.0f * ps[j] * b) : std::max(0.0f, 1.0f + ps[j] * b);
        }
        gainU[i] = g;
        if (i > 0) {
            const float a0 = gainU[i - kStep], da = (g - a0) * (1.0f / float(kStep));
            for (int q = 1; q < kStep; ++q) gainU[i - kStep + q] = a0 + da * float(q);
        }
    }
    if (!gain) return;
    for (int k = 0; k <= bins; ++k) {
        const float x = binPos[k];
        int i = int(x);
        if (i >= kWarpTable) i = kWarpTable - 1;
        gain[k] = gainU[i] + (x - float(i)) * (gainU[i + 1] - gainU[i]);
    }
    gains = true;
}

}  // namespace veya
