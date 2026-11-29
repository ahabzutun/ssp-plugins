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
    const auto sound = processor_.soundInfo();
    g.setColour(sound.status.isNotEmpty() ? kAccent : kText);
    g.drawText(sound.status.isNotEmpty() ? sound.status : "SOUND " + sound.name.toUpperCase(), kFx + 400,
               kFy + kFh - 40, kFw - 900, 30, Justification::centred, true);
    g.setColour(kText);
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
    sounds_ = std::make_shared<SoundBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_MAKE); });
    make_ = std::make_shared<MakeView>(p, [this] { setView(V_MAIN); });
    about_ = std::make_shared<AboutView>(p);
    addView(main_);  // in enum order
    addView(sounds_);
    addView(make_);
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
    rightShiftBtn_.label(main ? "SOUNDS" : newView == V_SOUNDS ? "LOAD" : newView == V_MAKE ? "MAKE" : "");
    rightShiftBtn_.setVisible(newView != V_ABOUT);
    leftShiftBtn_.label(main ? "ABOUT" : "BACK");
    leftShiftBtn_.setVisible(true);
    leftBtn_.setVisible(main);
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    leftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    if (view_ == V_MAIN)
        setView(V_SOUNDS);
    else if (view_ == V_SOUNDS)
        sounds_->loadSelected();  // back to the main view, or on to the maker
    else if (view_ == V_MAKE)
        make_->make();  // back to the main view when it is made
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    setView(view_ == V_MAIN ? V_ABOUT : view_ == V_MAKE ? V_SOUNDS : V_MAIN);
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);
    if (!v && view_ == V_MAIN) processor_.stop();
}
