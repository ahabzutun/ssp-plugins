#include "MakeView.h"

#include <algorithm>

#include "schwarm/PackMaker.h"

namespace {
const Colour kAccent(0xffff9a1f);

sspkit::WavPicker::Style style() {
    sspkit::WavPicker::Style s;
    s.accent = kAccent;
    s.root = PluginProcessor::samplesRoot();
    s.maxPicks = schwarm::kMakerMaxFiles;
    s.maxSecondsPerFile = double(schwarm::kMakerMaxFileSeconds);
    s.countW = 400;  // the fragment count sits right of it
    s.shownPicks = 7;
    return s;
}
}  // namespace

MakeView::MakeView(PluginProcessor& p, std::function<void()> onMade)
    : sspkit::WavPicker(&p, style(), std::move(onMade)), processor_(p) {}

sspkit::WavPicker::MakeState MakeView::makeState() const {
    const auto info = processor_.makeInfo();
    return { info.busy, info.progress, info.status };
}

void MakeView::changeSetting(unsigned, int d) {
    fragments_ = std::clamp(fragments_ + 4 * d, 8, schwarm::kMaxFragments);
}

void MakeView::drawSettings(Graphics& g, int x) {
    g.setColour(kAccent);
    g.drawText(String(fragments_) + " fragments (encoder 4)", x + 300, 80, 300, 30, Justification::centredRight);
}
