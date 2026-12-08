#pragma once

#include <utility>

#include "MakeView.h"
#include "MapBrowser.h"
#include "GateClient.h"
#include "ShiftKeys.h"
#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the room seen from above (partials as dots, the speakers in the corners) and the
// 64 partials as bars on the right; one row of four parameters per page, soft buttons below.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void overlay(unsigned char* buffer, int width, int height);  // the moving parts, every frame
    bool overlayActive() const;  // overlay() is running: the software paint leaves the moving parts to it
    bool takeRepaint() { return std::exchange(repaintNow_, false); }  // overlay() took over: paint once

private:
    struct Room {
        float extent, cx, cy, sx, sy;  // room units shown from the centre; centre and scale in pixels
    };
    Room roomGeometry() const;
    void drawRoomMoving(Graphics& g, const PluginProcessor::Snapshot& s, Rectangle<float>* dirty);
    void drawBarsMoving(Graphics& g, const PluginProcessor::Snapshot& s);

    PluginProcessor& processor_;
    PluginProcessor::Snapshot snap_;  // the software paint's
    PluginProcessor::Snapshot live_;  // overlay()'s
    Image room_, bars_;               // overlay layers, transparent
    Rectangle<int> roomDirty_;        // in room_: what the last overlay drew
    double lastOverlay_ = -1e9;
    bool repaintNow_ = false;
    // where each partial was over the last frames, drawn as a fading trail
    static constexpr int kTrail = 10;
    std::array<std::array<Point<float>, kTrail>, spore::kLanes> trail_{};
    std::array<bool, spore::kLanes> trailOn_{};
    int trailHead_ = 0;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, maps, make, about.
//   main : right shift MAPS, left shift ABOUT
//   maps : right shift LOAD, left shift BACK
//   make : right shift MAKE, left shift BACK (to maps)
//   about: right shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate: the main view's moving parts (dots, trails, bars) are drawn by overlay() on every
    // frame, so its software paint waits for a change or 100 ms like the other views; until the
    // overlay runs it paints every frame (not while the module isn't running: nothing moves then)
    double minFrameMs() override {
        // while the overlay runs, the paint keeps the live numbers (limiter, cutoff, CPU) fresh every
        // 250 ms (was 100: 9 full paints a second, Dec 2026)
        if (view_ == V_MAIN && main_->overlayActive() && !processor_.cpuMeter().idle()) return 250.0;
        return view_ == V_MAIN && !main_->overlayActive() && !processor_.cpuMeter().idle() ? 0.0 : 100.0;
    }
    // repaint as soon as a parameter (encoder, MIDI, CV, recall) or the view changed, and once when
    // overlay() takes the moving parts over (the last paint still holds them)
    void reportRender(float ms) override { processor_.reportRender(ms); }
    bool changedSinceLastPaint() override {
        const bool takeOver = view_ == V_MAIN && main_->takeRepaint();
        return watch_.changed(processor_, double(view_)) || takeOver;
    }
    void overlay(unsigned char* buffer, int width, int height) override {
        if (view_ == V_MAIN) main_->overlay(buffer, width, height);
    }

protected:
    using base_type = ssp::BaseViewEditor;
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // every view was drawn twice per frame. Here only the child paint draws it.
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    // the CPU meter in the title line, over every view
    void paintOverChildren(Graphics& g) override { drawCpuMeter(g, processor_.cpuMeter()); }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool) override {}
    void onRightButton(bool) override {}

private:
    enum { V_MAIN, V_MAPS, V_MAKE, V_ABOUT };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<MapBrowser> maps_;
    std::shared_ptr<MakeView> make_;
    std::shared_ptr<AboutView> about_;
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
