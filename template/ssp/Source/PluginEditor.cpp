#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "SOUND", "PATTERN", "CLOCK" };
const char* kClockNames[] = { "auto", "internal", "clock in", "midi" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;

const Colour kColour(0xff7fd17f);  // keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);

Font mono(float size) {
    return Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain));
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // one page per row of four encoders; order must match kPageNames
    addParamPage(c(pr.decay, 0.05f, 0.01f), c(pr.pitch, 1.0f, 1.0f), c(pr.level, 0.05f, 0.01f),
                 c(pr.velocity, 0.05f, 0.01f));
    addParamPage(c(pr.chance, 0.05f, 0.01f), c(pr.seed, 1.0f, 1.0f), nullptr, nullptr);
    addParamPage(c(pr.clockSrc, 1.0f, 1.0f), c(pr.bpm, 1.0f, 0.1f), nullptr, nullptr);

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.play, kColour, true), nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr);
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);

    // the 16 steps of the pattern; the current one lit
    const int cell = kFw / tmpl::kSteps;
    const int step = (processor_.uiStep() + tmpl::kSteps - 1) % tmpl::kSteps;  // last played
    for (int k = 0; k < tmpl::kSteps; ++k) {
        const Rectangle<int> r(kFx + k * cell + 6, kFy + 90, cell - 12, 120);
        const bool fires = processor_.uiStepFires(k);
        g.setColour(k == step ? kAccent : fires ? kColour : kDim);
        if (fires || k == step)
            g.fillRect(r);
        else
            g.drawRect(r, 2);
    }

    // status line
    g.setFont(mono(26.0f));
    g.setColour(kText);
    const int page = std::min(int(paramPage_), 2);
    g.drawText(String(kPageNames[page]) + " " + String(page + 1) + "/3", kFx, kFy + kFh - 40, 400, 30,
               Justification::left);
    g.drawText("CLOCK " + String(kClockNames[processor_.activeClock()]).toUpperCase(), kFx + kFw - 500,
               kFy + kFh - 40, 500, 30, Justification::right);

    // the SSP only runs modules that are patched: say so instead of looking broken
    const uint32_t blocks = processor_.audioBlocks();
    const double now = Time::getMillisecondCounterHiRes();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = now;
    }
    if (now - lastBlocksChange_ > 500.0) {
        g.setColour(kAccent);
        g.setFont(mono(34.0f));
        g.drawText("not running - patch Mix L / Mix R", kFx, kFy + 20, kFw, 40, Justification::centred);
    }
}

// ---- about view ----

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(mono(30.0f));
    g.drawText("tmpl", kFx, kFy + 20, kFw, 40, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawMultiLineText("TMPL_DESCRIPTION\n\nahabzutun/ssp-plugins - AGPL-3.0\nbuilt on TheTechnobear's SSP framework",
                        kFx, kFy + 100, kFw);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    about_ = std::make_shared<AboutView>(p);
    addView(main_);
    addView(about_);

    leftBtn_.label("STOP");
    addAndMakeVisible(leftBtn_);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    const bool main = newView == V_MAIN;
    rightShiftBtn_.label(main ? "ABOUT" : "BACK");
    leftShiftBtn_.label("");
    leftShiftBtn_.setVisible(false);
    leftBtn_.setVisible(main);
    rightShiftBtn_.toFront(false);
    leftBtn_.toFront(false);
    repaint();
}

// True on a release that should act: its press was seen here not long ago, and the other shift
// button was not held at any point in between (both together open / close MIDI learn).
bool PluginEditor::shiftAct(double& mine, double other, bool v) {
    const double now = Time::getMillisecondCounterHiRes() / 1000.0;
    const bool otherHeld = other > 0.0 && now - other < kShiftHoldS;
    if (v) {
        shiftCombo_ = otherHeld;
        mine = now;
        return false;
    }
    const bool act = mine > 0.0 && now - mine < kShiftHoldS && !shiftCombo_ && !otherHeld;
    mine = 0.0;
    if (!otherHeld) shiftCombo_ = false;
    return act;
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shiftAct(rsAt_, lsAt_, v)) return;  // act on a lone release
    setView(view_ == V_MAIN ? V_ABOUT : V_MAIN);
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    shiftAct(lsAt_, rsAt_, v);  // only tracked, for the both-shifts combination
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);
    if (!v && view_ == V_MAIN) processor_.stop();
}
