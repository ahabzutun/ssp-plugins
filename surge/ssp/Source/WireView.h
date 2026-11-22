#pragma once

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Wire editor: the 8 boxes on a ring with every wire drawn as an arrow
// (thicker = more likely), plus the selected wire's settings.
//   encoder 1      : from box          soft buttons 1-8 : pick the from box
//   encoder 2      : to box            up / down        : to box - / +
//   encoder 3      : chance (turning an off wire switches it on); push: wire on/off
//   encoder 4      : delay in steps;  push: switch to velocity and back
class WireView : public ssp::BaseEditor {
public:
    explicit WireView(PluginProcessor& p);
    int fromBox() const { return src_; }
    void setFromBox(int b) { src_ = std::clamp(b, 0, kette::kBoxes - 1); }

    void drawView(Graphics& g) override;

    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onButton(unsigned btn, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;

private:
    using base_type = ssp::BaseEditor;

    template <typename F>
    void editWire(F&& change) {
        auto g = processor_.graph();
        change(g.wires[src_][dst_]);
        processor_.setGraph(g);
    }

    void drawRing(Graphics& g, const kette::Graph& graph, const PluginProcessor::KitInfo& info);
    void drawPanel(Graphics& g, const kette::Graph& graph, const PluginProcessor::KitInfo& info);

    PluginProcessor& processor_;
    int src_ = 0;
    int dst_ = 1;
    bool velocityMode_ = false;  // encoder 4 edits velocity instead of delay
    uint32_t lastHits_[kette::kBoxes] = {};
    double flashUntil_[kette::kBoxes] = {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(WireView)
};
