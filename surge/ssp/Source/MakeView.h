#pragma once

#include <functional>

#include "PluginProcessor.h"
#include "WavPicker.h"

// Make a kit on the module (common/sspkit/WavPicker): browse PluginProcessor::samplesRoot(), pick
// WAV files, make (kette::buildKit: short files are hits as they are, longer ones are chopped, and
// each hit goes to the box of the drum it sounds most like).
class MakeView : public sspkit::WavPicker {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);

protected:
    String title() const override { return "NEW KIT"; }
    String plan() const override;
    bool startMake(const StringArray& files) override { return processor_.makeKitAsync(files); }
    MakeState makeState() const override;

private:
    PluginProcessor& processor_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
