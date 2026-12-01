#pragma once

#include "CpuMeter.h"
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

private:
    PluginProcessor& processor_;
    void drawRoom(Graphics& g, int cx, int cy, int r);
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
    // the channel rows animate (freeze fades, morph glides): repaint every 100 ms (the gate's pace)
    double minFrameMs() override { return 100.0; }
    bool changedSinceLastPaint() override { return true; }

protected:
    using base_type = ssp::BaseViewEditor;
    void paintOverChildren(Graphics& g) override { drawCpuMeter(g, processor_.cpuMeter()); }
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
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
