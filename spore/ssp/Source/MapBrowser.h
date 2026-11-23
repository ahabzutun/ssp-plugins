#pragma once

#include <functional>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Map chooser: the built-in map and every .utu under PluginProcessor::mapsRoot() (sub-folders
// included), plus a first line that opens the map maker.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load (or open the maker)
//   soft button 8                 : delete the selected map file (push twice: the first only asks)
// The outer editor maps the shift buttons to Load and Back.
class MapBrowser : public ssp::BaseEditor {
public:
    MapBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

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
        String name;  // shown: path below mapsRoot() without .utu
        String path;  // "" = built-in
        bool make = false;
        int64 bytes = 0;
        Time modified;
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
    String note_;
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MapBrowser)
};
