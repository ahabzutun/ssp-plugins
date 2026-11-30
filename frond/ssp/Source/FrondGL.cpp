#include "FrondGL.h"

#include <epoxy/gl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <sstream>

namespace {

const char* kVertex = R"(#version 300 es
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec4 aCol;
layout (location = 2) in vec2 aUv;
layout (location = 3) in vec2 aAnim;  // birth, mode
uniform vec4 xform;  // 2 / width, 2 / height
uniform vec4 world;  // now, sweep x, sweep width
out vec4 vCol;
out vec2 vUv;
out float vAge;
out float vMode;
void main() {
    vec2 p = aPos;
    vAge = world.x - aAnim.x;
    vMode = aAnim.y;
    if (aAnim.y > 3.5) {  // the playhead sweeps on: its left edge wraps, the quad moves as one
        p.x = world.y + mod(aPos.x - world.y + vAge * aUv.x, world.z) + aUv.y;
    }
    gl_Position = vec4(p.x * xform.x - 1.0, 1.0 - p.y * xform.y, 0.0, 1.0);
    vCol = aCol;
    vUv = aUv;
}
)";

// Output is premultiplied (blend ONE, ONE_MINUS_SRC_ALPHA); a glow writes alpha 0, so it adds.
// Derivatives are taken first, for every fragment (not after a discard or inside a branch).
const char* kFragment = R"(#version 300 es
precision highp float;
in vec4 vCol;
in vec2 vUv;
in float vAge;
in float vMode;
out vec4 fragColor;
void main() {
    float rr = length(vUv);
    float fwR = max(fwidth(rr), 1e-3);
    float fwV = max(fwidth(vUv.y), 1e-3);
    vec3 c = vCol.rgb;
    float a = vCol.a;
    float t = vAge;
    if (vMode > 0.5 && vMode < 1.5) {  // node: pops in, flashes white, settles
        if (t < 0.0) discard;
        float scale = max(min(1.0, t * 30.0) * (1.0 + 0.55 * exp(-t * 11.0)), 1e-3);
        float r = rr / scale;
        a *= clamp((1.0 - r) * scale / fwR, 0.0, 1.0);
        float hot = exp(-t * 9.0);
        c = mix(c, vec3(1.0), 0.7 * hot) * (1.0 + 0.35 * clamp(1.0 - r, 0.0, 1.0));
    } else if (vMode > 1.5 && vMode < 2.5) {  // hypha: grows to its tip, then a pulse runs along it
        float grow = clamp(t / 0.16, 0.0, 1.0);
        if (vUv.x > grow) discard;
        a *= clamp((1.0 - abs(vUv.y)) / fwV, 0.0, 1.0);
        float d = (grow - vUv.x) * 12.0;
        float tip = exp(-d * d) * (1.0 - smoothstep(0.85, 1.0, grow));
        float pc = (t - 0.16) / 0.5;
        float q = (vUv.x - pc) * 9.0;
        float pulse = (pc > -0.2 && pc < 1.3) ? exp(-q * q) : 0.0;
        float lit = tip + 0.8 * pulse;
        c = min(mix(c, vec3(1.0), 0.45 * lit), vec3(1.0));
        a = min(1.0, a * (1.0 + 1.6 * lit));
    } else if (vMode > 2.5 && vMode < 3.5) {  // glow: added like light, flaring when the node is born
        if (t < 0.0) discard;
        float g = exp(-rr * rr * 3.2) * (1.0 + 2.2 * exp(-t * 7.0));
        fragColor = vec4(min(c * a * g, vec3(1.0)), 0.0);
        return;
    }
    a = clamp(a, 0.0, 1.0);
    fragColor = vec4(c * a, a);
}
)";

std::string readFile(const char* path) {
    std::ifstream f(path);
    if (!f) return {};
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

}  // namespace

