#pragma once

#include "KitBrowser.h"
#include "MakeView.h"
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

private:
    PluginProcessor& processor_;
    uint32_t lastHits_[kette::kBoxes] = {};
    double flashUntil_[kette::kBoxes] = {};
};

// Four views: main, kit chooser, kit maker, wire editor.
//   left shift : WIRES (main) / BACK (kits, maker, wires)
//   right shift: KITS (main) / LOAD (kits) / MAKE (maker)
class PluginEditor : public ssp::BaseViewEditor {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override {}   // no view paging: views are switched with the shift buttons
    void onRightButton(bool v) override {}

private:
    enum { V_MAIN, V_KITS, V_WIRES, V_MAKE };
    // Both shift buttons together open/close the host's system (MIDI learn) screen; their
    // releases must not also act as KITS/LOAD/WIRES/BACK here.
    bool shiftAct(bool& mine, bool other, bool v);
    bool lsDown_ = false, rsDown_ = false, shiftCombo_ = false;
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<KitBrowser> kits_;
    std::shared_ptr<WireView> wires_;
    std::shared_ptr<MakeView> make_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
