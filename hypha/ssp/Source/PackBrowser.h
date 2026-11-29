#pragma once

#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Pack chooser (common/sspkit/ListBrowser): lists the folders under PluginProcessor::packsRoot()
// (made on the module or by tools/hypha-pack.py), shows each pack's pack.txt, and loads the chosen
// one. The first line opens the pack maker.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load
//   soft button 8                 : DELETE, push again (SURE?) to delete the pack folder
// The outer editor maps the shift buttons to Load and Back.
class PackBrowser : public sspkit::ListBrowser {
public:
    PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override { return PluginProcessor::packsRoot(); }
    void drawPreview(Graphics& g, int i) override;
    Status status() const override;
    int fixedEntries() const override { return 2; }
    String emptyHint() const override;
    bool deletable(int i) const override;
    String deleteEntry(int i) override;

private:
    struct Entry {
        String name;
        String path;          // "" = no pack
        StringArray summary;  // lines of pack.txt, for the preview
        bool valid = false;
        bool make = false;  // "+ new pack": opens the maker instead of loading
    };

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_;
    std::vector<Entry> entries_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PackBrowser)
};
