#pragma once

#include <map>

#include "CpuMeter.h"
#include "FramePatch.h"
#include "GateClient.h"
#include "ListBrowser.h"
#include "PluginProcessor.h"
#include "ShiftKeys.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the warp curve on a log-log square (left), the selected lane's spectrum before and
// after with the tuning's notes and the moved peaks (middle), the four lanes (right).
// One row of four parameters per page; up / down change the page:
//   MAIN    Attract  Warp   Edge    Mix
//   TUNING  Root     Scale  Source  Glide   (Scale "File": the file loaded in TUNINGS)
//   CURVE   Point    In     Out     Size    (one hidden page per point; Point picks which)
//   BEND    Shift    Bend   Pivot   Smooth
//   ATTACK  Sens     Hold   Fade    Speed   (Normal / Wide; Tight was dropped for CPU)
//   SHAPE   Purity   Output                 (Time and Energy were dropped for CPU)
//   TONE    Focus    Ring
//   MOD 1   Rate     Shape  Target  Amount
//   MOD 2   Follow   Target Life    F Time
// Soft buttons: ADD point, DEL point, CURVES (presets in turn), CH 1-4 (a lane off passes its input).
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void eventUp(bool v) override;
    void eventDown(bool v) override;
    // the moving parts (the spectrum block with its title line, the lanes column) on every frame,
    // drawn into the host's frame; while this runs the software paint leaves them out (FramePatch.h)
    void overlay(unsigned char* buffer, int width, int height);
    bool overlayActive() const { return overlay_.active(); }
    bool takeRepaint() { return overlay_.takeRepaint(); }

private:
    String titleText() const;
    void drawTitle(Graphics& g);
    enum { P_MAIN, P_TUNING, P_CURVE, P_BEND = P_CURVE + veya::kMaxPoints, P_ATTACK, P_SHAPE, P_TONE, P_MOD1, P_MOD2, P_COUNT };
    static constexpr int kVisible = 9;  // pages as the player sees them (the curve pages count once)
    int visiblePage() const;
    void goToVisible(int vis);
    void goToPage(unsigned page);
    void drawCurve(Graphics& g, const veya::WarpSettings& w, const veya::Tuning& t);
    void drawSpectrum(Graphics& g, const veya::Tuning& t);  // = still + moving (the paint, overlay off)
    void drawSpectrumStill(Graphics& g, const veya::Tuning& t);
    void drawSpectrumMoving(Graphics& g, const veya::Tuning& t);
    void drawLanes(Graphics& g);  // = still + moving
    void drawLanesStill(Graphics& g);
    void drawLanesMoving(Graphics& g);

    PluginProcessor& processor_;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
    float shownLevel_[veya::kLanes] = {};
    float shownGate_[veya::kLanes] = {};
    float shownIn_[veya::Lane::kViewBands] = {}, shownOut_[veya::Lane::kViewBands] = {};
    sspkit::OverlayState overlay_;
    sspkit::FramePatch spectrumPatch_, lanesPatch_;
};

// Tuning files: the .scl files in PluginProcessor::tuningsDir() (common/sspkit/ListBrowser).
//   encoders / up-down: move     encoder push or right shift (LOAD): load, Scale = File     left shift: BACK
// The preview shows the file's description, its degrees on one period, and whether a .kbm sets
// where it sits (otherwise Root does).
class TuningBrowser : public sspkit::ListBrowser {
public:
    TuningBrowser(PluginProcessor& p, std::function<void()> onDone);

protected:
    void scan() override;
    int count() const override { return paths_.size(); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override;
    void drawPreview(Graphics& g, int i) override;
    Status status() const override { return status_; }
    String emptyHint() const override;

private:
    struct Preview {
        bool ok = false;
        String description, error;
        veya::Tuning tuning;
        bool kbm = false;
    };
    const Preview& preview(const String& path);
    PluginProcessor& processor_;
    std::function<void()> onDone_;
    StringArray paths_;
    std::map<String, Preview> cache_;
    Status status_;
};

// About: name, description, licence, credit.
class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, tunings, about.
//   main   : right shift TUNINGS, left shift ABOUT
//   tunings: right shift LOAD, left shift BACK
//   about  : left shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate (Dec 2026): the main view's moving parts are drawn by overlay() on every frame,
    // so the software paint (~29 ms) runs when a parameter, the view or the tuning changed, when the
    // overlay takes over or hands back, and every 250 ms (CPU meter). Until the overlay runs: every
    // frame, as before. The host asks for ~14 frames a second, so a 50 ms limit never held anything.
    bool changedSinceLastPaint() override {
        const bool handOver = main_->takeRepaint();
        return watch_.changed(processor_, double(view_) + 0.001 * tuningKey()) || handOver;
    }
    double minFrameMs() override {
        if (view_ != V_MAIN) return 100.0;
        if (processor_.cpuMeter().idle()) return 250.0;  // not running: nothing moves
        return main_->overlayActive() ? 1000.0 : 0.0;  // the CPU meter is the overlay's (a paint a second: safety)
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
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }  // not twice (see 01 Architecture)
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override { ssp::BaseEditor::onLeftButton(v); }
    void onRightButton(bool) override {}

private:
    enum { V_MAIN, V_TUNINGS, V_ABOUT };
    double tuningKey();  // changes when the tuning the curve shows changes (a chord, a file, Root)
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<TuningBrowser> tunings_;
    std::shared_ptr<AboutView> about_;
    sspkit::ShiftKeys shift_;
    sspkit::ParamWatch watch_;
    sspkit::CpuMeterPatch cpuPatch_;  // the CPU meter while the main view's overlay runs
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
