// Draws the cloud's geometry with OpenGL ES 3 in the SSP host's draw() pass, on top of the
// editor image. Created lazily on the first draw() (the host's GL context is current then).
#pragma once

#include <cstdint>

#include "schwarm/Cloud.h"

class CloudGL {
public:
    ~CloudGL();
    // geometry in pixels of the cloud area at (ox, oy) on an editor of w x h, drawn only inside
    // clip (x, y, width, height, editor pixels); vw x vh: the GL viewport
    void draw(const schwarm::CloudGeometry& g, float ox, float oy, int w, int h, const int clip[4], int vw, int vh);
    bool failed() const { return failed_; }

private:
    bool init();
    unsigned program_ = 0, vao_ = 0, vbo_ = 0;
    int xform_ = -1;
    bool ready_ = false, failed_ = false;
};

// Implemented by an editor that wants the host's OpenGL pass.
struct GLDrawer {
    virtual ~GLDrawer() = default;
    virtual void drawGL(int width, int height) = 0;
};
