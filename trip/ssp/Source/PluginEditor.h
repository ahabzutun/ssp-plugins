#pragma once

#include <map>

#include "GateClient.h"
#include "ListBrowser.h"
#include "ShiftKeys.h"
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

// Pack chooser (common/sspkit/ListBrowser): the folders under PluginProcessor::packsRoot() with a
// pack.trip.
//   encoders / up-down: move     encoder push or right shift (LOAD): load     left shift: BACK
//   soft button 8: DELETE, push again to delete the pack folder (not the loaded pack)
// The preview shows the selected pack's 16 cells and how long its loops are.
class PackBrowser : public sspkit::ListBrowser {
public:
    PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

protected:
    void scan() override;
    int count() const override { return paths_.size(); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override;
    void drawPreview(Graphics& g, int i) override;
    Status status() const override { return {}; }  // no status line: the grid says it
    int fixedEntries() const override { return 2; }
    void drawEmptyHint(Graphics& g, int y) override;
    bool deletable(int i) const override { return i >= 2 && i < paths_.size(); }
    String deleteEntry(int i) override;
    String entryName(int i) const override { return File(paths_[i]).getFileName(); }

private:
    struct Preview {
        bool ok = false;
        String error;
        std::array<String, trip::kSlots> names;
        std::array<float, trip::kSlots> minutes{};
        int loops = 0;
        float total = 0.0f;  // minutes
    };
    const Preview& preview(const String& path);  // read once per pack, cached

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_;
    StringArray paths_;  // [0] = "#make" (+ make a pack), [1] = "" (no pack), then the packs
    std::map<String, Preview> cache_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PackBrowser)
};

// Pack maker: browse the card (from samplesRoot(), up to /media/BOOT) and pick up to 16 WAVs from
// any folders; they become cells 1-16 in the order picked. Built on the processor's maker thread,
// then loaded.
//   encoder turn / up-down: move
//   encoder push: open a folder (".." = up) / pick or unpick a WAV / "+ all WAVs here" / "x clear picks"
//   encoder 2: longest loop (whole .. 20 min)   encoder 3: crossfade
//   right shift: MAKE from the picks (CANCEL while making)   left shift: BACK
class MakeView : public ssp::BaseEditor {
public:
    explicit MakeView(PluginProcessor& p);
    void editorShown() override;
    void drawView(Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;
    void makeOrCancel();

private:
    void scan();            // the entries of dir_
    void move(int delta);
    void push();            // act on the selected entry
    String packName() const;
    PluginProcessor& processor_;
    String dir_;            // where we are
    // entries: "#all" (+ all WAVs here), "#clear" (x clear picks), "..", folders, WAVs (full paths)
    StringArray entries_;
    StringArray wavsHere_;  // of dir_
    StringArray picks_;     // cell order, at most 16
    String note_;           // a short message (e.g. 16 picked already)
    int selected_ = 0, offset_ = 0;
    int maxMinutes_ = 0;    // 0 = whole recordings (8 min read at most)
    int xfadeSeconds_ = 4;
    static constexpr int kRows = 9;
};

class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, packs, make, about.
//   main : right shift PACKS, left shift ABOUT
//   packs: right shift LOAD,  left shift BACK
//   make : right shift MAKE / CANCEL, left shift BACK (to the packs)
//   about: left shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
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
    enum { V_MAIN, V_PACKS, V_ABOUT, V_MAKE };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<PackBrowser> packs_;
    std::shared_ptr<AboutView> about_;
    std::shared_ptr<MakeView> make_;
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
