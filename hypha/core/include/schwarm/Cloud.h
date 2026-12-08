// The swarm drawn as one cloud: every particle adds a soft blob to a 3D field, and the surface of
// that field is drawn as contour lines - dense horizontal slices and a few sparse upright ones -
// with the lines at the back hidden. Sounding particles show as small hollow points, exchange
// pairs as grey curves, the play point as a ring with its radius.
//
// Plain C++ (no JUCE): renders into a 32-bit 0xAARRGGBB buffer, so the SSP view and the desktop
// preview tool draw exactly the same picture. Fixed memory after the first frame of a size.
#pragma once

#include <cstdint>
#include <vector>

#include "schwarm/Engine.h"

namespace schwarm {

struct CloudView {
    float yaw = 0.0f;    // radians, turning around the vertical axis
    float tilt = 0.3f;   // radians, looking down onto the cloud
    float depth = 0.5f;  // the swarm's Depth: how deep the cloud is
};

// Instead of pixels, the cloud can hand out its drawing as geometry for the GPU: vertices of
// x, y (pixels in the area), r, g, b, a (0..1).
struct CloudGeometry {
    std::vector<float> lines;  // pairs of vertices
    std::vector<float> tris;   // triples of vertices
    void clear() {
        lines.clear();
        tris.clear();
    }
};

class Cloud {
public:
    // nullptr (default): render() draws pixels. Otherwise render() fills this instead and leaves
    // the pixel buffer alone (px may then be nullptr).
    void setGeometry(CloudGeometry* g) { geo_ = g; }

    // Draws the whole field area (background included). stride in pixels.
    void render(const Snapshot& s, const CloudView& v, uint32_t* px, int w, int h, int stride);

    // After render(): where a field point (0..1 each) lands on screen; depth grows away from you.
    void project(float x, float y, float z, float& sx, float& sy, float& depth) const;

    int segments() const { return int(segs_.size()); }  // contour pieces drawn last frame

private:
    struct Seg {
        float x0, y0, d0, x1, y1, d1;  // screen + depth
        float act;                     // 0..1: how much sounding there
    };

    void worldOf(float x, float y, float z, float& X, float& Y, float& Z) const;
    void projectWorld(float X, float Y, float Z, float& sx, float& sy, float& d) const;
    void splat(const Snapshot& s);
    void contours();
    void addSeg(float X0, float Y0, float Z0, float X1, float Y1, float Z1, float act);
    void depthBuffer(const Snapshot& s);
    void drawSegs();
    void overlay(const Snapshot& s);

    // drawing into the target buffer
    void blend(int x, int y, uint32_t rgb, float a);
    void line(float x0, float y0, float x1, float y1, uint32_t rgb, float a);
    void circle(float cx, float cy, float r, uint32_t rgb, float a, float width);
    void disc(float cx, float cy, float r, uint32_t rgb, float a);

    CloudGeometry* geo_ = nullptr;
    void vertex(std::vector<float>& v, float x, float y, uint32_t rgb, float a);
    uint32_t* px_ = nullptr;
    int w_ = 0, h_ = 0, stride_ = 0;
    CloudView v_;

    // world: x across, y down, z away; sizes in screen pixels before fitting
    float ax_ = 1, ay_ = 1, az_ = 1;
    float cyaw_ = 1, syaw_ = 0, ctilt_ = 1, stilt_ = 0, focal_ = 1;
    float scale_ = 1, offX_ = 0, offY_ = 0;
    float fitS_ = 0, fitX_ = 0, fitY_ = 0;  // smoothed framing (0 = none yet)
    int fitW_ = 0, fitH_ = 0;
    float bx0_ = 0, bx1_ = 0, by0_ = 0, by1_ = 0, bz0_ = 0, bz1_ = 0;  // the cloud's world box
    float rIso_ = 20;  // a resting particle's surface radius (world)
    // one body: particles are drawn pulled in towards the swarm's middle (softly, by how far out
    // they are), and a core blob the size of the swarm holds them together
    float mx_ = 0, my_ = 0, mz_ = 0;   // middle (raw world)
    float sx_ = 1, sy_ = 1, sz_ = 1;   // spread per axis (raw world)
    bool gather_ = false;

    // field grid
    int gx_ = 0, gy_ = 0, gz_ = 0;
    float cell_ = 1, x0_ = 0, y0_ = 0, z0_ = 0;
    std::vector<float> field_, act_;

    std::vector<Seg> segs_;
    std::vector<uint8_t> inside_;  // contours(): per slice value, at or above the level
    int dbW_ = 0, dbH_ = 0;
    std::vector<float> db_;  // nearest surface depth per 3x3 pixels
};

}  // namespace schwarm
