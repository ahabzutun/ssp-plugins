#include "MakeView.h"

namespace {
sspkit::WavPicker::Style style() {
    sspkit::WavPicker::Style s;
    s.accent = Colour(0xff7fd17f);  // as in PluginEditor.cpp
    s.root = PluginProcessor::samplesRoot();
    s.maxPicks = tmpl::kMakerMaxFiles;
    return s;
}
}  // namespace

MakeView::MakeView(PluginProcessor& p, std::function<void()> onMade)
    : sspkit::WavPicker(&p, style(), std::move(onMade)), processor_(p) {}

sspkit::WavPicker::MakeState MakeView::makeState() const {
    const auto info = processor_.makeInfo();
    return { info.busy, info.progress, info.status };
}

String MakeView::plan() const {
    if (picks().isEmpty()) return {};
    return "MAKE: one sound, the picks in order, at most " + String(int(tmpl::kMaxSoundSeconds)) + " s";
}
