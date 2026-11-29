#pragma once

#include "BoxView.h"
#include "KitBrowser.h"
#include "MakeView.h"
#include "PatternBrowser.h"
#include "GateClient.h"
#include "PluginProcessor.h"
#include "WireView.h"
#include "ssp/editors/BarParamEditor.h"
#include "ssp/editors/BaseViewEditor.h"

using namespace juce;

// Main view: parameter pages (up/down), the 8 soft buttons hit boxes 1-8,
// and a live panel with kit, clock, steps and a flashing cell per box.
class MainView : public ssp::BarParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    std::function<void(int)> onPlayChanged;  // play state changed (0 stopped, 1 playing, 2 starting)

protected:
    // The bar editor stacks every page in a column, and only 5 fit on the screen:
    // show 5 at a time and scroll so the selected one is always among them.
    void chgParamPage(int delta, bool changeVis) override;

private:
    void layoutPages();
    static constexpr int kVisiblePages = 5;
    int firstPage_ = 0;
    int playLabel_ = -1;
    PluginProcessor& processor_;
    uint32_t lastHits_[kette::kBoxes] = {};
    double flashUntil_[kette::kBoxes] = {};
};

// Views: main, kit chooser, kit maker, wire editor, box settings, pattern chooser.
//   left shift : WIRES (main) / BACK (everything else)
//   right shift: KITS (main) / LOAD (kits, patterns) / MAKE (maker) / BOX (wires) / WIRES (box)
//   kits <-> patterns: soft button 1
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // repaint gate: paint on a parameter / view / step change and while a hit flash is lit,
    // otherwise every 100 ms (kit loading text, CPU meter)
    bool changedSinceLastPaint() override;

protected:
    using base_type = ssp::BaseViewEditor;
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // every view was drawn twice per frame. Here only the child paint draws it.
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    // the CPU meter in the title line, over every view (left of the SURGE / kit panel at x 910)
    void paintOverChildren(Graphics& g) override { drawCpuMeter(g, processor_.cpuMeter(), 890); }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override {}   // no view paging: views are switched with the shift buttons
    void onRightButton(bool v) override;    // main view: PLAY / STOP

private:
    enum { V_MAIN, V_KITS, V_WIRES, V_MAKE, V_BOX, V_PATTERNS };
    // Both shift buttons together open/close the host's system (MIDI learn) screen; their
    // releases must not also act as KITS/LOAD/WIRES/BACK here.
    // A shift button counts as held only within kShiftHoldS of its press: the SSP forgets button
    // states when a plugin's screen is hidden, so a release can get lost (and must not block forever).
    bool shiftAct(double& mine, double other, bool v);
    double lsAt_ = 0.0, rsAt_ = 0.0;  // press time in seconds, 0 = up
    bool shiftCombo_ = false;
    static constexpr double kShiftHoldS = 5.0;
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<KitBrowser> kits_;
    std::shared_ptr<WireView> wires_;
    std::shared_ptr<MakeView> make_;
    std::shared_ptr<BoxView> box_;
    std::shared_ptr<PatternBrowser> patterns_;
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    uint64_t seenHits_ = 0;      // sum of the boxes' hit counters at the last check
    double hitAt_ = -1.0e9;     // when they last changed (ms)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
