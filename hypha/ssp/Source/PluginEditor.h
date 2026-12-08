#pragma once

#include "MakeView.h"
#include "PackBrowser.h"
#include "FramePatch.h"
#include "GateClient.h"
#include "ShiftKeys.h"
#include "PluginProcessor.h"
#include "schwarm/Cloud.h"
#include "CloudGL.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the cloud across the top (MYCEL's look: contour lines of the whole swarm, the
// sounding points, exchange curves, the play point), status in its corners, one row of four
// parameters per page (up/down), and the soft buttons PLAY, AUTO, HOLD, NEXT, FOLLOW.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void drawGL(int width, int height);  // the host's OpenGL pass (UI thread, every frame)
    // the cloud is drawn by the GPU: built and drawn in drawGL every frame, so the software paint
    // (status, parameters) can wait like the other views. False: built as pixels in the paint.
    bool cloudOnGpu() const { return builtForGpu_; }
    // The status in the cloud's corners changes all the time (state, stretch, mix, voices, the
    // phrase): drawn into the host's frame by overlay() (at most every 110 ms), so the software
    // paint (~17 ms) only runs when something static changed (FramePatch.h, Dec 2026)
    void overlay(unsigned char* buffer, int width, int height);
    bool overlayActive() const { return overlay_.active(); }
    bool takeRepaint() { return overlay_.takeRepaint(); }
    unsigned page() const { return paramPage_; }

private:
    void drawField(Graphics& g);
    void drawStatus(Graphics& g);  // all three parts, in the paint while no overlay runs
    void drawStatusTopLeft(Graphics& g);
    void drawStatusTopRight(Graphics& g);
    void drawStatusBottom(Graphics& g);
    sspkit::OverlayState overlay_;
    sspkit::FramePatch topLeftPatch_, topRightPatch_, bottomPatch_;
    double lastSnap_ = -1e9;
    // The parameter row and the soft buttons, while the overlay runs: values moved from outside
    // (CV, MIDI, the grid: Touch, Point X / Y / Z, Radius ~10 times a second in Max's patch) would
    // otherwise each repaint the whole view. Redrawn only when a shown value changed.
    void overlayControls(unsigned char* buffer, int width, int height);
    double shownValues();  // a fingerprint of the parameter values (all: the controls show them)
    sspkit::FramePatch paramPatch_, buttonPatch_;
    double paramKey_ = -1.0, buttonKey_ = -1.0;

    PluginProcessor& processor_;
    schwarm::Snapshot snap_;
    schwarm::Cloud cloud_;
    Image image_;
    // the cloud is rebuilt ~20 times a second: on the GPU path in drawGL (from its own snapshot),
    // else as pixels into image_ in the software paint
    schwarm::CloudView cloudView() const;
    bool gpuWanted() const;
    schwarm::Snapshot glSnap_;
    schwarm::CloudGeometry geo_;
    CloudGL gl_;
    double lastGL_ = -1e9, lastBuild_ = -1e9;
    bool builtForGpu_ = false;
    float buildMs_ = 0.0f;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// Three views: main, pack chooser, pack maker.
//   right shift: PACKS (main) / LOAD (packs) / MAKE (maker)
//   left shift : BACK (packs, maker)
//   left       : STOP (main)
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate: the cloud moves every frame. Drawn by the GPU it is built in drawGL and the
    // software paint waits for a change or 100 ms, as in the pack browser and maker; drawn as
    // pixels (no GL, /tmp/hypha-nogl) the main view paints every frame.
    // With the overlay (status, CPU meter) running, the paint is needed only for changes, which
    // changedSinceLastPaint reports: a paint a second is a safety net (Dec 2026: 10 a second, 169 ms/s).
    double minFrameMs() override {
        if (view_ != V_MAIN) return 100.0;
        if (!main_->cloudOnGpu()) return 0.0;
        return main_->overlayActive() ? 1000.0 : 100.0;
    }
    // repaint gate: repaint as soon as a parameter (encoder, MIDI, CV, recall) or the view changed
    void reportRender(float ms) override { processor_.reportRender(ms); }
    bool changedSinceLastPaint() override {
        const bool handOver = main_->takeRepaint();  // the overlay takes over or hands back
        const bool params = watch_.changed(processor_, double(view_));
        if (view_ == V_MAIN && main_->overlayActive()) {
            // the overlay shows every value that moves; the paint only for the view or the page
            const double key = double(view_) * 1000.0 + double(main_->page());
            const bool moved = key != shownKey_;
            shownKey_ = key;
            return moved || handOver;
        }
        shownKey_ = -1.0;
        return params || handOver;
    }
    void overlay(unsigned char* buffer, int width, int height) override;
    // with the main view's overlay running, the soft buttons and the encoders only change values it
    // shows (parameter row, buttons); the other buttons (shifts, page) still repaint
    bool repaintOnInput(Input kind, int n) override {
        if (view_ != V_MAIN || !main_->overlayActive()) return true;
        return kind == Input::Button && n >= 8;
    }

protected:
    using base_type = ssp::BaseViewEditor;
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // every view was drawn twice per frame. Here only the child paint draws it.
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    // the CPU meter in the title line, over every view
    void paintOverChildren(Graphics& g) override {
        if (!(view_ == V_MAIN && main_->overlayActive())) drawCpuMeter(g, processor_.cpuMeter());
    }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;    // STOP on the main view
    void onRightButton(bool) override {}

public:
    void drawGL(int width, int height) override;

private:
    enum { V_MAIN, V_PACKS, V_MAKE };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<PackBrowser> packs_;
    std::shared_ptr<MakeView> make_;
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    sspkit::FramePatch cpuPatch_;  // the CPU meter, while the main view's overlay runs
    double shownKey_ = -1.0;       // view and page at the last paint, while the overlay runs
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
