#pragma once

#include "CpuMeter.h"
#include "GateClient.h"
#include "MakeView.h"
#include "PluginProcessor.h"
#include "ShiftKeys.h"
#include "SoundBrowser.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the plugin's own drawing across the top, one row of four parameters per page
// (up / down change the page, the encoders the values), soft buttons below.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;

private:
    PluginProcessor& processor_;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// About: name, description, licence.
class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, sounds (common/sspkit/ListBrowser), make (common/sspkit/WavPicker), about.
//   main   : right shift SOUNDS, left shift ABOUT, left arrow STOP
//   sounds : right shift LOAD, left shift BACK (the first line opens the maker)
//   make   : right shift MAKE, left shift BACK (to sounds)
//   about  : left shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate: repaint as soon as a parameter (encoder, MIDI, CV, recall) or the view changed
    bool changedSinceLastPaint() override { return watch_.changed(processor_, double(view_)); }

protected:
    using base_type = ssp::BaseViewEditor;
    // the CPU meter in the SSP's title line, over every view
    void paintOverChildren(Graphics& g) override { drawCpuMeter(g, processor_.cpuMeter()); }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;
    void onRightButton(bool) override {}

private:
    enum { V_MAIN, V_SOUNDS, V_MAKE, V_ABOUT };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<SoundBrowser> sounds_;
    std::shared_ptr<MakeView> make_;
    std::shared_ptr<AboutView> about_;
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
