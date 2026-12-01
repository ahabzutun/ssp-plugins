#pragma once

#include <functional>
#include <vector>

#include "ListBrowser.h"
#include "PluginProcessor.h"

// Frosts (common/sspkit/ListBrowser): the WAVs in PluginProcessor::frostsRoot() - frozen layers
// saved by Sora, or any WAV put there (it is analysed like a capture).
//   encoders / up-down: move    encoder push or right shift (LOAD): load into the target    left shift: BACK
//   soft buttons 1-4: target channel FL FR RL RR    5: target layer (A-D, push to step)
//   first line "+ save ...": write the target layer as a new frost    8: DELETE, push again
class FrostBrowser : public sspkit::ListBrowser {
public:
    FrostBrowser(PluginProcessor& p, std::function<void()> onDone);

protected:
    void scan() override;
    int count() const override { return int(entries_.size()); }
    Row row(int i) const override;
    void activate(int i) override;
    Status status() const override;
    String subtitle() const override { return PluginProcessor::frostsRoot(); }
    bool beforeDraw() override;
    void drawPreview(Graphics& g, int i) override;
    void drawButtons(Graphics& g) override;
    void onSoftButton(unsigned btn, bool v) override;
    int fixedEntries() const override { return 1; }
    String emptyHint() const override;
    bool deletable(int i) const override { return i >= 1 && i < int(entries_.size()); }
    String deleteEntry(int i) override;
    String entryName(int i) const override { return entries_[size_t(i)].name; }

private:
    struct Entry {
        String name, path;
        double seconds = 0;
    };
    String target() const;
    PluginProcessor& processor_;
    std::function<void()> onDone_;
    std::vector<Entry> entries_;
    int ch_ = 0, layer_ = 0;  // where LOAD goes and what SAVE writes
    uint32_t serial_ = 0;     // the processor's finished jobs at the last scan
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FrostBrowser)
};
