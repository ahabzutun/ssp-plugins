#pragma once

#include <functional>
#include <map>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Make a map on the module: pick one WAV under PluginProcessor::samplesRoot(), analyse it, save it
// as <maps>/<name>.utu and load it.
//   encoder 1 / up-down : move through the list; push: open folder / pick the file
//   encoder 2           : resolution (Hz between partials)
//   encoder 3           : floor (dB below the loudest peak)
//   encoder 4           : longest part of the file to use (s)
// The outer editor maps the shift buttons to Make and Back.
class MakeView : public ssp::BaseEditor {
public:
    MakeView(PluginProcessor& p, std::function<void()> onMade);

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
    void activate();
    double seconds(const File& f);

    PluginProcessor& processor_;
    std::function<void()> onMade_;
    File folder_;
    std::vector<Entry> entries_;
    String picked_;  // full path of the chosen WAV
    std::map<String, double> lengths_;
    spore::AnalyseSettings settings_;
    int selected_ = 0;
    int offset_ = 0;
    bool wasBusy_ = false;
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MakeView)
};
