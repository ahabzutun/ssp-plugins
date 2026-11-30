// GPU drawing for Frond's main view, in the SSP host's draw() pass (OpenGL ES 3, after the host has
// drawn the editor image). The editor paints only text in software; the bar view's grid, the
// mycelium and the room view are built here as triangles and lines (same approach as Hypha's
// CloudGL). The GL objects are made on the first draw(), when the host's context is current.
//
// The geometry is rebuilt a few times a second; everything that moves between rebuilds is worked
// out by the shaders from each shape's birth time and the time of the frame: a hypha grows out to
// its node and a pulse runs along it, a node pops in with a white-hot flash, its glow flares and
// settles, the playhead sweeps on. So the picture moves at the host's frame rate, smoothly, with
// soft (anti-aliased) edges and glows that add up like light.
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include <juce_graphics/juce_graphics.h>

// Triangles and lines in editor pixels (x right, y down), kStride floats per vertex:
// x y r g b a u v birth mode. Times (birth, the frame's now) are seconds on the view's own clock.
struct GLGeometry {
    enum Mode { FLAT = 0, NODE = 1, STRAND = 2, GLOW = 3, SWEEP = 4 };
    static constexpr int kStride = 10;
    static constexpr float kOld = -1.0e4f;  // the birth of shapes that don't animate
    std::vector<float> lines, tris;
    void clear() {
        lines.clear();  // keeps the capacity: no allocation once warmed up
        tris.clear();
    }
    void line(float x1, float y1, float x2, float y2, juce::Colour c, float alpha = 1.0f);
    void rect(float x, float y, float w, float h, juce::Colour c, float alpha = 1.0f);
    void disc(float x, float y, float r, juce::Colour c, float alpha = 1.0f);  // soft-edged, still
    void ring(float x, float y, float r, juce::Colour c, float alpha = 1.0f);  // 8 line segments
    void frame(float x, float y, float w, float h, juce::Colour c, float alpha = 1.0f);
    // a node: pops in at birth, flashes white-hot, settles to r
    void node(float x, float y, float r, juce::Colour c, float alpha, float birth);
    // a glow around a node: a soft halo added like light, flaring at birth
    void glow(float x, float y, float r, juce::Colour c, float alpha, float birth);
    // a hypha: a tapered strand from (x1, y1) to (x2, y2), w1 wide at the start and w2 at the tip,
    // bent to one side and wavering a little (both from seed), fading toward the tip. From birth it
    // grows out to its tip in 0.16 s, then a pulse of light runs along it.
    void strand(float x1, float y1, float x2, float y2, float w1, float w2, juce::Colour c, float alpha,
                uint32_t seed, float birth = kOld);
    // a bar that moves on at pxPerSecond from where it was at birth, wrapping in the sweep range
    // FrondGL::draw is given (the playhead)
    void sweep(float x, float y, float w, float h, juce::Colour c, float alpha, float birth, float pxPerSecond);

private:
    static void put(std::vector<float>& v, float x, float y, juce::Colour c, float alpha, float u = 0.0f,
                    float w = 0.0f, float birth = kOld, Mode mode = FLAT);
    void quad(float x, float y, float r, float extent, juce::Colour c, float alpha, float birth, Mode mode);
};

class FrondGL {
public:
    ~FrondGL();
    // draws g (editor of w x h pixels) inside clip (x, y, width, height in editor pixels);
    // vw x vh: the GL viewport; now: the frame's time; sweepX, sweepW: where SWEEP shapes wrap
    void draw(const GLGeometry& g, int w, int h, const int clip[4], int vw, int vh, float now, float sweepX,
              float sweepW);
    // debugging on the SSP: the viewport as it is now to a PPM file; what GL said to a text file;
    // shaders again (from /tmp/frond.vert and .frag where those are there)
    static bool capture(int vw, int vh, const std::string& path);
    void writeLog(const std::string& path, float now) const;
    void reloadShaders();
    bool failed() const { return failed_; }

private:
    bool init();
    unsigned compile(unsigned type, const char* src);
    unsigned link(const char* vs, const char* fs);
    std::string log_, lastStats_;
    unsigned program_ = 0, vao_ = 0, vbo_ = 0;
    int xform_ = -1, world_ = -1;
    bool ready_ = false, failed_ = false;
};
