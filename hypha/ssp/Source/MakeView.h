#pragma once

#include <functional>

#include "PluginProcessor.h"
#include "WavPicker.h"

// Make a pack on the module (common/sspkit/WavPicker): browse PluginProcessor::samplesRoot(), pick
// WAV files, make.
//   encoders 1-3 / up-down : move through the list
//   encoder 1-3 push       : open folder / pick or unpick a file
//   encoder 2 push         : (on a file) pick or unpick every WAV in this folder
//   encoder 4              : number of fragments
class MakeView : public sspkit::WavPicker {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);

protected:
    String title() const override { return "NEW PACK"; }
    bool startMake(const StringArray& files) override { return processor_.makePackAsync(files, fragments_); }
    MakeState makeState() const override;
    bool isSetting(unsigned enc) const override { return enc == 3; }
    void changeSetting(unsigned enc, int d) override;
    void drawSettings(Graphics& g, int x) override;
    String help() const override { return "push: open / pick    push enc 2: pick whole folder    enc 4: fragments"; }

private:
    PluginProcessor& processor_;
    int fragments_ = 128;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
