#pragma once

#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Map chooser (common/sspkit/ListBrowser): the built-in map and every .utu under
// PluginProcessor::mapsRoot() (sub-folders included), plus a first line that opens the map maker.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load (or open the maker)
//   soft button 8                 : DELETE, push again (SURE?) to delete the map file
// The outer editor maps the shift buttons to Load and Back.
class MapBrowser : public sspkit::ListBrowser {
public:
    MapBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override { return PluginProcessor::mapsRoot(); }
    void drawPreview(Graphics& g, int i) override;
    Status status() const override { return { "push an encoder or LOAD to load, BACK to return", Colours::darkgrey }; }
    int fixedEntries() const override { return 2; }
    String emptyHint() const override;
    bool deletable(int i) const override;
    String deleteEntry(int i) override;
    String entryName(int i) const override { return entries_[size_t(i)].name + ".utu"; }

private:
    struct Entry {
        String name;  // shown: path below mapsRoot() without .utu
        String path;  // "" = built-in
        bool make = false;
        int64 bytes = 0;
        Time modified;
    };

    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_;
    std::vector<Entry> entries_;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(MapBrowser)
};
