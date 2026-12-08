// What a plugin editor tells the repaint gate (EditorGate.h). Include this from PluginEditor.h and
// derive the full-screen editor from sspkit::GateClient; the compact UI and the host's system
// screen don't, and are passed through ungated.
#pragma once

#include <atomic>
#include <cmath>
#include <cstdint>

#include <juce_audio_processors/juce_audio_processors.h>

namespace sspkit {

struct GateClient {
    virtual ~GateClient() = default;

    // Shortest time between two software repaints while nothing changed (ms). 0 = paint every frame:
    // use it for a view whose animation is drawn in the software paint (trails, flashes, geometry).
    // Buttons, encoders and showing the screen always paint the next frame.
    virtual double minFrameMs() { return 100.0; }

    // Asked on every frame: true = something on screen changed, paint this frame.
    virtual bool changedSinceLastPaint() { return false; }

    // A button (0-7: the soft buttons, then the others) or an encoder (turned or pressed): paint the
    // next frame? A view whose overlay shows what these change (parameter values, button states) can
    // say no (Hypha, Dec 2026: a Touch button played by hand repainted the whole view ~8 times a second).
    enum class Input { Button, EncoderPressed, EncoderTurned };
    virtual bool repaintOnInput(Input kind, int n) {
        (void)kind, (void)n;
        return true;
    }

    // After the frame's image is in the host's buffer, painted or copied: per-frame pixels written
    // straight into it (B G R A), e.g. Thrum's meters. Keep it well under a millisecond.
    virtual void overlay(unsigned char* buffer, int width, int height) {
        (void)buffer, (void)width, (void)height;
    }

    // The host's OpenGL ES pass (only with a GL mode in GateOptions).
    virtual void drawGL(int width, int height) { (void)width, (void)height; }

    // How long the whole software repaint took (diagnostics).
    virtual void reportRender(float ms) { (void)ms; }
};

// A cheap fingerprint of every parameter value plus anything else the screen shows (view, step,
// hit counters): changed() is true once after any of them moved. A few hundred floats a frame.
class ParamWatch {
public:
    bool changed(juce::AudioProcessor& p, double extra = 0.0) {
        double key = extra * 7919.0;
        int i = 1;
        for (auto* prm : p.getParameters()) key += double(prm->getValue()) * double(i++ * 31 + 7);
        if (key == key_) return false;
        key_ = key;
        return true;
    }

private:
    double key_ = std::nan("");
};

// Counters of the host's frame calls, for a module's /tmp/<name>-state.txt (one set per .so).
// The first set is reset by whoever reads it (the debug files); the totals below never are
// (PerfDump.h reads differences): frames, software repaints, GL passes, and the UI thread's time
// in the gate in µs: repainting, copying the last image, overlays, GL.
struct FrameStats {
    std::atomic<int> calls{ 0 }, painted{ 0 }, forced{ 0 }, draws{ 0 }, passed{ 0 }, visCalls{ 0 }, overlays{ 0 };
    std::atomic<uint32_t> totalFrames{ 0 }, totalPainted{ 0 }, totalGL{ 0 };
    std::atomic<uint64_t> paintUs{ 0 }, copyUs{ 0 }, overlayUs{ 0 }, glUs{ 0 };
    // FramePatch.h, inside the overlay time: copying the area in, drawing, copying it back out
    std::atomic<uint64_t> patchInUs{ 0 }, patchDrawUs{ 0 }, patchOutUs{ 0 };
};
inline FrameStats& frameStats() {
    static FrameStats s;
    return s;
}

// The gate's own copy of the last paint (ordinary memory), set while overlay() runs: what the host's
// buffer holds under the overlay. FramePatch reads from here instead of the host's buffer.
struct FrameBase {
    const unsigned char* pixels = nullptr;
    int width = 0, height = 0;
};
inline FrameBase& frameBase() {
    static FrameBase b;
    return b;
}

// The areas an overlay wrote completely this frame (FramePatch registers each copy-out). The gate
// leaves those areas out of its copy of the last image on the next frame (the overlay writes them
// anyway: half of Veya's frame), and copies any it was not redrawn after the overlay ran.
struct FrameCover {
    static constexpr int kMax = 8;
    juce::Rectangle<int> rects[kMax];
    int n = 0;
    void add(juce::Rectangle<int> r) {
        if (n < kMax && !r.isEmpty()) rects[n++] = r;
    }
    bool has(juce::Rectangle<int> r) const {
        for (int i = 0; i < n; ++i)
            if (rects[i] == r) return true;
        return false;
    }
};
inline FrameCover& frameCover() {
    static FrameCover c;
    return c;
}

}  // namespace sspkit
