#include "CloudGL.h"

#include <epoxy/gl.h>

#include <cstdio>

namespace {

const char* kVertex = R"(#version 300 es
layout (location = 0) in vec2 aPos;
layout (location = 1) in vec4 aCol;
uniform vec4 xform;  // offset x, y (pixels), 2 / width, 2 / height
out vec4 vCol;
void main() {
    gl_Position = vec4((aPos.x + xform.x) * xform.z - 1.0, 1.0 - (aPos.y + xform.y) * xform.w, 0.0, 1.0);
    vCol = aCol;
}
)";

const char* kFragment = R"(#version 300 es
precision mediump float;
in vec4 vCol;
out vec4 fragColor;
void main() { fragColor = vCol; }
)";

unsigned compile(GLenum type, const char* src) {
    const unsigned s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        glGetShaderInfoLog(s, sizeof(log), nullptr, log);
        std::fprintf(stderr, "schwarm: shader: %s\n", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

}  // namespace

CloudGL::~CloudGL() {
    // the host's context may be gone by now; deleting names of a dead context is harmless
    if (!ready_) return;
    glDeleteBuffers(1, &vbo_);
    glDeleteVertexArrays(1, &vao_);
    glDeleteProgram(program_);
}

bool CloudGL::init() {
    if (ready_ || failed_) return ready_;
    const unsigned vs = compile(GL_VERTEX_SHADER, kVertex), fs = compile(GL_FRAGMENT_SHADER, kFragment);
    if (!vs || !fs) {
        failed_ = true;
        return false;
    }
    program_ = glCreateProgram();
    glAttachShader(program_, vs);
    glAttachShader(program_, fs);
    glLinkProgram(program_);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(program_, GL_LINK_STATUS, &ok);
    if (!ok) {
        failed_ = true;
        return false;
    }
    xform_ = glGetUniformLocation(program_, "xform");
    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    ready_ = true;
    return true;
}

void CloudGL::draw(const schwarm::CloudGeometry& g, float ox, float oy, int w, int h, const int clip[4], int vw, int vh) {
    if (w <= 0 || h <= 0 || !init()) return;
    const GLboolean blend = glIsEnabled(GL_BLEND), depth = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean scissor = glIsEnabled(GL_SCISSOR_TEST);
    GLint box[4];
    glGetIntegerv(GL_SCISSOR_BOX, box);
    // keep the lines inside clip (x, y, width, height in editor pixels, y down); GL counts y up
    // and in viewport pixels
    const float sx = float(vw) / float(w), sy = float(vh) / float(h);
    glEnable(GL_SCISSOR_TEST);
    glScissor(GLint(float(clip[0]) * sx), GLint(float(h - clip[1] - clip[3]) * sy), GLsizei(float(clip[2]) * sx),
              GLsizei(float(clip[3]) * sy));
    GLint prog = 0;
    glGetIntegerv(GL_CURRENT_PROGRAM, &prog);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glUseProgram(program_);
    glUniform4f(xform_, ox, oy, 2.0f / float(w), 2.0f / float(h));
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    auto drawArray = [&](const std::vector<float>& v, GLenum mode) {
        if (v.empty()) return;
        glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
        glDrawArrays(mode, 0, GLsizei(v.size() / 6));
    };
    glLineWidth(1.0f);
    drawArray(g.lines, GL_LINES);
    drawArray(g.tris, GL_TRIANGLES);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
    glUseProgram(GLuint(prog));
    if (!blend) glDisable(GL_BLEND);
    glScissor(box[0], box[1], box[2], box[3]);
    if (!scissor) glDisable(GL_SCISSOR_TEST);
    if (depth) glEnable(GL_DEPTH_TEST);
}
