#pragma once

#include <functional>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Pattern chooser: the .kette files under PluginProcessor::patternsRoot() (wiring and every
// setting: tempo, swing, pauses, boxes ...). The first line saves what is playing as a new file.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load (or save, on the first line)
//   soft button 1                 : back to the kits
//   soft button 8                 : delete the selected pattern (push twice: the first push only asks)
// The outer editor maps the shift buttons to Load and Back.
class PatternBrowser : public ssp::BaseEditor {
public:
    PatternBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onKits);

    void editorShown() override;
    void drawView(Graphics& g) override;

    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;
    void onButton(unsigned btn, bool v) override;

    void loadSelected();

private:
    using base_type = ssp::BaseEditor;

    struct Entry {
        String name;
        String path;     // "" = the save line
        StringArray lines;  // the file, for the preview
    };

    void scan(const String& select = {});
    void move(int delta);
    bool deletable(int i) const;
    void deleteSelected();

    PluginProcessor& processor_;
    std::function<void()> onDone_, onKits_;
    std::vector<Entry> entries_;
    int selected_ = 0;
    int offset_ = 0;
    int armed_ = -1;
    String note_;
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PatternBrowser)
};
