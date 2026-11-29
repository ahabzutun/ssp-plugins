#pragma once

#include "MakeView.h"
#include "PackBrowser.h"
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
    void drawGL(int width, int height);  // the host's OpenGL pass (UI thread, after drawView)

private:
    void drawField(Graphics& g);
    void drawStatus(Graphics& g);

    PluginProcessor& processor_;
    schwarm::Snapshot snap_;
    schwarm::Cloud cloud_;
    Image image_;
    // the cloud is rebuilt ~20 times a second; drawn by the GPU when the host calls draw(),
    // else as pixels into image_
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
    // repaint gate: the main view builds the cloud's geometry in its software paint, so it paints
    // every frame; the pack browser and maker wait for a change or 100 ms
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
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
