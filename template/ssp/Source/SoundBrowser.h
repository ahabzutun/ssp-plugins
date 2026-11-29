#pragma once

#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Sound chooser (common/sspkit/ListBrowser): the WAVs in PluginProcessor::soundsRoot().
//   encoders / up-down: move     encoder push or right shift (LOAD): load     left shift: BACK
//   soft button 8: DELETE, push again to delete the file
// First line: make a sound (opens the maker); second: no sound (sine pings).
class SoundBrowser : public sspkit::ListBrowser {
public:
    SoundBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    Status status() const override;
    String subtitle() const override { return PluginProcessor::soundsRoot(); }
    void drawPreview(Graphics& g, int i) override;
    int fixedEntries() const override { return 2; }
    String emptyHint() const override;
    bool deletable(int i) const override { return i >= 2 && i < int(entries_.size()); }
    String deleteEntry(int i) override;
    String entryName(int i) const override { return entries_[size_t(i)].name; }

private:
    struct Entry {
        String name, path;  // path "" = no sound / make
        double seconds = 0;
    };
    PluginProcessor& processor_;
    std::function<void()> onDone_, onMake_;
    std::vector<Entry> entries_;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SoundBrowser)
};
