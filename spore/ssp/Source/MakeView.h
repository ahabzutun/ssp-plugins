#pragma once

#include <functional>

#include "PluginProcessor.h"
#include "WavPicker.h"

// Make a map on the module (common/sspkit/WavPicker, one file): pick one WAV under
// PluginProcessor::samplesRoot(), analyse it, save it as <maps>/<name>.utu and load it.
//   encoder 1 / up-down : move through the list; push: open folder / pick the file
//   encoder 2           : resolution (Hz between partials)
//   encoder 3           : floor (dB below the loudest peak)
//   encoder 4           : how many seconds of the file to use
class MakeView : public sspkit::WavPicker {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);

protected:
    String title() const override { return "NEW MAP"; }
    bool startMake(const StringArray& files) override { return processor_.makeMapAsync(files[0], settings_); }
    MakeState makeState() const override;
    bool madeCleanly(const String& status) const override { return status.startsWith("made"); }
    bool isSetting(unsigned enc) const override { return enc >= 1; }
    void changeSetting(unsigned enc, int d) override;
    void drawPanel(Graphics& g, const MakeState& info) override;
    String help() const override;

private:
    PluginProcessor& processor_;
    spore::AnalyseSettings settings_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
