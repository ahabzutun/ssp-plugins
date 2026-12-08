// The repaint gate, shared by every module. Include it in SSPApi.cpp only, after "SSPApi.h" (that
// header defines functions and may appear in one file per plugin):
//
//   return new sspkit::GatedPluginInterface(new PluginProcessor(), { "frond", sspkit::GateOptions::GLWhenShown });
//
// Why: the host asks for the editor image ~17-18 times a second and TheTechnobear's framework then
// repaints the whole 1600 x 480 editor in software (12-15 ms a frame on the SSP, the biggest cost of
// having a module's screen open). The gate repaints right away after a button, an encoder, the
// screen being shown or GateClient::changedSinceLastPaint(), otherwise at most every
// GateClient::minFrameMs(). In between it copies the last image into the host's buffer: the buffer
// is shared with other editors and not cleared, so it must always be written. On every frame the
// client may then draw an overlay into the buffer, and the host's draw() pass may reach its GL code.
// Editors that are no GateClient (the compact UI, the system screen) are passed through.
//
// Diagnostics: touch /tmp/<name>-snap on the SSP -> the next frame (overlay included) is written to
// /tmp/<name>-screen.raw (width x height, B G R A) and the trigger is removed. Convert with PIL:
// Image.frombytes('RGBA', (1600, 480), data, 'raw', 'BGRA').
// touch /tmp/<name>-uiprof: a sampling profile of the screen's thread (UiProfiler.h).
#pragma once

#include "GateClient.h"
#include "UiProfiler.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace sspkit {

struct GateOptions {
    const char* name = "plugin";  // for /tmp/<name>-snap
    enum GL {
        NoGL,            // draw() goes to TheTechnobear's interface (empty)
        GLWhenRendered,  // drawGL once after each renderToImage (Hypha)
        GLWhenShown,     // drawGL while renderToImage came within 500 ms (Frond)
    } gl = NoGL;
};

class EditorGate : public SSPExtendedApi::PluginEditorInterface {
public:
    EditorGate(Percussa::SSP::PluginEditorInterface* inner, GateOptions opt)
        : inner_(static_cast<SSPExtendedApi::PluginEditorInterface*>(inner)), opt_(opt) {
        snapReq_ = std::string("/tmp/") + opt_.name + "-snap";
        snapOut_ = std::string("/tmp/") + opt_.name + "-screen.raw";
    }

    void frameStart() override { inner_->frameStart(); }

    void visibilityChanged(bool b) override {
        inner_->visibilityChanged(b);
        frameStats().visCalls.fetch_add(1, std::memory_order_relaxed);
        if (b != visible_) force_ = true;
        visible_ = b;
    }

