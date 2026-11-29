#include "MakeView.h"

#include <algorithm>

namespace {
const Colour kColour(0xffd8c070);  // spore ochre (PluginEditor.cpp)

sspkit::WavPicker::Style style() {
    sspkit::WavPicker::Style s;
    s.accent = kColour;
    s.root = PluginProcessor::samplesRoot();
    s.single = true;
    s.keepPicksOnFailure = true;
    s.titleW = 200;
    s.pathX = 220, s.pathW = 660;
    s.helpFont = 20;
    return s;
}
}  // namespace

MakeView::MakeView(PluginProcessor& p, std::function<void()> onMade)
    : sspkit::WavPicker(&p, style(), std::move(onMade)), processor_(p) {
    settings_.maxSeconds = 10.0f;  // keeps the analysis (and the map) quick on the module
}

sspkit::WavPicker::MakeState MakeView::makeState() const {
    const auto info = processor_.makeInfo();
    return { info.busy, info.progress, info.status };
}

void MakeView::changeSetting(unsigned enc, int d) {
    if (enc == 1) settings_.resolution = std::clamp(settings_.resolution + 5.0f * float(d), 10.0f, 200.0f);
    else if (enc == 2) settings_.floorDb = std::clamp(settings_.floorDb + 5.0f * float(d), -90.0f, -20.0f);
    else if (enc == 3) settings_.maxSeconds = std::clamp(settings_.maxSeconds + float(d), 1.0f, 30.0f);
}

String MakeView::help() const {
    return "push enc 1: open / pick    MAKE: analyse, save to " + PluginProcessor::mapsRoot() + ", load";
}

// right: the chosen file and the settings
void MakeView::drawPanel(Graphics& g, const MakeState& info) {
    const int x = 910;
    const String picked = picks().isEmpty() ? String() : picks()[0];
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.setColour(picked.isEmpty() ? Colours::grey : Colours::white);
    g.drawText(picked.isEmpty() ? String("push encoder 1 on a WAV to pick it") : File(picked).getFileName(), x, 80, 600,
               30, Justification::centredLeft, true);
    const String rows[3] = { "resolution  " + String(int(settings_.resolution)) + " Hz   (enc 2)",
                             "floor       " + String(int(settings_.floorDb)) + " dB   (enc 3)",
                             "use first   " + String(int(settings_.maxSeconds)) + " s    (enc 4)" };
    g.setFont(Font(FontOptions(Font::getDefaultMonospacedFontName(), 24, Font::plain)));
    for (int k = 0; k < 3; ++k) {
        g.setColour(kColour);
        g.drawText(rows[k], x, 124 + k * 34, 600, 32, Justification::centredLeft);
    }
    g.setFont(Font(FontOptions(17, Font::plain)));
    g.setColour(Colours::grey);
    g.drawFittedText("lower resolution: more, closer partials (slower). Lower floor: quieter partials too.", x, 232, 600,
                     44, Justification::topLeft, 2);

    // status / progress (above the SSP's button grid at y 379)
    const int sy = 300;
    if (info.busy) {
        g.setColour(Colour(0xff2a2618));
        g.fillRect(x, sy, 600, 10);
        g.setColour(kColour);
        g.fillRect(float(x), float(sy), 600.0f * info.progress, 10.0f);
    }
    g.setFont(Font(FontOptions(17, Font::plain)));
    g.setColour(info.status.startsWith("failed") ? Colours::red : Colours::white);
    g.drawFittedText(info.busy ? info.status : (info.status.isEmpty() ? String("pick a WAV, then MAKE") : info.status), x,
                     sy + 14, 600, 44, Justification::topLeft, 2);
}
