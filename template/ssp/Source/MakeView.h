#pragma once

#include <functional>

#include "PluginProcessor.h"
#include "WavPicker.h"

// Make a sound on the module (common/sspkit/WavPicker): browse PluginProcessor::samplesRoot(), pick
// WAVs in order, MAKE joins them into one sound in soundsRoot() and loads it.
//   encoders / up-down : move through the list
//   encoder push       : open a folder / pick or unpick a file
//   encoder 2 push     : (on a file) pick or unpick every WAV in this folder
//   right shift        : MAKE      left shift: BACK
// A module with settings for its maker puts them on spare encoders (isSetting / changeSetting /
// drawSettings: Hypha's fragment count).
class MakeView : public sspkit::WavPicker {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);

protected:
    String title() const override { return "NEW SOUND"; }
    bool startMake(const StringArray& files) override { return processor_.makeSoundAsync(files); }
    MakeState makeState() const override;
    String plan() const override;

private:
    PluginProcessor& processor_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