    void renderToImage(unsigned char* buffer, int width, int height) override {
        uiProf_.frame(opt_.name);  // touch /tmp/<name>-uiprof: sample this thread (UiProfiler.h)
        auto& st = frameStats();
        st.calls.fetch_add(1, std::memory_order_relaxed);
        const double now = juce::Time::getMillisecondCounterHiRes();
        auto* client = dynamic_cast<GateClient*>(inner_->editorComponent());
        const size_t bytes = size_t(width) * size_t(height) * 4;
        const bool same = width == lastW_ && height == lastH_ && last_.size() == bytes;
        const bool changed = client && client->changedSinceLastPaint();  // asked every frame
        st.totalFrames.fetch_add(1, std::memory_order_relaxed);
        bool skipped = false;
        if (client && buffer && !force_ && same && !changed && now - lastRender_ < client->minFrameMs()) {
            // the last image, ~1 ms; without the areas the overlay rewrote last frame (it will again)
            copyExcept(buffer, width, height, covered_, nCovered_);
            skipped = nCovered_ > 0;
            st.copyUs.fetch_add(micros(now), std::memory_order_relaxed);
        } else {
            if (force_) st.forced.fetch_add(1, std::memory_order_relaxed);
            st.painted.fetch_add(1, std::memory_order_relaxed);
            inner_->renderToImage(buffer, width, height);
            const double end = juce::Time::getMillisecondCounterHiRes();
            if (client && buffer) {
                last_.resize(bytes);  // allocates only when the size changes
                std::memcpy(last_.data(), buffer, bytes);
            }
            lastRender_ = now;
            lastW_ = width, lastH_ = height;
            force_ = false;
            if (client) client->reportRender(float(end - now));
            st.totalPainted.fetch_add(1, std::memory_order_relaxed);
            st.paintUs.fetch_add(micros(now), std::memory_order_relaxed);  // repaint + keeping the copy
        }
        shown_ = juce::Time::getMillisecondCounterHiRes();  // after the paint: a slow one can't switch GL off
        rendered_ = true;
        if (client && buffer) {
            const double t0 = shown_;
            if (last_.size() == bytes) frameBase() = { last_.data(), width, height };  // = what is in buffer now
            auto& cover = frameCover();
            cover.n = 0;
            client->overlay(buffer, width, height);
            frameBase() = {};
            // left out of the copy but not redrawn (the overlay went idle): the last image there too
            if (skipped && last_.size() == bytes)
                for (int i = 0; i < nCovered_; ++i)
                    if (!cover.has(covered_[i])) copyRect(buffer, width, covered_[i]);
            nCovered_ = 0;
            for (int i = 0; i < cover.n; ++i)
                if (cover.rects[i].getRight() <= width && cover.rects[i].getBottom() <= height)
                    covered_[nCovered_++] = cover.rects[i];
            st.overlayUs.fetch_add(micros(t0), std::memory_order_relaxed);
        } else {
            nCovered_ = 0;
        }
        snapshot(buffer, width, height);
    }

    void draw(int width, int height) override {
        auto& st = frameStats();
        st.draws.fetch_add(1, std::memory_order_relaxed);
        if (opt_.gl == GateOptions::NoGL) {
            inner_->draw(width, height);
            return;
        }
        if (opt_.gl == GateOptions::GLWhenRendered) {
            if (!rendered_) return;
            rendered_ = false;
        } else if (juce::Time::getMillisecondCounterHiRes() - shown_ > 500.0) {
            return;  // the editor is not on screen (renderToImage is called just then)
        }
        if (auto* client = dynamic_cast<GateClient*>(inner_->editorComponent())) {
            st.passed.fetch_add(1, std::memory_order_relaxed);
            st.totalGL.fetch_add(1, std::memory_order_relaxed);
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            client->drawGL(width, height);
            st.glUs.fetch_add(micros(t0), std::memory_order_relaxed);
        }
    }

    juce::Component* editorComponent() override { return inner_->editorComponent(); }
    void poke() { force_ = true; }  // paint the next frame
    // a button or encoder: paint the next frame, unless the client's overlay shows the change
    void input(GateClient::Input kind, int n) {
        if (auto* client = dynamic_cast<GateClient*>(inner_->editorComponent()))
            if (!client->repaintOnInput(kind, n)) return;
        force_ = true;
    }

private:
    UiProfiler uiProf_;
    juce::Rectangle<int> covered_[FrameCover::kMax];  // what the overlay wrote last frame
    int nCovered_ = 0;

