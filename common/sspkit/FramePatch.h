// Draw with JUCE straight into a part of the frame the host shows, from GateClient::overlay()
// (Dec 2026). The moving parts of a view (meters, spectra, lights) go here on every frame, and the
// full software repaint (12-35 ms on the SSP) only runs when something static changed.
//
//   sspkit::FramePatch patch_;
//   void overlay(unsigned char* buffer, int width, int height) override {
//       patch_.draw(buffer, width, height, { 360, 40, 770, 330 }, [&](Graphics& g) { drawMoving(g); });
//   }
//
// draw() copies the area out of the host's buffer into an image, lets `paint` draw on it with the
// screen's coordinates (what is already there stays underneath, alpha blends onto it), and copies
// it back: a few hundred µs for a third of the screen. The repaint must leave that area as the
// background the moving parts go onto (usually: not draw them while the overlay runs), since the
// gate shows its last paint again under every frame's overlay.
//
// The view decides when the overlay "runs" (OverlayState below): while it does, the software paint
// leaves the moving parts out; the first overlay frame only asks for that repaint.
#pragma once

#include <cstring>
#include <utility>

#include <juce_graphics/juce_graphics.h>

#include "CpuMeter.h"
#include "GateClient.h"

namespace sspkit {

class FramePatch {
public:
    template <class Paint>
    void draw(unsigned char* buffer, int width, int height, juce::Rectangle<int> area, Paint&& paint) {
        if (!buffer) return;
        area = area.getIntersection({ 0, 0, width, height });
        if (area.isEmpty()) return;
        if (img_.getWidth() != area.getWidth() || img_.getHeight() != area.getHeight())
            img_ = juce::Image(juce::Image::ARGB, area.getWidth(), area.getHeight(), false, juce::SoftwareImageType());
        const size_t rowBytes = size_t(area.getWidth()) * 4;
        auto at = [&](auto* base, int y) { return base + (size_t(area.getY() + y) * size_t(width) + size_t(area.getX())) * 4; };
        // what is under the overlay: the gate's copy of the last paint (ordinary memory) when there is
        // one, else the host's buffer (which may be slow to read: it is the display's)
        const auto& fb = frameBase();
        const unsigned char* under = fb.pixels && fb.width == width && fb.height == height ? fb.pixels : buffer;
        auto& st = frameStats();
        double t = juce::Time::getMillisecondCounterHiRes();
        auto lap = [&](std::atomic<uint64_t>& acc) {
            const double now = juce::Time::getMillisecondCounterHiRes();
            acc.fetch_add(now > t ? uint64_t((now - t) * 1000.0) : 0, std::memory_order_relaxed);
            t = now;
        };
        {  // the host's buffer is B G R A per pixel, like JUCE's ARGB in memory
            const juce::Image::BitmapData bd(img_, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < area.getHeight(); ++y) std::memcpy(bd.getLinePointer(y), at(under, y), rowBytes);
        }
        lap(st.patchInUs);
        {
            juce::Graphics g(img_);
            g.setOrigin(-area.getX(), -area.getY());
            paint(g);
        }
        lap(st.patchDrawUs);
        {
            const juce::Image::BitmapData bd(img_, juce::Image::BitmapData::readOnly);
            for (int y = 0; y < area.getHeight(); ++y) std::memcpy(at(buffer, y), bd.getLinePointer(y), rowBytes);
        }
        frameCover().add(area);  // written completely: the gate may leave it out next frame
        lap(st.patchOutUs);
    }

    // As draw(), with the parts of the area that don't move kept ready: `still` draws them once onto
    // what is under the overlay, and that image is reused until the gate paints again or `key`
    // changes (anything `still` shows that no parameter covers, e.g. a tuning or which inputs are
    // patched). Every frame then copies it and only `moving` draws. The result is the same as
    // draw() with still then moving: the same steps on the same pixels.
    // movingMs > 0: the moving parts are drawn at most that often; on the frames between, the last
    // result is copied out again (a view that animated at the gate's 100 ms pace keeps its look).
    template <class Still, class Moving>
    void drawCached(unsigned char* buffer, int width, int height, juce::Rectangle<int> area, double key, Still&& still,
                    Moving&& moving, double movingMs = 0.0) {
        if (!buffer) return;
        const auto clipped = area.getIntersection({ 0, 0, width, height });
        if (clipped.isEmpty()) return;
        const uint32_t painted = frameStats().totalPainted.load(std::memory_order_relaxed);
        const bool cacheOk = cache_.getWidth() == clipped.getWidth() && cache_.getHeight() == clipped.getHeight() &&
                             key == key_ && painted == painted_ && clipped == cacheArea_;
        const double now0 = juce::Time::getMillisecondCounterHiRes();
        if (cacheOk && movingMs > 0.0 && now0 - lastMoving_ < movingMs && img_.getWidth() == clipped.getWidth()) {
            copyOut(buffer, width, clipped);  // the last frame's result again
            return;
        }
        lastMoving_ = now0;
        if (!cacheOk) {
            draw(buffer, width, height, clipped, still);  // still onto the base, into img_ (and the buffer)
            cache_ = img_.createCopy();
            key_ = key, painted_ = painted, cacheArea_ = clipped;
        } else {
            auto& st = frameStats();
            const double t0 = juce::Time::getMillisecondCounterHiRes();
            const juce::Image::BitmapData from(cache_, juce::Image::BitmapData::readOnly);
            const juce::Image::BitmapData to(img_, juce::Image::BitmapData::writeOnly);
            for (int y = 0; y < clipped.getHeight(); ++y)
                std::memcpy(to.getLinePointer(y), from.getLinePointer(y), size_t(clipped.getWidth()) * 4);
            const double t1 = juce::Time::getMillisecondCounterHiRes();
            st.patchInUs.fetch_add(t1 > t0 ? uint64_t((t1 - t0) * 1000.0) : 0, std::memory_order_relaxed);
        }
        // the moving parts onto the copy, then out to the host's buffer
        auto& st = frameStats();
        double t = juce::Time::getMillisecondCounterHiRes();
        {
            juce::Graphics g(img_);
            g.setOrigin(-clipped.getX(), -clipped.getY());
            moving(g);
        }
        const double now = juce::Time::getMillisecondCounterHiRes();
        st.patchDrawUs.fetch_add(now > t ? uint64_t((now - t) * 1000.0) : 0, std::memory_order_relaxed);
        copyOut(buffer, width, clipped);
    }

