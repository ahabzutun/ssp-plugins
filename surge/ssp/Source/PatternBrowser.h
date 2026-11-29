#pragma once

#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Pattern chooser (common/sspkit/ListBrowser): the .kette files in PluginProcessor::patternsRoot().
// The first line saves what is playing as a new pattern.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load (or save, on the first line)
//   soft button 1                 : KITS
//   soft button 8                 : DELETE, push again (SURE?) to delete the file
class PatternBrowser : public sspkit::ListBrowser {
public:
    PatternBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onKits);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override { return PluginProcessor::patternsRoot(); }
    void drawPreview(Graphics& g, int i) override;
    void drawButtons(Graphics& g) override;
    Status status() const override;
    void onSoftButton(unsigned btn, bool v) override;
    int fixedEntries() const override { return 1; }
    String emptyHint() const override;
    bool deletable(int i) const override { return i > 0 && i < int(entries_.size()); }
    String deleteEntry(int i) override;

private:
    struct Entry {
        String name;
        String path;        // "" = the save line
        StringArray lines;  // the file, for the preview
    };

    PluginProcessor& processor_;
    std::function<void()> onDone_, onKits_;
    std::vector<Entry> entries_;
    String select_;  // the next scan starts here (a pattern just saved), else on what is playing

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PatternBrowser)
};
