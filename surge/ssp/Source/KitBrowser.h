#pragma once

#include <functional>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Kit chooser: lists the folders under PluginProcessor::kitsRoot(), shows which WAV
// would go to which box, and loads the chosen one. The second line opens the kit maker.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load
//   soft button 1                 : patterns
//   soft button 8                 : delete the selected kit (push twice: the first push only asks)
// The outer editor maps the shift buttons to Load and Back.
class KitBrowser : public ssp::BaseEditor {
public:
    KitBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake,
               std::function<void()> onPatterns);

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
        String path;  // "" = test sounds
        std::array<std::string, kette::kBoxes> boxes;  // file per box, for the preview
        bool make = false;  // "+ new kit": opens the maker instead of loading
    };

    void scan();
    void move(int delta);
    bool deletable(int i) const;
    void deleteSelected();

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_, onPatterns_;
    std::vector<Entry> entries_;
    int selected_ = 0;
    int offset_ = 0;
    int armed_ = -1;  // entry waiting for the second DELETE push
    String note_;     // what the last delete did
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KitBrowser)
};
