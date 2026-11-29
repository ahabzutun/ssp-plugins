// What a plugin editor tells the repaint gate (EditorGate.h). Include this from PluginEditor.h and
// derive the full-screen editor from sspkit::GateClient; the compact UI and the host's system
// screen don't, and are passed through ungated.
#pragma once

#include <atomic>
#include <cmath>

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
struct FrameStats {
    std::atomic<int> calls{ 0 }, painted{ 0 }, forced{ 0 }, draws{ 0 }, passed{ 0 }, visCalls{ 0 }, overlays{ 0 };
};
inline FrameStats& frameStats() {
    static FrameStats s;
    return s;
}

}  // namespace sspkit
