#include "schwarm/Cloud.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif

namespace schwarm {

namespace {

constexpr int kMaxGX = 72, kMaxGY = 28, kMaxGZ = 40;
constexpr int kHSlices = 72;  // dense horizontal contour slices
constexpr int kVSlices = 0;   // sparse upright ones (MYCEL's look: none)
constexpr size_t kMaxSegs = 26000;
constexpr float kIso = 0.28f;
const int32_t kIsoBits = [] { int32_t b; std::memcpy(&b, &kIso, 4); return b; }();
// kernel reach over surface radius for a lone particle: (1 - d^2/R^2)^2 = kIso
const float kReach = 1.0f / std::sqrt(1.0f - std::sqrt(kIso));

// colours (0xRRGGBB)
constexpr uint32_t kBg = 0x111111;  // the SSP UI's own background
constexpr uint32_t kLine = 0xb9c0c4;     // resting contours: grey
constexpr uint32_t kLineHot = 0x9fe3ff;  // light blue where it sounds
constexpr uint32_t kInk = 0x9a9a9a;      // exchange curves
constexpr uint32_t kPointRim = 0xe8ecee;
constexpr uint32_t kWhite = 0xfbfbfb;

float sstep(float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// swell -> surface radius factor (0.62 resting .. 1.70 fully swollen)
float sizeFactor(float size) {
    return 0.62f + 1.08f * sstep((size - 1.0f) / 1.25f);
}

uint32_t mix(uint32_t a, uint32_t b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    auto ch = [&](int sh) {
        const float x = float((a >> sh) & 0xff), y = float((b >> sh) & 0xff);
        return uint32_t(x + (y - x) * t + 0.5f) << sh;
    };
    return ch(16) | ch(8) | ch(0);
}

}  // namespace

// ---------------------------------------------------------------- geometry

void Cloud::worldOf(float x, float y, float z, float& X, float& Y, float& Z) const {
    X = (x - 0.5f) * ax_;
    Y = (y - 0.5f) * ay_;
    Z = (z - 0.5f) * az_;
    if (!gather_) return;
    // soft pull towards the middle: within ~1 spread nearly unchanged, far out squeezed to ~1.5
    const float dx = (X - mx_) / sx_, dy = (Y - my_) / sy_, dz = (Z - mz_) / sz_;
    const float u = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (u < 1e-4f) return;
    const float k = 1.2f * std::tanh(u / 1.2f) / u;
    X = mx_ + (X - mx_) * k;
    Y = my_ + (Y - my_) * k;
    Z = mz_ + (Z - mz_) * k;
}

// camera: turn by yaw around the vertical axis, look down by tilt, mild perspective, then fit
void Cloud::projectWorld(float X, float Y, float Z, float& sx, float& sy, float& d) const {
    const float xr = X * cyaw_ - Z * syaw_, zr = X * syaw_ + Z * cyaw_;
    const float yv = Y * ctilt_ - zr * stilt_;
    d = zr * ctilt_ + Y * stilt_;
    const float p = focal_ / (focal_ + d);
    sx = offX_ + scale_ * xr * p;
    sy = offY_ + scale_ * yv * p;
}

void Cloud::project(float x, float y, float z, float& sx, float& sy, float& depth) const {
    float X, Y, Z;
    worldOf(x, y, z, X, Y, Z);
    projectWorld(X, Y, Z, sx, sy, depth);
}

// ---------------------------------------------------------------- frame

void Cloud::render(const Snapshot& s, const CloudView& v, uint32_t* px, int w, int h, int stride) {
    px_ = px;
    w_ = w;
    h_ = h;
    stride_ = stride;
    v_ = v;
    if (geo_) geo_->clear();
    else
        for (int y = 0; y < h; ++y) std::fill(px + size_t(y) * size_t(stride), px + size_t(y) * size_t(stride) + w, 0xff000000u | kBg);

    // world units: 1000 across, half that down, 0.7 of it deep at full Depth
    ax_ = 1000.0f;
    ay_ = 500.0f;
    az_ = std::max(1.0f, 700.0f * std::clamp(v.depth, 0.0f, 1.0f));
    rIso_ = 46.0f;
    cyaw_ = std::cos(v.yaw);
    syaw_ = std::sin(v.yaw);
    ctilt_ = std::cos(v.tilt);
    stilt_ = std::sin(v.tilt);
    focal_ = 2.5f * float(w);

    // the swarm's middle and spread (before the pull-in)
    gather_ = false;
    if (s.n > 0) {
        double m[3] = { 0, 0, 0 }, q[3] = { 0, 0, 0 };
        for (int i = 0; i < s.n; ++i) {
            float X, Y, Z;
            worldOf(s.x[i], s.y[i], s.z[i], X, Y, Z);
            m[0] += X, m[1] += Y, m[2] += Z;
            q[0] += double(X) * X, q[1] += double(Y) * Y, q[2] += double(Z) * Z;
        }
        for (int a = 0; a < 3; ++a) m[a] /= s.n, q[a] = std::sqrt(std::max(0.0, q[a] / s.n - m[a] * m[a]));
        mx_ = float(m[0]), my_ = float(m[1]), mz_ = float(m[2]);
        sx_ = std::max(float(q[0]), 2.0f * rIso_);
        sy_ = std::max(float(q[1]), 2.0f * rIso_);
        sz_ = std::max(float(q[2]), 2.0f * rIso_);
        gather_ = true;
    }

    // the cloud's box (particles plus their largest radius), framed into the area; the framing
    // eases from frame to frame so the picture does not jump
    const float m = rIso_ * 1.8f;
    bx0_ = by0_ = bz0_ = 1e9f;
    bx1_ = by1_ = bz1_ = -1e9f;
    for (int i = 0; i < s.n; ++i) {
        float X, Y, Z;
        worldOf(s.x[i], s.y[i], s.z[i], X, Y, Z);
        bx0_ = std::min(bx0_, X), bx1_ = std::max(bx1_, X);
        by0_ = std::min(by0_, Y), by1_ = std::max(by1_, Y);
        bz0_ = std::min(bz0_, Z), bz1_ = std::max(bz1_, Z);
    }
    float px0, py0, pd0, px1, py1, pd1;
    worldOf(s.attrX, s.attrY, s.attrZ, px0, py0, pd0);
    if (s.n == 0) bx0_ = bx1_ = px0, by0_ = by1_ = py0, bz0_ = bz1_ = pd0;
    bx0_ -= m, by0_ -= m, bz0_ -= m, bx1_ += m, by1_ += m, bz1_ += m;
    // keep a sensible minimum size so a tight cluster is not blown up
    auto atLeast = [](float& lo, float& hi, float span) {
        const float c = 0.5f * (lo + hi), half = std::max(0.5f * (hi - lo), 0.5f * span);
        lo = c - half, hi = c + half;
    };
    atLeast(bx0_, bx1_, 0.45f * ax_);
    atLeast(by0_, by1_, 0.45f * ay_);
    scale_ = 1.0f;
    offX_ = offY_ = 0.0f;
    float minX = 1e9f, maxX = -1e9f, minY = 1e9f, maxY = -1e9f;
    auto grow = [&](float X, float Y, float Z, float r) {
        float sx, sy, d;
        projectWorld(X, Y, Z, sx, sy, d);
        minX = std::min(minX, sx - r), maxX = std::max(maxX, sx + r);
        minY = std::min(minY, sy - r), maxY = std::max(maxY, sy + r);
    };
    for (int i = 0; i < s.n; ++i) {
        float X, Y, Z;
        worldOf(s.x[i], s.y[i], s.z[i], X, Y, Z);
        grow(X, Y, Z, rIso_ * 2.0f);
    }
    grow(px0, py0, pd0, rIso_);
    // a sensible minimum, so a tight cluster is not blown up
    auto atLeastS = [](float& lo, float& hi, float span) {
        const float c = 0.5f * (lo + hi), half = std::max(0.5f * (hi - lo), 0.5f * span);
        lo = c - half, hi = c + half;
    };
    atLeastS(minX, maxX, 0.4f * ax_);
    atLeastS(minY, maxY, 0.4f * ay_);
    (void)px1, (void)py1, (void)pd1;
    const float ts = std::min(0.94f * float(w) / std::max(1.0f, maxX - minX), 0.9f * float(h) / std::max(1.0f, maxY - minY));
    const float tx = -0.5f * (minX + maxX), ty = -0.5f * (minY + maxY);
    if (fitS_ <= 0.0f || fitW_ != w || fitH_ != h) {
        fitS_ = ts, fitX_ = tx, fitY_ = ty, fitW_ = w, fitH_ = h;
    } else {
        fitS_ += (ts - fitS_) * 0.06f;
        fitX_ += (tx - fitX_) * 0.06f;
        fitY_ += (ty - fitY_) * 0.06f;
    }
    scale_ = fitS_;
    offX_ = 0.5f * float(w) + fitS_ * fitX_;
    offY_ = 0.5f * float(h) + fitS_ * fitY_;

    segs_.clear();
    if (s.n > 0) {
        splat(s);
        contours();
        depthBuffer(s);
        drawSegs();
    }
    overlay(s);
}

// every particle adds (1 - d^2/R^2)^2 inside R; R is chosen so a lone particle's surface (iso 0.5)
// sits at its swell-scaled radius
void Cloud::splat(const Snapshot& s) {
    // the grid covers the cloud's box; cells are cubes, as small as the size limits allow
    const float ex = bx1_ - bx0_, ey = by1_ - by0_, ez = std::max(1.0f, bz1_ - bz0_);
    cell_ = std::max({ ex / float(kMaxGX - 1), ey / float(kMaxGY - 1), ez / float(kMaxGZ - 1), 4.0f });
    gx_ = std::min(kMaxGX, int(std::ceil(ex / cell_)) + 1);
    gy_ = std::min(kMaxGY, int(std::ceil(ey / cell_)) + 1);
    gz_ = std::min(kMaxGZ, int(std::ceil(ez / cell_)) + 1);
    gx_ = std::max(gx_, 2), gy_ = std::max(gy_, 3), gz_ = std::max(gz_, 2);
    x0_ = bx0_;
    y0_ = by0_;
    z0_ = 0.5f * (bz0_ + bz1_) - 0.5f * float(gz_ - 1) * cell_;
    const size_t n = size_t(gx_) * size_t(gy_) * size_t(gz_);
    field_.assign(n, 0.0f);
    act_.assign(n, 0.0f);

    // core: an ellipsoid the size of the swarm (surface at about one spread), so the particles
    // grow out of one body instead of floating as separate balls
    if (gather_) {
        const float ex = 1.0f / (1.35f * sx_), ey = 1.0f / (1.35f * sy_), ez = 1.0f / (1.35f * sz_);
        const float amp = 0.62f;
        for (int iy = 0; iy < gy_; ++iy) {
            const float dy = (y0_ + float(iy) * cell_ - my_) * ey;
            for (int iz = 0; iz < gz_; ++iz) {
                const float dz = (z0_ + float(iz) * cell_ - mz_) * ez, dyz = dy * dy + dz * dz;
                if (dyz >= 1.0f) continue;
                const size_t row = (size_t(iy) * size_t(gz_) + size_t(iz)) * size_t(gx_);
                // only the cells the ellipsoid reaches in this row (one more each side; outside,
                // q is clamped to 0 and adds nothing): no compare per cell
                const float hw = std::sqrt(1.0f - dyz) / ex;
                const int xs = std::max(0, int((mx_ - hw - x0_) / cell_)), xe = std::min(gx_ - 1, int((mx_ + hw - x0_) / cell_) + 1);
                float* fr = &field_[row];
                for (int ix = xs; ix <= xe; ++ix) {
                    const float dx = (x0_ + float(ix) * cell_ - mx_) * ex;
                    const float q = std::max(0.0f, 1.0f - (dx * dx + dyz));
                    fr[ix] += amp * q * q;
                }
            }
        }
    }

    for (int i = 0; i < s.n; ++i) {
        float X, Y, Z;
        worldOf(s.x[i], s.y[i], s.z[i], X, Y, Z);
        const float R = rIso_ * sizeFactor(s.size[i]) * kReach, R2 = R * R, inv = 1.0f / R2;
        const float a = std::min(1.0f, s.act[i]);
        const int ix0 = std::max(0, int(std::ceil((X - R - x0_) / cell_))), ix1 = std::min(gx_ - 1, int((X + R - x0_) / cell_));
        const int iy0 = std::max(0, int(std::ceil((Y - R - y0_) / cell_))), iy1 = std::min(gy_ - 1, int((Y + R - y0_) / cell_));
        const int iz0 = std::max(0, int(std::ceil((Z - R - z0_) / cell_))), iz1 = std::min(gz_ - 1, int((Z + R - z0_) / cell_));
        for (int iy = iy0; iy <= iy1; ++iy) {
            const float dy = y0_ + float(iy) * cell_ - Y;
            for (int iz = iz0; iz <= iz1; ++iz) {
                const float dz = z0_ + float(iz) * cell_ - Z, dyz = dy * dy + dz * dz;
                if (dyz >= R2) continue;
                const size_t row = (size_t(iy) * size_t(gz_) + size_t(iz)) * size_t(gx_);
                // only the cells this row of the sphere reaches (one more each side for rounding;
                // outside, q is clamped to 0 and adds nothing): no compare per cell
                const float hw = std::sqrt(R2 - dyz);
                const int xs = std::max(ix0, int((X - hw - x0_) / cell_)), xe = std::min(ix1, int((X + hw - x0_) / cell_) + 1);
                float* fr = &field_[row];
                float* ar = &act_[row];
                for (int ix = xs; ix <= xe; ++ix) {
                    const float dx = x0_ + float(ix) * cell_ - X, d2 = dx * dx + dyz;
                    const float q = std::max(0.0f, 1.0f - d2 * inv), k = q * q;
                    fr[ix] += k;
                    ar[ix] += k * a;
                }
            }
        }
    }
}

// act: how much of the field at the segment's middle is sounding (0..1)
void Cloud::addSeg(float X0, float Y0, float Z0, float X1, float Y1, float Z1, float act) {
    if (segs_.size() >= kMaxSegs) return;
    Seg sg;
    projectWorld(X0, Y0, Z0, sg.x0, sg.y0, sg.d0);
    projectWorld(X1, Y1, Z1, sg.x1, sg.y1, sg.d1);
    sg.act = act;
    segs_.push_back(sg);
}

// Marching squares on slices through the field: horizontal (constant y) and upright (constant x).
void Cloud::contours() {
    std::vector<float> sl, sla;  // a slice, a x b values: the field, and its sounding part
    std::vector<uint8_t>& in = inside_;  // per slice value: at or above the level
    // v >= kIso as an integer compare of the bits: the same for every float but NaN (a negative
    // one has a negative pattern), and no float compare, whose flag transfer stalls the A17
    auto flags = [&](size_t n) {
        in.resize(n);
        const int32_t* bits = reinterpret_cast<const int32_t*>(sl.data());
        for (size_t i = 0; i < n; ++i) in[i] = uint8_t(bits[i] >= kIsoBits);
    };
    auto march = [&](int na, int nb, auto&& toWorld) {
        flags(size_t(na) * size_t(nb));
        for (int b = 0; b + 1 < nb; ++b) {
            const uint8_t* f0 = &in[size_t(b) * size_t(na)];
            const uint8_t* f1 = f0 + na;
            for (int a = 0; a + 1 < na; ++a) {
                const int c = f0[a] | (f0[a + 1] << 1) | (f1[a + 1] << 2) | (f1[a] << 3);
                if (c == 0 || c == 15) continue;
                const float v0 = sl[size_t(b) * size_t(na) + size_t(a)], v1 = sl[size_t(b) * size_t(na) + size_t(a + 1)];
                const float v2 = sl[size_t(b + 1) * size_t(na) + size_t(a + 1)], v3 = sl[size_t(b + 1) * size_t(na) + size_t(a)];
                // crossing points on the 4 edges: 0 bottom (v0-v1), 1 right (v1-v2), 2 top (v3-v2), 3 left (v0-v3)
                float pa[4], pb[4];
                auto t = [](float p, float q) { return (kIso - p) / (q - p); };
                pa[0] = float(a) + t(v0, v1), pb[0] = float(b);
                pa[1] = float(a + 1), pb[1] = float(b) + t(v1, v2);
                pa[2] = float(a) + t(v3, v2), pb[2] = float(b + 1);
                pa[3] = float(a), pb[3] = float(b) + t(v0, v3);
                // the sounding share at the segment's middle: bilinear in this cell of the slice
                // (the same as sampling the 3D grids there: the slice is their interpolation)
                const size_t i0 = size_t(b) * size_t(na) + size_t(a), i1 = i0 + size_t(na);
                const float w0 = sla[i0], w1 = sla[i0 + 1], w2 = sla[i1 + 1], w3 = sla[i1];
                auto seg = [&](int e0, int e1) {
                    float X0, Y0, Z0, X1, Y1, Z1;
                    toWorld(pa[e0], pb[e0], X0, Y0, Z0);
                    toWorld(pa[e1], pb[e1], X1, Y1, Z1);
                    const float u = 0.5f * (pa[e0] + pa[e1]) - float(a), v = 0.5f * (pb[e0] + pb[e1]) - float(b);
                    const float fb = v0 + (v1 - v0) * u, ft = v3 + (v2 - v3) * u;
                    const float ab = w0 + (w1 - w0) * u, at = w3 + (w2 - w3) * u;
                    const float f = fb + (ft - fb) * v, ac = ab + (at - ab) * v;
                    addSeg(X0, Y0, Z0, X1, Y1, Z1, std::clamp(ac / std::max(kIso, f), 0.0f, 1.0f));
                };
                const bool centreIn = 0.25f * (v0 + v1 + v2 + v3) >= kIso;
                switch (c) {
                    case 1: case 14: seg(3, 0); break;
                    case 2: case 13: seg(0, 1); break;
                    case 3: case 12: seg(3, 1); break;
                    case 4: case 11: seg(1, 2); break;
                    case 6: case 9: seg(0, 2); break;
                    case 7: case 8: seg(3, 2); break;
                    case 5:
                        if (centreIn) { seg(3, 2); seg(0, 1); } else { seg(3, 0); seg(1, 2); }
                        break;
                    case 10:
                        if (centreIn) { seg(3, 0); seg(1, 2); } else { seg(3, 2); seg(0, 1); }
                        break;
                    default: break;
                }
            }
        }
    };
    auto at = [&](int x, int y, int z) { return field_[(size_t(y) * size_t(gz_) + size_t(z)) * size_t(gx_) + size_t(x)]; };

    // horizontal: a = x, b = z. Only the part of each layer the cloud reaches is sliced: per
    // layer, the box of cells at or above the level
    std::vector<int> bx0(size_t(gy_), gx_), bx1(size_t(gy_), -1), bz0(size_t(gy_), gz_), bz1(size_t(gy_), -1);
    for (int y = 0; y < gy_; ++y)
        for (int z = 0; z < gz_; ++z) {
            const float* row = &field_[(size_t(y) * size_t(gz_) + size_t(z)) * size_t(gx_)];
            const int32_t* bits = reinterpret_cast<const int32_t*>(row);
            for (int x = 0; x < gx_; ++x)
                if (bits[x] >= kIsoBits) {
                    bx0[size_t(y)] = std::min(bx0[size_t(y)], x), bx1[size_t(y)] = std::max(bx1[size_t(y)], x);
                    bz0[size_t(y)] = std::min(bz0[size_t(y)], z), bz1[size_t(y)] = std::max(bz1[size_t(y)], z);
                }
        }
    const float yTop = y0_ + 0.5f * cell_, ySpan = float(gy_ - 2) * cell_;
    for (int k = 0; k < kHSlices; ++k) {
        const float Y = yTop + ySpan * (float(k) + 0.5f) / float(kHSlices);
        const float fy = (Y - y0_) / cell_;
        const int iy = std::clamp(int(fy), 0, gy_ - 2);
        const float ty = fy - float(iy);
        const int xa = std::max(0, std::min(bx0[size_t(iy)], bx0[size_t(iy + 1)]) - 1);
        const int xb = std::min(gx_ - 1, std::max(bx1[size_t(iy)], bx1[size_t(iy + 1)]) + 1);
        const int za = std::max(0, std::min(bz0[size_t(iy)], bz0[size_t(iy + 1)]) - 1);
        const int zb = std::min(gz_ - 1, std::max(bz1[size_t(iy)], bz1[size_t(iy + 1)]) + 1);
        if (xb <= xa || zb <= za) continue;
        const int na = xb - xa + 1, nb = zb - za + 1;
        sl.resize(size_t(na) * size_t(nb));
        sla.resize(sl.size());
        for (int z = za; z <= zb; ++z) {
            const size_t o0 = (size_t(iy) * size_t(gz_) + size_t(z)) * size_t(gx_);
            const size_t o1 = (size_t(iy + 1) * size_t(gz_) + size_t(z)) * size_t(gx_);
            const float *r0 = &field_[o0], *r1 = &field_[o1], *q0 = &act_[o0], *q1 = &act_[o1];
            float* out = &sl[size_t(z - za) * size_t(na)];
            float* outA = &sla[size_t(z - za) * size_t(na)];
            for (int x = xa; x <= xb; ++x) {
                out[x - xa] = r0[x] + (r1[x] - r0[x]) * ty;
                outA[x - xa] = q0[x] + (q1[x] - q0[x]) * ty;
            }
        }
        march(na, nb, [&](float a, float b, float& X, float& Yw, float& Z) {
            X = x0_ + (a + float(xa)) * cell_;
            Yw = Y;
            Z = z0_ + (b + float(za)) * cell_;
        });
    }
    // upright: a = z, b = y
    sl.resize(size_t(gz_) * size_t(gy_));
    sla.resize(sl.size());
    for (int k = 0; k < kVSlices; ++k) {
        const float X = -0.5f * ax_ + ax_ * (float(k) + 0.5f) / float(kVSlices);
        const float fx = (X - x0_) / cell_;
        const int ix = std::clamp(int(fx), 0, gx_ - 2);
        const float tx = fx - float(ix);
        bool any = false;
        for (int y = 0; y < gy_; ++y)
            for (int z = 0; z < gz_; ++z) {
                const float v = at(ix, y, z) + (at(ix + 1, y, z) - at(ix, y, z)) * tx;
                sl[size_t(y) * size_t(gz_) + size_t(z)] = v;
                const size_t i = (size_t(y) * size_t(gz_) + size_t(z)) * size_t(gx_) + size_t(ix);
                sla[size_t(y) * size_t(gz_) + size_t(z)] = act_[i] + (act_[i + 1] - act_[i]) * tx;
                any |= v >= kIso;
            }
        if (!any) continue;
        march(gz_, gy_, [&](float a, float b, float& Xw, float& Y, float& Z) {
            Xw = X;
            Y = y0_ + b * cell_;
            Z = z0_ + a * cell_;
        });
    }
}

// Nearest surface per 3x3 pixels: the particles' spheres (front halves) plus the contour lines
// themselves. A line further back than that, by more than a cell, is hidden.
void Cloud::depthBuffer(const Snapshot& s) {
    dbW_ = (w_ + 2) / 3;
    dbH_ = (h_ + 2) / 3;
    db_.assign(size_t(dbW_) * size_t(dbH_), 1e9f);
    for (int i = 0; i < s.n; ++i) {
        float X, Y, Z, sx, sy, d;
        worldOf(s.x[i], s.y[i], s.z[i], X, Y, Z);
        projectWorld(X, Y, Z, sx, sy, d);
        const float r = rIso_ * sizeFactor(s.size[i]) * 0.95f;
        const float rs = r * scale_ * focal_ / (focal_ + d) / 3.0f;  // in buffer cells
        const float cx = sx / 3.0f, cy = sy / 3.0f;
        const int x0 = std::max(0, int(cx - rs)), x1 = std::min(dbW_ - 1, int(cx + rs) + 1);
        const int y0 = std::max(0, int(cy - rs)), y1 = std::min(dbH_ - 1, int(cy + rs) + 1);
        const float inv = 1.0f / rs;
        for (int y = y0; y <= y1; ++y) {
            const float dy = (float(y) + 0.5f - cy) * inv, dy2 = dy * dy;
            if (!(dy2 < 1.0f)) continue;
            // the cells of this row inside the circle (one more each side; the mask below is exact)
            const float hw = rs * std::sqrt(1.0f - dy2);
            const int xs = std::max(x0, int(cx - hw - 0.5f)), xe = std::min(x1, int(cx + hw - 0.5f) + 1);
            float* row = &db_[size_t(y) * size_t(dbW_)];
            int x = xs;
#if defined(__ARM_NEON)
            // four cells at a time: the sphere's front at each, kept where it is nearer and inside
            // the circle (a mask instead of a compare and branch per cell, which stall the A17)
            const float32x4_t vInv = vdupq_n_f32(inv), vDy2 = vdupq_n_f32(dy2), vOne = vdupq_n_f32(1.0f);
            const float32x4_t vD = vdupq_n_f32(d), vR = vdupq_n_f32(r), vTiny = vdupq_n_f32(1e-20f);
            const float lane[4] = { 0.5f, 1.5f, 2.5f, 3.5f };
            const float32x4_t vLane = vld1q_f32(lane);
            for (; x + 3 <= xe; x += 4) {
                const float32x4_t dx = vmulq_f32(vsubq_f32(vaddq_f32(vdupq_n_f32(float(x)), vLane), vdupq_n_f32(cx)), vInv);
                const float32x4_t q = vmlaq_f32(vDy2, dx, dx);
                const uint32x4_t in = vcltq_f32(q, vOne);
                const float32x4_t t = vmaxq_f32(vsubq_f32(vOne, q), vTiny);
                float32x4_t e = vrsqrteq_f32(t);  // 1/sqrt(t), two Newton steps
                e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(t, e), e));
                e = vmulq_f32(e, vrsqrtsq_f32(vmulq_f32(t, e), e));
                const float32x4_t front = vmlsq_f32(vD, vR, vmulq_f32(t, e));  // d - r sqrt(t)
                const float32x4_t b = vld1q_f32(row + x);
                vst1q_f32(row + x, vbslq_f32(in, vminq_f32(b, front), b));
            }
#endif
            for (; x <= xe; ++x) {
                const float dx = (float(x) + 0.5f - cx) * inv, q = dx * dx + dy2;
                if (q >= 1.0f) continue;
                row[x] = std::min(row[x], d - r * std::sqrt(1.0f - q));
            }
        }
    }
    // the lines: n + 1 points along each, in buffer cells. Stepped in 16.16 fixed point, with the
    // depth kept and compared in a NEON register: no float compare or float-to-int move per point
    // (both stall the A17; a line has 2-4 points and there are up to ~10000 lines)
    const unsigned W = unsigned(dbW_), H = unsigned(dbH_);
    for (const auto& sg : segs_) {
        const float ax = sg.x0 * (1.0f / 3.0f), ay = sg.y0 * (1.0f / 3.0f);
        const float ex = sg.x1 * (1.0f / 3.0f) - ax, ey = sg.y1 * (1.0f / 3.0f) - ay;
        const int n = std::max(1, int(std::max(std::fabs(ex), std::fabs(ey))) + 1);
        const float inv = 1.0f / float(n);
        int xf = int(ax * 65536.0f), yf = int(ay * 65536.0f);
        const int dxf = int(ex * inv * 65536.0f), dyf = int(ey * inv * 65536.0f);
#if defined(__ARM_NEON)
        float32x2_t dc = vdup_n_f32(sg.d0);
        const float32x2_t dd = vdup_n_f32((sg.d1 - sg.d0) * inv);
        for (int k = 0; k <= n; ++k, xf += dxf, yf += dyf, dc = vadd_f32(dc, dd)) {
            const unsigned x = unsigned(xf >> 16), y = unsigned(yf >> 16);
            if (x >= W || y >= H) continue;
            float* b = &db_[size_t(y) * W + x];
            vst1_lane_f32(b, vmin_f32(vld1_dup_f32(b), dc), 0);
        }
#else
        float dc = sg.d0;
        const float dd = (sg.d1 - sg.d0) * inv;
        for (int k = 0; k <= n; ++k, xf += dxf, yf += dyf, dc += dd) {
            const unsigned x = unsigned(xf >> 16), y = unsigned(yf >> 16);
            if (x >= W || y >= H) continue;
            float& b = db_[size_t(y) * W + x];
            b = std::min(b, dc);
        }
#endif
    }
}