    // Shows the last drawCached() result again, without drawing, when it is still valid (same area
    // and key, no paint since). For views that know when their moving parts changed. False: draw.
    bool showLast(unsigned char* buffer, int width, int height, juce::Rectangle<int> area, double key) {
        if (!buffer) return false;
        const auto clipped = area.getIntersection({ 0, 0, width, height });
        const uint32_t painted = frameStats().totalPainted.load(std::memory_order_relaxed);
        if (clipped.isEmpty() || clipped != cacheArea_ || key != key_ || painted != painted_ ||
            img_.getWidth() != clipped.getWidth() || img_.getHeight() != clipped.getHeight())
            return false;
        copyOut(buffer, width, clipped);
        return true;
    }

private:
    void copyOut(unsigned char* buffer, int width, juce::Rectangle<int> area) {
        const double t = juce::Time::getMillisecondCounterHiRes();
        {
            const juce::Image::BitmapData bd(img_, juce::Image::BitmapData::readOnly);
            const size_t rowBytes = size_t(area.getWidth()) * 4;
            for (int y = 0; y < area.getHeight(); ++y)
                std::memcpy(buffer + (size_t(area.getY() + y) * size_t(width) + size_t(area.getX())) * 4,
                            bd.getLinePointer(y), rowBytes);
        }
        frameCover().add(area);  // written completely: the gate may leave it out next frame
        const double now = juce::Time::getMillisecondCounterHiRes();
        frameStats().patchOutUs.fetch_add(now > t ? uint64_t((now - t) * 1000.0) : 0, std::memory_order_relaxed);
    }

    juce::Image img_, cache_;
    juce::Rectangle<int> cacheArea_;
    double key_ = 0.0, lastMoving_ = -1e9;
    uint32_t painted_ = 0xffffffffu;
};

// The title line's CPU meter (CpuMeter.h, drawCpuMeter) drawn into the host's frame, so that a
// view's software paint need not run every 250 ms only to keep the meter fresh (Dec 2026: most
// modules repainted their whole view 4 times a second for it). While a view draws it here, its
// paint leaves it out:
//   paintOverChildren:  if (!overlayRunning) drawCpuMeter(g, meter);
//   overlay():          if (overlayRunning) cpuPatch_.draw(buffer, width, height, meter);
class CpuMeterPatch {
public:
    void draw(unsigned char* buffer, int width, int height, const CpuMeter& m, int right = 1490) {
        patch_.drawCached(buffer, width, height, { right - 330, 6, 330, 30 }, double(right), [](juce::Graphics&) {},
                          [&](juce::Graphics& g) { drawCpuMeter(g, m, right); }, 250.0);
    }

private:
    FramePatch patch_;
};

// When a view's overlay is running, and the repaints that hand the moving parts over and back.
//   in overlay():  if (!state.frame(idle)) return;   then draw the moving parts
//   in the paint:  if (!state.active()) drawMoving(g);   (the paint draws them itself otherwise)
//   in changedSinceLastPaint(): || state.takeRepaint()
class OverlayState {
public:
    // once per overlay call; false: don't draw this frame (just started, or nothing moves: idle)
    bool frame(bool idle) {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (idle) {
            if (active()) repaint_ = true;  // the last paint lacks the moving parts: paint them again
            last_ = -1e9;
            return false;
        }
        const bool was = active();
        last_ = now;
        if (!was) {  // the paint under this frame still holds the moving parts: repaint without them
            repaint_ = true;
            return false;
        }
        frames().overlays.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    bool active() const { return juce::Time::getMillisecondCounterHiRes() - last_ < 500.0; }
    bool takeRepaint() { return std::exchange(repaint_, false); }

private:
    static FrameStats& frames() { return frameStats(); }
    double last_ = -1e9;
    bool repaint_ = false;
};

}  // namespace sspkit
