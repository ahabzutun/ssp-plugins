#pragma once

#include <functional>

#include "MakeView.h"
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
    void nextRing();  // RING+ button: select the next ring in use (no trigger)

protected:
    // pages 0..5 are RING 1..6; only the selected ring's page is ever shown (as page 1)
    void chgParamPage(int delta, bool changeVis) override;

private:
    int logicalPage() const;
    void showPage(unsigned physical);
    void drawRings(Graphics& g, const std::function<void(float, float, float, float&, float&, float&)>& project);
    void drawField(Graphics& g);
    void drawStatus(Graphics& g);

    PluginProcessor& processor_;
    schwarm::Snapshot snap_;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// Three views: main, pack chooser, pack maker.
//   right shift: PACKS (main) / LOAD (packs) / MAKE (maker)
//   left shift : BACK (packs, maker)
//   left       : STOP (main)
class PluginEditor : public ssp::BaseViewEditor {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;    // STOP on the main view
    void onRightButton(bool v) override;  // RING+ on the main view

private:
    enum { V_MAIN, V_PACKS, V_MAKE };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<PackBrowser> packs_;
    std::shared_ptr<MakeView> make_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
