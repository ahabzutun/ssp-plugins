#pragma once

#include <array>
#include <functional>
#include <vector>

#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"

// Kit chooser: the built-in synths, "+ new kit" and "+ micro kit" (open the maker), Frond's kits
// (PluginProcessor::kitsRoot()), then Surge's kits (surgeKitsRoot()), which are imported into
// Frond's folder - kick and snare first - and loaded.
//   any encoder / up-down : move through the list
//   encoder push          : load / import / open the maker
//   soft button 1-8       : audition slot 1-8 of the loaded kit
// The outer editor maps the shift buttons to Load and Back.
class KitBrowser : public ssp::BaseEditor {
public:
    KitBrowser(PluginProcessor& p, std::function<void()> onDone,
               std::function<void(PluginProcessor::MakeMode)> onMake);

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
        enum Kind { SYNTHS, MAKE_DRUMS, MAKE_MICRO, HEADER, KIT, SURGE } kind;
        String name, path;
        std::array<std::string, frond::kSlots> slots{};  // file per Frond slot, for the preview
    };

    void scan();
    void move(int delta);

    PluginProcessor& processor_;
    std::function<void()> onDone_;
    std::function<void(PluginProcessor::MakeMode)> onMake_;
    std::vector<Entry> entries_;
    int selected_ = 0, offset_ = 0;
    bool wasBusy_ = false;
    static constexpr int kRows = 9;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KitBrowser)
};