void Cloud::drawSegs() {
    const float eps = 1.3f * cell_;
    for (const auto& sg : segs_) {
        const float mx = 0.5f * (sg.x0 + sg.x1), my = 0.5f * (sg.y0 + sg.y1), md = 0.5f * (sg.d0 + sg.d1);
        const int x = int(mx / 3.0f), y = int(my / 3.0f);
        if (x >= 0 && y >= 0 && x < dbW_ && y < dbH_ && md > db_[size_t(y) * size_t(dbW_) + size_t(x)] + eps) continue;
        // resting contours stay quiet, sounding ones light up
        const float a = sg.act;
        line(sg.x0, sg.y0, sg.x1, sg.y1, mix(kLine, kLineHot, 1.6f * a), 0.42f + 0.58f * std::min(1.0f, 2.0f * a));
    }
}

// sounding points (up to 4), exchange curves (up to 3), the play point
void Cloud::overlay(const Snapshot& s) {
    auto visible = [&](float sx, float sy, float d) {
        const int x = int(sx / 3.0f), y = int(sy / 3.0f);
        if (db_.empty() || x < 0 || y < 0 || x >= dbW_ || y >= dbH_) return true;
        return d <= db_[size_t(y) * size_t(dbW_) + size_t(x)] + 2.0f * rIso_;
    };

    // exchange: from the neighbour lending its sound to the one sounding, a grey bow with a tip
    int order[kVoices], nb = 0;
    for (int b = 0; b < s.nBorrows; ++b) order[nb++] = b;
    std::sort(order, order + nb, [&](int a, int b) { return s.borrows[size_t(a)].amount > s.borrows[size_t(b)].amount; });
    for (int k = 0; k < std::min(3, nb); ++k) {
        const auto& br = s.borrows[size_t(order[k])];
        if (br.from >= s.n || br.to >= s.n) continue;
        float x0, y0, d0, x1, y1, d1;
        project(s.x[br.from], s.y[br.from], s.z[br.from], x0, y0, d0);
        project(s.x[br.to], s.y[br.to], s.z[br.to], x1, y1, d1);
        float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
        const float alpha = 0.45f + 0.5f * std::min(1.0f, br.amount);
        if (len < 14.0f) {  // too close on screen for a bow: a small loop
            circle(x1 + 6.0f, y1 - 6.0f, 6.0f, kInk, alpha, 1.3f);
            continue;
        }
        const float nx = -dy / len, ny = dx / len, bow = 0.22f * len;
        const float cx = 0.5f * (x0 + x1) + nx * bow, cy = 0.5f * (y0 + y1) + ny * bow;
        float px = x0, py = y0;
        for (int i = 1; i <= 16; ++i) {
            const float t = float(i) / 16.0f, u = 1.0f - t;
            const float qx = u * u * x0 + 2 * u * t * cx + t * t * x1, qy = u * u * y0 + 2 * u * t * cy + t * t * y1;
            line(px, py, qx, qy, kInk, alpha);
            px = qx;
            py = qy;
        }
        // tip: along the curve's end direction
        float tx = x1 - cx, ty = y1 - cy;
        const float tl = std::max(1e-3f, std::sqrt(tx * tx + ty * ty));
        tx /= tl;
        ty /= tl;
        line(x1, y1, x1 - 8 * tx + 4 * ty, y1 - 8 * ty - 4 * tx, kInk, alpha);
        line(x1, y1, x1 - 8 * tx - 4 * ty, y1 - 8 * ty + 4 * tx, kInk, alpha);
    }

    // the four most sounding particles: light points with a rim; behind the cloud only the rim
    int top[4] = { -1, -1, -1, -1 };
    for (int i = 0; i < s.n; ++i) {
        if (s.act[i] < 0.12f) continue;
        for (int k = 0; k < 4; ++k)
            if (top[k] < 0 || s.act[i] > s.act[top[k]]) {
                for (int m = 3; m > k; --m) top[m] = top[m - 1];
                top[k] = i;
                break;
            }
    }
    for (int k = 0; k < 4; ++k) {
        if (top[k] < 0) continue;
        const int i = top[k];
        float sx, sy, d;
        project(s.x[i], s.y[i], s.z[i], sx, sy, d);
        const float r = 4.5f + 2.0f * std::min(1.0f, s.act[i]);
        if (visible(sx, sy, d)) disc(sx, sy, r, kBg, 0.9f);
        circle(sx, sy, r, kPointRim, 0.95f, 1.5f);
    }

    // play point: a ring, and an arc of its radius (in the front plane) that brightens on a trigger
    float px, py, pd, ex, ey, ed;
    project(s.attrX, s.attrY, s.attrZ, px, py, pd);
    project(s.attrX + s.radius, s.attrY, s.attrZ, ex, ey, ed);
    float qx0, qy0, qd0;
    project(s.attrX, s.attrY + s.radius, s.attrZ, qx0, qy0, qd0);
    const float prx = std::max(10.0f, std::fabs(ex - px)), pry = std::max(8.0f, std::fabs(qy0 - py));
    const float heat = std::clamp(s.pointHeat, 0.0f, 1.0f);
    const uint32_t arcCol = mix(0x6f7477, kWhite, heat);
    float lx = 0, ly = 0;
    for (int i = 0; i <= 36; ++i) {  // three quarters of the radius, open at the lower right
        const float th = -0.8f + 4.71f * float(i) / 36.0f;
        const float qx = px + prx * std::cos(th), qy = py - pry * std::sin(th);
        if (i > 0) line(lx, ly, qx, qy, arcCol, 0.55f + 0.4f * heat);
        lx = qx;
        ly = qy;
    }
    disc(px, py, 5.5f, kBg, 0.95f);
    circle(px, py, 5.5f, kPointRim, 1.0f, 1.6f);
    if (heat > 0.05f) circle(px, py, 6.0f + 14.0f * heat, kWhite, 0.6f * heat, 1.5f);
}

