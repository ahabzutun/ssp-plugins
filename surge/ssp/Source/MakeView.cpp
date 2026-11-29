#include "MakeView.h"

#include "kette/KitMaker.h"

namespace {
sspkit::WavPicker::Style style() {
    sspkit::WavPicker::Style s;
    s.accent = Colours::orange;
    s.root = PluginProcessor::samplesRoot();
    s.maxPicks = kette::kKitMakerMaxFiles;
    s.maxSecondsPerFile = double(kette::kKitMakerMaxFileSeconds);
    return s;
}
}  // namespace

MakeView::MakeView(PluginProcessor& p, std::function<void()> onMade)
    : sspkit::WavPicker(&p, style(), std::move(onMade)), processor_(p) {}

String MakeView::plan() const {
    if (picks().isEmpty()) return "short files are hits as they are, long ones are chopped at their attacks";
    return "sorted by sound: 1 kick 2 rim 3 snare 4 clap 5 perc 6 tom 7 hat 8 open hat";
}

sspkit::WavPicker::MakeState MakeView::makeState() const {
    const auto info = processor_.makeInfo();
    return { info.busy, info.progress, info.status };
}
