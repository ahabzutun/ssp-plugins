#pragma once

#include "CpuMeter.h"
#include "FramePatch.h"
#include "FrostBrowser.h"
#include "GateClient.h"
#include "PluginProcessor.h"
#include "ShiftKeys.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: one row per channel (FL FR RL RR): freeze amount, layers A-D (filled ones show how
// many significant partials they hold) with a marker where the channel's morph is, and the
// spectrum the channel plays (frost-coloured while frozen). Five pages of four encoders (MORPH,
// SHAPE, FREEZE, LAYERS, SETUP), soft buttons: freeze per channel, freeze all, capture, clear.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    // header, channel rows and room on every frame, drawn into the host's frame; while this runs the
    // software paint leaves them out (FramePatch.h)
    void overlay(unsigned char* buffer, int width, int height);
    bool overlayActive() const { return overlay_.active(); }
    bool takeRepaint() { return overlay_.takeRepaint(); }

private:
    PluginProcessor& processor_;
    void drawMoving(Graphics& g);
    void drawRoom(Graphics& g, int cx, int cy, int r);
    sspkit::OverlayState overlay_;
    sspkit::FramePatch patch_;
    float disp_[4][sora::kBands] = {};  // spectrum on screen, dB, held peaks that fall slowly
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// About: name, description, licence.
class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, about, frosts.
//   main   : right shift GRAB (capture), left shift ABOUT, left arrow BYPASS, right arrow FROSTS
//   about  : left shift BACK
//   frosts : right shift LOAD, left shift BACK (see FrostBrowser.h)
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate (Dec 2026): the main view's moving parts (header, channel rows, room) are drawn
    // by overlay() on every frame, so the software paint (~17 ms) runs when a parameter or the view
    // changed, when the overlay takes over or hands back, and every 250 ms (CPU meter); until the
    // overlay runs, on every frame. Other views: on a change or every 100 ms. (This used to return
    // "changed" on every frame, so every view was painted on every frame the host asked for.)
    double minFrameMs() override {
        if (view_ != V_MAIN) return 100.0;
        if (processor_.cpuMeter().idle()) return 250.0;  // not running: nothing moves
        return main_->overlayActive() ? 1000.0 : 0.0;  // the CPU meter is the overlay's (a paint a second: safety)
    }
    bool changedSinceLastPaint() override {
        const bool handOver = view_ == V_MAIN && main_->takeRepaint();
        return watch_.changed(processor_, double(view_)) || handOver;
    }
    void overlay(unsigned char* buffer, int width, int height) override {
        if (view_ != V_MAIN) return;
        main_->overlay(buffer, width, height);
        if (main_->overlayActive()) cpuPatch_.draw(buffer, width, height, processor_.cpuMeter());  // (FramePatch.h)
    }

protected:
    using base_type = ssp::BaseViewEditor;
    void paintOverChildren(Graphics& g) override {  // while the overlay runs it draws the meter
        if (!(view_ == V_MAIN && main_->overlayActive())) drawCpuMeter(g, processor_.cpuMeter());
    }
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // the view was drawn twice per frame. Here only the child paint draws it (as Veya, Spore).
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;
    void onRightButton(bool v) override;

private:
    enum { V_MAIN, V_ABOUT, V_FROSTS };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<AboutView> about_;
    std::shared_ptr<FrostBrowser> frosts_;
    sspkit::ShiftKeys shift_;
    sspkit::ParamWatch watch_;
    sspkit::CpuMeterPatch cpuPatch_;  // the CPU meter while the main view's overlay runs
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