// ---------------------------------------------------------------- pixels

void Cloud::blend(int x, int y, uint32_t rgb, float a) {
    if (x < 0 || y < 0 || x >= w_ || y >= h_ || a <= 0.0f) return;
    uint32_t& d = px_[size_t(y) * size_t(stride_) + size_t(x)];
    d = 0xff000000u | mix(d & 0xffffff, rgb, a);
}

void Cloud::vertex(std::vector<float>& v, float x, float y, uint32_t rgb, float a) {
    v.push_back(x);
    v.push_back(y);
    v.push_back(float((rgb >> 16) & 0xff) / 255.0f);
    v.push_back(float((rgb >> 8) & 0xff) / 255.0f);
    v.push_back(float(rgb & 0xff) / 255.0f);
    v.push_back(a);
}

// Xiaolin Wu
void Cloud::line(float x0, float y0, float x1, float y1, uint32_t rgb, float a) {
    if (geo_) {
        vertex(geo_->lines, x0, y0, rgb, a);
        vertex(geo_->lines, x1, y1, rgb, a);
        return;
    }
    const bool steep = std::fabs(y1 - y0) > std::fabs(x1 - x0);
    if (steep) {
        std::swap(x0, y0);
        std::swap(x1, y1);
    }
    if (x0 > x1) {
        std::swap(x0, x1);
        std::swap(y0, y1);
    }
    const float dx = x1 - x0, grad = dx < 1e-4f ? 1.0f : (y1 - y0) / dx;
    const int xs = int(std::floor(x0 + 0.5f)), xe = int(std::floor(x1 + 0.5f));
    if (xe - xs > 4000) return;
    float y = y0 + grad * (float(xs) - x0);
    for (int x = xs; x <= xe; ++x) {
        const int yi = int(std::floor(y));
        const float f = y - float(yi);
        if (steep) {
            blend(yi, x, rgb, a * (1.0f - f));
            blend(yi + 1, x, rgb, a * f);
        } else {
            blend(x, yi, rgb, a * (1.0f - f));
            blend(x, yi + 1, rgb, a * f);
        }
        y += grad;
    }
}

