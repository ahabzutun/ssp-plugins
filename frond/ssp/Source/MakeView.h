#pragma once

#include <functional>

#include "PluginProcessor.h"
#include "WavPicker.h"

// Make a kit on the module (common/sspkit/WavPicker): browse PluginProcessor::samplesRoot(), pick
// WAV files, make.
//   drums: kette::buildKit (Surge's maker), reordered for Frond (kick, snare first)
//   micro: frond::microChop, 6 grains for slots 3-8; kick and snare from the loaded kit
// The outer editor maps the shift buttons to Make and Back.
class MakeView : public sspkit::WavPicker {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);
    void setMode(PluginProcessor::MakeMode m) { mode_ = m; }

protected:
    String title() const override { return mode_ == PluginProcessor::MAKE_MICRO ? "MICRO KIT" : "NEW KIT"; }
    String plan() const override;
    bool startMake(const StringArray& files) override { return processor_.makeKitAsync(files, mode_); }
    MakeState makeState() const override;

private:
    PluginProcessor& processor_;
    PluginProcessor::MakeMode mode_ = PluginProcessor::MAKE_DRUMS;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
