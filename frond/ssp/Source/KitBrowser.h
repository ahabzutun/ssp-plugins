#pragma once

#include <array>
#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Kit chooser (common/sspkit/ListBrowser): the built-in synths, "+ new kit" and "+ micro kit" (open
// the maker), Frond's kits (PluginProcessor::kitsRoot()), then Surge's kits (surgeKitsRoot()), which
// are imported into Frond's folder - kick and snare first - and loaded.
//   any encoder / up-down buttons : move through the list
//   encoder push                  : load / open the maker / import
//   soft buttons 1-8              : audition the loaded kit's slots
class KitBrowser : public sspkit::ListBrowser {
public:
    KitBrowser(PluginProcessor& p, std::function<void()> onDone,
               std::function<void(PluginProcessor::MakeMode)> onMake);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    String subtitle() const override { return PluginProcessor::kitsRoot(); }
    bool beforeDraw() override;
    void drawPreview(Graphics& g, int i) override;
    void drawButtons(Graphics& g) override;
    Status status() const override;
    void onSoftButton(unsigned btn, bool v) override;

private:
    struct Entry {
        enum Kind { SYNTHS, MAKE_DRUMS, MAKE_MICRO, HEADER, KIT, SURGE } kind;
        String name, path;
        std::array<std::string, frond::kSlots> slots{};  // file per Frond slot, for the preview
    };

    PluginProcessor& processor_;
    std::function<void()> onDone_;
    std::function<void(PluginProcessor::MakeMode)> onMake_;
    std::vector<Entry> entries_;
    bool wasBusy_ = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KitBrowser)
};