    // last_ into the buffer, row by row, leaving out the given areas
    void copyExcept(unsigned char* buffer, int width, int height, const juce::Rectangle<int>* skip, int n) {
        if (n == 0) {
            std::memcpy(buffer, last_.data(), size_t(width) * size_t(height) * 4);
            return;
        }
        int xs[2 * FrameCover::kMax + 2];
        for (int y = 0; y < height; ++y) {
            int m = 0;  // the skipped spans of this row, sorted by start
            for (int i = 0; i < n; ++i)
                if (y >= skip[i].getY() && y < skip[i].getBottom()) {
                    int k = m;
                    while (k > 0 && xs[2 * (k - 1)] > skip[i].getX()) {
                        xs[2 * k] = xs[2 * (k - 1)], xs[2 * k + 1] = xs[2 * (k - 1) + 1];
                        --k;
                    }
                    xs[2 * k] = skip[i].getX(), xs[2 * k + 1] = skip[i].getRight();
                    ++m;
                }
            const size_t row = size_t(y) * size_t(width) * 4;
            int x = 0;
            for (int k = 0; k < m; ++k) {
                if (xs[2 * k] > x) std::memcpy(buffer + row + size_t(x) * 4, last_.data() + row + size_t(x) * 4, size_t(xs[2 * k] - x) * 4);
                x = std::max(x, xs[2 * k + 1]);
            }
            if (x < width) std::memcpy(buffer + row + size_t(x) * 4, last_.data() + row + size_t(x) * 4, size_t(width - x) * 4);
        }
    }
    void copyRect(unsigned char* buffer, int width, juce::Rectangle<int> r) {
        for (int y = r.getY(); y < r.getBottom(); ++y) {
            const size_t o = (size_t(y) * size_t(width) + size_t(r.getX())) * 4;
            std::memcpy(buffer + o, last_.data() + o, size_t(r.getWidth()) * 4);
        }
    }
    static uint64_t micros(double sinceMs) {  // µs from a getMillisecondCounterHiRes() reading to now
        const double d = juce::Time::getMillisecondCounterHiRes() - sinceMs;
        return d > 0.0 ? uint64_t(d * 1000.0) : 0;
    }

    void snapshot(const unsigned char* buffer, int width, int height) {
        if (!buffer || ++snapCount_ % 16 != 0) return;  // ~1 check a second
        if (std::FILE* t = std::fopen(snapReq_.c_str(), "r")) {
            std::fclose(t);
            std::remove(snapReq_.c_str());
            if (std::FILE* f = std::fopen(snapOut_.c_str(), "wb")) {
                std::fwrite(buffer, 1, size_t(width) * size_t(height) * 4, f);
                std::fclose(f);
            }
        }
    }

    SSPExtendedApi::PluginEditorInterface* inner_;  // owned by SSP_PluginInterface
    GateOptions opt_;
    std::string snapReq_, snapOut_;
    std::vector<unsigned char> last_;  // the last painted image (without the overlay)
    double lastRender_ = 0.0, shown_ = 0.0;
    int lastW_ = 0, lastH_ = 0;
    unsigned snapCount_ = 0;
    std::atomic<bool> force_{ true };
    bool visible_ = false, rendered_ = false;
};

// TheTechnobear's plugin interface with the gate around its editor.
class GatedPluginInterface : public SSP_PluginInterface {
public:
    GatedPluginInterface(PluginProcessor* p, GateOptions opt) : SSP_PluginInterface(p), opt_(opt) {}
    ~GatedPluginInterface() override { delete gate_; }  // the base deletes the inner one
    void buttonPressed(int n, bool val) override {
        SSP_PluginInterface::buttonPressed(n, val);
        if (gate_) gate_->input(GateClient::Input::Button, n);
    }
    void encoderPressed(int n, bool val) override {
        SSP_PluginInterface::encoderPressed(n, val);
        if (gate_) gate_->input(GateClient::Input::EncoderPressed, n);
    }
    void encoderTurned(int n, int val) override {
        SSP_PluginInterface::encoderTurned(n, val);
        if (gate_) gate_->input(GateClient::Input::EncoderTurned, n);
    }
    Percussa::SSP::PluginEditorInterface* getEditor() override {
        if (!gate_) gate_ = new EditorGate(SSP_PluginInterface::getEditor(), opt_);
        return gate_;
    }

private:
    GateOptions opt_;
    EditorGate* gate_ = nullptr;
};

}  // namespace sspkit