unsigned FrondGL::compile(unsigned type, const char* src) {
    const unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        log_ += std::string(type == GL_VERTEX_SHADER ? "vertex" : "fragment") + " shader: " + log + "\n";
        std::fprintf(stderr, "frond: shader: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

unsigned FrondGL::link(const char* vsSrc, const char* fsSrc) {
    const unsigned vs = compile(GL_VERTEX_SHADER, vsSrc), fs = compile(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    const unsigned p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        log_ += std::string("link: ") + log + "\n";
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

// ---- renderer ----

FrondGL::~FrondGL() {
    // the host's context may be gone by now; deleting names of a dead context is harmless
    if (!ready_) return;
    glDeleteBuffers(1, &vbo_);
    glDeleteVertexArrays(1, &vao_);
    glDeleteProgram(program_);
}

bool FrondGL::init() {
    if (ready_ || failed_) return ready_;
    program_ = link(kVertex, kFragment);
    if (!program_) {
        failed_ = true;
        return false;
    }
    xform_ = glGetUniformLocation(program_, "xform");
    world_ = glGetUniformLocation(program_, "world");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    const GLsizei stride = GLGeometry::kStride * sizeof(float);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(6 * sizeof(float)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 2, GL_FLOAT, GL_FALSE, stride, reinterpret_cast<void*>(8 * sizeof(float)));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    ready_ = true;
    return true;
}

// Debugging on the SSP: /tmp/frond.vert and /tmp/frond.frag, if there, replace the built-in
// shaders (either one alone too); a program that fails keeps the one before.
void FrondGL::reloadShaders() {
    if (!ready_) return;
    const std::string v = readFile("/tmp/frond.vert"), f = readFile("/tmp/frond.frag");
    log_ += "reload: vertex " + std::string(v.empty() ? "built-in" : "/tmp/frond.vert") + ", fragment "
            + (f.empty() ? "built-in" : "/tmp/frond.frag") + "\n";
    const unsigned p = link(v.empty() ? kVertex : v.c_str(), f.empty() ? kFragment : f.c_str());
    if (!p) {
        log_ += "reload failed: keeping the program before\n";
        return;
    }
    glDeleteProgram(program_);
    program_ = p;
    xform_ = glGetUniformLocation(program_, "xform");
    world_ = glGetUniformLocation(program_, "world");
    log_ += "reload ok\n";
}

void FrondGL::draw(const GLGeometry& g, int w, int h, const int clip[4], int vw, int vh, float now, float sweepX,
                   float sweepW) {
    if (w <= 0 || h <= 0 || !init()) return;
    while (glGetError() != GL_NO_ERROR) {}  // not ours
    const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST), cull = glIsEnabled(GL_CULL_FACE);
    GLint box[4];
    glGetIntegerv(GL_SCISSOR_BOX, box);
    // clip: editor pixels, y down; GL: viewport pixels, y up
    const float sx = float(vw) / float(w), sy = float(vh) / float(h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(GLint(float(clip[0]) * sx), GLint(float(h - clip[1] - clip[3]) * sy), GLsizei(float(clip[2]) * sx),
              GLsizei(float(clip[3]) * sy));
    GLint prog = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    GLint src = 0, dst = 0, srcA = 0, dstA = 0;
    glGetIntegerv(GL_BLEND_SRC_RGB, &src);
    glGetIntegerv(GL_BLEND_DST_RGB, &dst);
    glGetIntegerv(GL_BLEND_SRC_ALPHA, &srcA);
    glGetIntegerv(GL_BLEND_DST_ALPHA, &dstA);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);  // premultiplied: glows add
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);  // strands and quads come in either winding
    glUseProgram(program_);
    glUniform4f(xform_, 2.0f / float(w), 2.0f / float(h), 0.0f, 0.0f);
    glUniform4f(world_, now, sweepX, std::max(1.0f, sweepW), 0.0f);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    std::string stats;
    // In chunks of at most 64 KB of vertices: a whole frame can run to megabytes, and one upload that
    // big can fail on the SSP's GPU (nothing of it is drawn then). Each chunk orphans the buffer,
    // so the driver never waits for the draw before.
    auto drawArray = [&](const std::vector<float>& v, GLenum mode, int perPrimitive, const char* name) {
        if (v.empty()) return;
        const size_t chunk = size_t(GLGeometry::kStride * perPrimitive * (16384 / (GLGeometry::kStride * perPrimitive)));
        GLenum e1 = GL_NO_ERROR, e2 = GL_NO_ERROR;
        int calls = 0;
        for (size_t at = 0; at < v.size(); at += chunk) {
            const size_t n = std::min(chunk, v.size() - at);
            glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(chunk * sizeof(float)), nullptr, GL_STREAM_DRAW);
            glBufferSubData(GL_ARRAY_BUFFER, 0, GLsizeiptr(n * sizeof(float)), v.data() + at);
            if (const GLenum e = glGetError()) e1 = e;
            glDrawArrays(mode, 0, GLsizei(n / GLGeometry::kStride));
            if (const GLenum e = glGetError()) e2 = e;
            ++calls;
        }
        char line[200];
        std::snprintf(line, sizeof line, "%s: %zu vertices (%zu KB) in %d draws, errors upload 0x%x draw 0x%x\n",
                      name, v.size() / GLGeometry::kStride, v.size() * sizeof(float) / 1024, calls, e1, e2);
        stats += line;
    };
    glLineWidth(1.0f);
    drawArray(g.tris, GL_TRIANGLES, 3, "triangles");
    drawArray(g.lines, GL_LINES, 2, "lines");
    lastStats_ = stats;
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(GLuint(prog));
    glBlendFuncSeparate(GLenum(src), GLenum(dst), GLenum(srcA), GLenum(dstA));
    if (!blend) glDisable(GL_BLEND);
    glScissor(box[0], box[1], box[2], box[3]);
    if (!scissor) glDisable(GL_SCISSOR_TEST);
    if (depth) glEnable(GL_DEPTH_TEST);
    if (cull) glEnable(GL_CULL_FACE);
}

void FrondGL::writeLog(const std::string& path, float now) const {
    FILE* f = std::fopen(path.c_str(), "w");
    if (!f) return;
    auto str = [](GLenum n) {
        const GLubyte* s = glGetString(n);
        return s ? reinterpret_cast<const char*>(s) : "?";
    };
    std::fprintf(f, "renderer %s\nversion %s\nglsl %s\nready %d failed %d now %.3f\n%s%s", str(GL_RENDERER),
                 str(GL_VERSION), str(GL_SHADING_LANGUAGE_VERSION), int(ready_), int(failed_), double(now),
                 lastStats_.c_str(), log_.c_str());
    std::fclose(f);
}

bool FrondGL::capture(int vw, int vh, const std::string& path) {
    if (vw <= 0 || vh <= 0) return false;
    std::vector<unsigned char> px(size_t(vw) * size_t(vh) * 4);
    glReadPixels(0, 0, vw, vh, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fprintf(f, "P6\n%d %d\n255\n", vw, vh);
    for (int y = vh - 1; y >= 0; --y)  // GL rows go up
        for (int x = 0; x < vw; ++x) std::fwrite(&px[(size_t(y) * size_t(vw) + size_t(x)) * 4], 1, 3, f);
    std::fclose(f);
    return true;
}