void Cloud::circle(float cx, float cy, float r, uint32_t rgb, float a, float width) {
    if (geo_) {
        constexpr int n = 20;
        for (int i = 0; i < n; ++i) {
            const float t0 = 6.2831853f * float(i) / n, t1 = 6.2831853f * float(i + 1) / n;
            line(cx + r * std::cos(t0), cy + r * std::sin(t0), cx + r * std::cos(t1), cy + r * std::sin(t1), rgb, a);
        }
        (void)width;
        return;
    }
    const int x0 = int(cx - r - width - 1), x1 = int(cx + r + width + 1);
    const int y0 = int(cy - r - width - 1), y1 = int(cy + r + width + 1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float d = std::sqrt((float(x) + 0.5f - cx) * (float(x) + 0.5f - cx) + (float(y) + 0.5f - cy) * (float(y) + 0.5f - cy));
            const float cover = std::clamp(0.5f * width + 0.5f - std::fabs(d - r), 0.0f, 1.0f);
            if (cover > 0.0f) blend(x, y, rgb, a * cover);
        }
}

void Cloud::disc(float cx, float cy, float r, uint32_t rgb, float a) {
    if (geo_) {
        constexpr int n = 16;
        for (int i = 0; i < n; ++i) {
            const float t0 = 6.2831853f * float(i) / n, t1 = 6.2831853f * float(i + 1) / n;
            vertex(geo_->tris, cx, cy, rgb, a);
            vertex(geo_->tris, cx + r * std::cos(t0), cy + r * std::sin(t0), rgb, a);
            vertex(geo_->tris, cx + r * std::cos(t1), cy + r * std::sin(t1), rgb, a);
        }
        return;
    }
    const int x0 = int(cx - r - 1), x1 = int(cx + r + 1), y0 = int(cy - r - 1), y1 = int(cy + r + 1);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) {
            const float d = std::sqrt((float(x) + 0.5f - cx) * (float(x) + 0.5f - cx) + (float(y) + 0.5f - cy) * (float(y) + 0.5f - cy));
            const float cover = std::clamp(r + 0.5f - d, 0.0f, 1.0f);
            if (cover > 0.0f) blend(x, y, rgb, a * cover);
        }
}

}  // namespace schwarm
