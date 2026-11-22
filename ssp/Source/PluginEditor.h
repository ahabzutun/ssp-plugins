#pragma once

#include "PackBrowser.h"
#include "PluginProcessor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the field across the top (particles, links, borrows, attractor),
// one row of four parameters per page (up/down), and the soft buttons:
// touch pads 1-6, Hold, Next.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;

private:
    void drawField(Graphics& g);
    void drawStatus(Graphics& g);

    PluginProcessor& processor_;
    schwarm::Snapshot snap_;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// Two views: main and pack chooser.
//   right shift: PACKS (main) / LOAD (packs)
//   left shift : BACK (packs)
class PluginEditor : public ssp::BaseViewEditor {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool) override {}  // views are switched with the shift buttons
    void onRightButton(bool) override {}

private:
    enum { V_MAIN, V_PACKS };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<PackBrowser> packs_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
