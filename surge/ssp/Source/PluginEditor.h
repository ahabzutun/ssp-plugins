#pragma once

#include <utility>

#include "BoxView.h"
#include "FramePatch.h"
#include "KitBrowser.h"
#include "MakeView.h"
#include "PatternBrowser.h"
#include "GateClient.h"
#include "ShiftKeys.h"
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
    // the live panel (clock line, steps, cells, pattern line) on every frame, drawn into the host's
    // frame; while this runs the software paint leaves it out (FramePatch.h, Dec 2026)
    void overlay(unsigned char* buffer, int width, int height);
    bool overlayActive() const { return overlay_.active(); }
    bool takeRepaint() {
        const bool handOver = overlay_.takeRepaint(), label = std::exchange(labelChanged_, false);
        return handOver || label;
    }

protected:
    // The bar editor stacks every page in a column, and only 5 fit on the screen:
    // show 5 at a time and scroll so the selected one is always among them.
    void chgParamPage(int delta, bool changeVis) override;

private:
    void layoutPages();
    void drawLive(Graphics& g);  // the live panel under the title
    static constexpr int kVisiblePages = 5;
    sspkit::OverlayState overlay_;
    sspkit::FramePatch livePatch_;
    bool labelChanged_ = false;  // PLAY / STOP changed in the overlay: the button needs a paint
    uint64_t liveSig_ = 0;       // what the live panel showed when last drawn
    double liveAt_ = 0.0;        // and when (ms)
    // the cells' sample names laid out once (drawFittedText laid out all 8 on every paint)
    GlyphArrangement nameGlyphs_[kette::kBoxes];
    String nameText_[kette::kBoxes];
    bool nameLaid_[kette::kBoxes] = {};
    int firstPage_ = 0;
    int playLabel_ = -1;
    uint32_t startSeq_ = UINT32_MAX;     // the processor's start count when last seen
    uint32_t startShownAt_ = 0;  // ms counter: when that start was seen (its cause shows for a while)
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
    // otherwise every 100 ms (kit loading text, CPU meter). While the main view's overlay draws the
    // live panel (Dec 2026): on a parameter / view change, a hand-over, or every 250 ms.
    bool changedSinceLastPaint() override;
    double minFrameMs() override {
        // the CPU meter is the overlay's, the kit line repaints on its own changes: a paint a second
        // is a safety net
        return view_ == V_MAIN && main_->overlayActive() && !processor_.cpuMeter().idle() ? 1000.0 : 100.0;
    }
    void overlay(unsigned char* buffer, int width, int height) override {
        if (view_ != V_MAIN) return;
        main_->overlay(buffer, width, height);
        if (main_->overlayActive()) cpuPatch_.draw(buffer, width, height, processor_.cpuMeter(), 890);  // (FramePatch.h)
    }

protected:
    using base_type = ssp::BaseViewEditor;
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // every view was drawn twice per frame. Here only the child paint draws it.
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    // the CPU meter in the title line, over every view. Main view: left of the SURGE title;
    // elsewhere where the other modules have it (the WIRES / BOX titles start at x 730, under the
    // main view's spot)
    void paintOverChildren(Graphics& g) override {  // while the main view's overlay runs it draws the meter
        if (!(view_ == V_MAIN && main_->overlayActive())) drawCpuMeter(g, processor_.cpuMeter(), view_ == V_MAIN ? 890 : 1490);
    }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override {}   // no view paging: views are switched with the shift buttons
    void onRightButton(bool v) override;    // main view: PLAY / STOP

private:
    enum { V_MAIN, V_KITS, V_WIRES, V_MAKE, V_BOX, V_PATTERNS };
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<KitBrowser> kits_;
    std::shared_ptr<WireView> wires_;
    std::shared_ptr<MakeView> make_;
    std::shared_ptr<BoxView> box_;
    std::shared_ptr<PatternBrowser> patterns_;
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    sspkit::CpuMeterPatch cpuPatch_;  // the CPU meter while the main view's overlay runs
    int64 kitKey_ = 0;               // the kit line at the last check
    uint64_t seenHits_ = 0;      // sum of the boxes' hit counters at the last check
    double hitAt_ = -1.0e9;     // when they last changed (ms)
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
