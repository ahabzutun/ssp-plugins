#pragma once

#include "MakeView.h"
#include "MapBrowser.h"
#include "GateClient.h"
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

private:
    PluginProcessor& processor_;
    PluginProcessor::Snapshot snap_;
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
    // repaint gate: the main view's trails and pulse rings move one step per paint, so it paints
    // every frame; maps, maker and about wait for a change or 100 ms
    double minFrameMs() override { return view_ == V_MAIN ? 0.0 : 100.0; }
    // repaint gate: repaint as soon as a parameter (encoder, MIDI, CV, recall) or the view changed
    bool changedSinceLastPaint() override { return watch_.changed(processor_, double(view_)); }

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
    // Both shift buttons together open / close the host's system screen; their releases must
    // not also act here. A shift button counts as held only within kShiftHoldS of its press:
    // the SSP forgets button states when a plugin's screen is hidden, so a release can get lost.
    bool shiftAct(double& mine, double other, bool v);
    double lsAt_ = 0.0, rsAt_ = 0.0;  // press time in seconds, 0 = up
    bool shiftCombo_ = false;
    static constexpr double kShiftHoldS = 5.0;
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
