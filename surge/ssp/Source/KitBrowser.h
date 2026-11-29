#pragma once

#include <array>
#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Kit chooser (common/sspkit/ListBrowser): lists the folders under PluginProcessor::kitsRoot(),
// shows which WAV would go to which box, and loads the chosen one. The second line opens the kit
// maker.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load
//   soft button 1                 : PATTERNS
//   soft button 8                 : DELETE, push again (SURE?) to delete the kit folder
class KitBrowser : public sspkit::ListBrowser {
public:
    KitBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake,
               std::function<void()> onPatterns);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override { return PluginProcessor::kitsRoot(); }
    void drawPreview(Graphics& g, int i) override;
    void drawButtons(Graphics& g) override;
    Status status() const override;
    void onSoftButton(unsigned btn, bool v) override;
    int fixedEntries() const override { return 2; }
    String emptyHint() const override;
    bool deletable(int i) const override;
    String deleteEntry(int i) override;

private:
    struct Entry {
        String name;
        String path;  // "" = test sounds
        std::array<std::string, kette::kBoxes> boxes;  // file per box, for the preview
        bool make = false;  // "+ new kit": opens the maker instead of loading
    };

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_, onPatterns_;
    std::vector<Entry> entries_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KitBrowser)
};
