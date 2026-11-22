#pragma once

#include <algorithm>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Box settings: one box at a time, picked with the soft buttons.
//   up / down: change row
//   sound      encoders 1-4: tune, decay, level, reverb send
//   behaviour  encoders 1-4: start, split / pick, roll chance, rolls as
//   midi       encoder 1: the note that fires the box (and that notes out sends)
//   encoder push: back to the default
class BoxView : public ssp::BaseEditor {
public:
    explicit BoxView(PluginProcessor& p);

    void drawView(Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onButton(unsigned btn, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;

    int box() const { return box_; }
    void setBox(int b) { box_ = std::clamp(b, 0, kette::kBoxes - 1); }

private:
    using base_type = ssp::BaseEditor;
    RangedAudioParameter* param(int enc) const;
    float stepOf(int enc) const;

    PluginProcessor& processor_;
    int box_ = 0;
    int row_ = 0;  // 0 = sound, 1 = behaviour, 2 = midi
  static constexpr int kRows = 3;
    uint32_t lastHits_[kette::kBoxes] = {};
    double flashUntil_[kette::kBoxes] = {};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(BoxView)
};
