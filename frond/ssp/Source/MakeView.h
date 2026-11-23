#pragma once

#include <functional>
#include <map>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Make a kit on the module: browse PluginProcessor::samplesRoot(), pick WAV files, make.
//   drums: kette::buildKit (Surge's maker), reordered for Frond (kick, snare first)
//   micro: frond::microChop, 6 grains for slots 3-8; kick and snare from the loaded kit
//   any encoder / up-down : move through the list
//   encoder push          : open folder / pick or unpick a file
//   encoder 2 push        : (on a file) pick or unpick every WAV in this folder
// The outer editor maps the shift buttons to Make and Back.
class MakeView : public ssp::BaseEditor {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);
    void setMode(PluginProcessor::MakeMode m) { mode_ = m; }

    void editorShown() override;
    void drawView(Graphics& g) override;

    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;

    void make();  // right shift

private:
    using base_type = ssp::BaseEditor;

    struct Entry {
        enum Kind { UP, FOLDER, WAV } kind;
        File file;
    };

    void scan();
    void move(int delta);
    void activate(bool wholeFolder);
    double seconds(const File& f);

    PluginProcessor& processor_;
    std::function<void()> onMade_;
    File folder_;
    std::vector<Entry> entries_;
    StringArray picked_;  // full paths, in the order picked
    std::map<String, double> lengths_;
    int selected_ = 0;
    int offset_ = 0;
    bool wasBusy_ = false;
    PluginProcessor::MakeMode mode_ = PluginProcessor::MAKE_DRUMS;
    static constexpr int kRows = 9;  // 80 + 9 * 32 stays above the SSP's button grid

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
