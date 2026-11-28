#pragma once

#include <map>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the 4x4 grid (left: names, how loud each cell is, where each loop is, the cursor and
// the area SPREAD reaches), the room seen from above (middle: sources at their angles, the
// rear copies, rotation), status and the filter's curve (right). Five pages of four encoders,
// eight soft buttons.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;

private:
    void drawGrid(Graphics& g);
    void drawRoom(Graphics& g);
    void drawStatus(Graphics& g);
    void drawFilter(Graphics& g, Rectangle<float> r);
    PluginProcessor& processor_;
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// Pack chooser: the folders under PluginProcessor::packsRoot() with a pack.trip.
//   encoders / up-down: move     encoder push or right shift (LOAD): load     left shift: BACK
// The preview shows the selected pack's 16 cells and how long its loops are.
class PackBrowser : public ssp::BaseEditor {
public:
    PackBrowser(PluginProcessor& p, std::function<void()> onDone);
    void editorShown() override;
    void drawView(Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;
    void loadSelected();

private:
    struct Preview {
        bool ok = false;
        String error;
        std::array<String, trip::kSlots> names;
        std::array<float, trip::kSlots> minutes{};
        int loops = 0;
        float total = 0.0f;  // minutes
    };
    void scan();
    void move(int delta);
    const Preview& preview(const String& path);  // read once per pack, cached

    PluginProcessor& processor_;
    std::function<void()> onDone_;
    StringArray paths_;  // [0] = "" (no pack)
    int selected_ = 0, offset_ = 0;
    std::map<String, Preview> cache_;
    static constexpr int kRows = 9;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PackBrowser)
};

class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, packs, about.
//   main : right shift PACKS, left shift ABOUT
//   packs: right shift LOAD,  left shift BACK
//   about: left shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool) override {}
    void onRightButton(bool) override {}
    void paintOverChildren(Graphics& g) override { drawCpuMeter(g, processor_.cpuMeter()); }
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // draw it once
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }

private:
    enum { V_MAIN, V_PACKS, V_ABOUT };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<PackBrowser> packs_;
    std::shared_ptr<AboutView> about_;
    // Both shift buttons together open / close the host's system screen; their releases must
    // not also act here. A shift button counts as held only within kShiftHoldS of its press:
    // the SSP forgets button states when a plugin's screen is hidden, so a release can get lost.
    bool shiftAct(double& mine, double other, bool v);
    double lsAt_ = 0.0, rsAt_ = 0.0;  // press time in seconds, 0 = up
    bool shiftCombo_ = false;
    static constexpr double kShiftHoldS = 5.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
