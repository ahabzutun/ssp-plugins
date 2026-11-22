#pragma once

#include <functional>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Pack chooser: lists the folders under PluginProcessor::packsRoot() (made by
// tools/hypha-pack.py), shows each pack's sources, and loads the chosen one.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load
//   soft button 8                 : delete the selected pack (push twice: the first push only asks)
// The outer editor maps the shift buttons to Load and Back.
class PackBrowser : public ssp::BaseEditor {
public:
    PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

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
        String path;          // "" = no pack
        StringArray summary;  // lines of pack.txt, for the preview
        bool valid = false;
        bool make = false;  // "+ new pack": opens the maker instead of loading
    };

    void scan();
    void move(int delta);
    bool deletable(int i) const;
    void deleteSelected();

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_;
    std::vector<Entry> entries_;
    int selected_ = 0;
    int offset_ = 0;
    int armed_ = -1;  // entry waiting for the second DELETE push
    String note_;     // what the last delete did
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PackBrowser)
};
