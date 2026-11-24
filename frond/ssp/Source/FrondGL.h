// GPU drawing for Frond's main view, in the SSP host's draw() pass (OpenGL ES 3, after the host has
// drawn the editor image). The editor paints only text in software; the bar view's grid, burst
// trees, dots and the room view are built here as coloured lines and triangles (same approach as
// Hypha's CloudGL). The GL objects are made on the first draw(), when the host's context is current.
#pragma once

#include <atomic>
#include <vector>

#include <juce_graphics/juce_graphics.h>

// Lines and triangles in editor pixels (x right, y down), 6 floats per vertex: x y r g b a.
struct GLGeometry {
    std::vector<float> lines, tris;
    void clear() {
        lines.clear();  // keeps the capacity: no allocation once warmed up
        tris.clear();
    }
    void line(float x1, float y1, float x2, float y2, juce::Colour c, float alpha = 1.0f);
    void rect(float x, float y, float w, float h, juce::Colour c, float alpha = 1.0f);
    void disc(float x, float y, float r, juce::Colour c, float alpha = 1.0f);  // 8 triangles
    void ring(float x, float y, float r, juce::Colour c, float alpha = 1.0f);  // 8 line segments
    void frame(float x, float y, float w, float h, juce::Colour c, float alpha = 1.0f);

private:
    static void put(std::vector<float>& v, float x, float y, juce::Colour c, float alpha);
};

class FrondGL {
public:
    ~FrondGL();
    // draws g (editor of w x h pixels) inside clip (x, y, width, height in editor pixels);
    // vw x vh: the GL viewport
    void draw(const GLGeometry& g, int w, int h, const int clip[4], int vw, int vh);
    bool failed() const { return failed_; }

private:
    bool init();
    unsigned program_ = 0, vao_ = 0, vbo_ = 0;
    int xform_ = -1;
    bool ready_ = false, failed_ = false;
};

// Counters of the host's frame calls (SSPApi.cpp), shown in /tmp/frond-state.txt for diagnostics.
struct FrondFrameStats {
    std::atomic<int> calls{ 0 }, painted{ 0 }, forced{ 0 }, draws{ 0 }, passed{ 0 }, visCalls{ 0 };
};
inline FrondFrameStats& frameStats() {
    static FrondFrameStats s;
    return s;
}

// Implemented by an editor that wants the host's OpenGL pass (see SSPApi.cpp).
struct GLDrawer {
    virtual ~GLDrawer() = default;
    virtual void drawGL(int width, int height) = 0;
    virtual void reportRender(float ms) { (void)ms; }  // the framework's software repaint, for diagnostics
    virtual bool changedSinceLastPaint() { return true; }  // false: the software image may wait
};
