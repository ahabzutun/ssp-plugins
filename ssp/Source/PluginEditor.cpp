#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "PLAY", "NETWORK", "MOTION", "SOUND", "TONE", "AUTO", "SETUP" };
constexpr int kPages = 7;
const char* kClockNames[] = { "auto", "internal", "clock in", "midi" };

// field area (top of the screen; the parameter row starts at y 380)
constexpr float kFx = 12.0f, kFy = 12.0f, kFw = 1576.0f, kFh = 356.0f;

const Colour kDim(0xff1c2a2e);
const Colour kLink(0xff3a5a60);
const Colour kParticle(0xff4fb3bf);
const Colour kHot(0xfffff2d0);
const Colour kAccent(0xffff9a1f);

float fieldX(float x) { return kFx + x * kFw; }
float fieldY(float y) { return kFy + y * kFh; }

float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kParticle);
    };
    // order must match kPageNames
    addParamPage(c(pr.attrX, 0.02f, 0.005f), c(pr.attrY, 0.02f, 0.005f), c(pr.radius, 0.02f, 0.005f),
                 c(pr.velocity, 0.05f, 0.01f));
    addParamPage(c(pr.reach, 1.0f, 1.0f), c(pr.likeness, 0.05f, 0.01f), c(pr.spread, 0.05f, 0.01f),
                 c(pr.rest, 0.05f, 0.01f));
    addParamPage(c(pr.pattern, 1.0f, 1.0f), c(pr.motion, 0.05f, 0.01f), c(pr.rate, 0.05f, 0.01f),
                 c(pr.swell, 0.05f, 0.01f));
    addParamPage(c(pr.stretch, 0.05f, 0.01f), c(pr.grain, 5.0f, 1.0f), c(pr.gspread, 0.05f, 0.01f),
                 c(pr.borrow, 0.05f, 0.01f));
    addParamPage(c(pr.pitch, 1.0f, 1.0f), c(pr.delay, 0.05f, 0.01f), c(pr.sync, 1.0f, 1.0f),
                 c(pr.level, 0.05f, 0.01f));
    addParamPage(c(pr.autoOn, 1.0f, 1.0f), c(pr.bars, 1.0f, 1.0f), c(pr.hold, 1.0f, 1.0f), c(pr.seed, 1.0f, 1.0f));
    addParamPage(c(pr.clockSrc, 1.0f, 1.0f), c(pr.bpm, 1.0f, 0.1f), c(pr.pan, 1.0f, 1.0f), c(pr.follow, 1.0f, 1.0f));

    std::shared_ptr<bcontrol_type> b[8];
    for (int i = 0; i < PluginProcessor::kTouchPads; ++i)
        b[i] = std::make_shared<bcontrol_type>(*pr.touch[i], 24, kParticle, Colours::black, true);
    b[6] = std::make_shared<bcontrol_type>(pr.hold, 24, kAccent, Colours::black, false);  // latching
    b[7] = std::make_shared<bcontrol_type>(pr.next, 24, kAccent, Colours::black, true);
    addButtonPage(b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    processor_.uiSnapshot(snap_);
    drawField(g);
    drawStatus(g);
}

void MainView::drawField(Graphics& g) {
    g.setColour(kDim);
    g.drawRect(Rectangle<float>(kFx - 2, kFy - 2, kFw + 4, kFh + 4), 1.0f);

    const auto& s = snap_;
    if (s.n == 0) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(28, Font::plain)));
        g.drawText("no pack loaded - press PACKS", Rectangle<float>(kFx, kFy, kFw, kFh), Justification::centred);
        return;
    }

    // touch pads: where the soft buttons strike
    static const float padX[] = { 0.17f, 0.5f, 0.83f }, padY[] = { 0.3f, 0.7f };
    g.setColour(kDim);
    for (float py : padY)
        for (float px : padX) g.drawEllipse(fieldX(px) - 10, fieldY(py) - 10, 20, 20, 1.0f);

    // links (each pair once is not guaranteed: kNN is not symmetric, so draw all, faint)
    for (int i = 0; i < s.n; ++i) {
        const float x0 = fieldX(s.x[i]), y0 = fieldY(s.y[i]);
        for (int k = 0; k < schwarm::kMaxLinks; ++k) {
            const int j = s.links[i][k];
            if (j == i || j >= s.n) continue;
            const float a = std::max(s.act[i], s.act[j]);
            g.setColour(kLink.interpolatedWith(kHot, std::min(1.0f, a)).withAlpha(0.35f + 0.5f * a));
            g.drawLine(x0, y0, fieldX(s.x[j]), fieldY(s.y[j]), 1.0f + 2.0f * a);
        }
    }

    // borrows: a sound lending its material to a neighbour
    for (int b = 0; b < s.nBorrows; ++b) {
        const auto& br = s.borrows[b];
        if (br.from >= s.n || br.to >= s.n) continue;
        g.setColour(kAccent.withAlpha(0.3f + 0.6f * std::min(1.0f, br.amount)));
        g.drawLine(fieldX(s.x[br.from]), fieldY(s.y[br.from]), fieldX(s.x[br.to]), fieldY(s.y[br.to]),
                   2.0f + 4.0f * br.amount);
    }

    // particles
    for (int i = 0; i < s.n; ++i) {
        const float a = std::min(1.0f, s.act[i]);
        const float r = 5.0f + 5.0f * std::min(2.0f, s.size[i]) + 8.0f * a;
        g.setColour(kParticle.interpolatedWith(kHot, a));
        g.fillEllipse(fieldX(s.x[i]) - r, fieldY(s.y[i]) - r, 2 * r, 2 * r);
    }

    // attractor and its radius
    const float ax = fieldX(s.attrX), ay = fieldY(s.attrY);
    g.setColour(kAccent);
    g.drawEllipse(ax - s.radius * kFw, ay - s.radius * kFh, 2 * s.radius * kFw, 2 * s.radius * kFh, 1.5f);
    g.drawLine(ax - 12, ay, ax + 12, ay, 2.0f);
    g.drawLine(ax, ay - 12, ax, ay + 12, 2.0f);
}

void MainView::drawStatus(Graphics& g) {
    const auto& s = snap_;
    const auto info = processor_.packInfo();

    // top left: name, pack
    g.setColour(kAccent);
    g.setFont(Font(FontOptions(28, Font::bold)));
    g.drawText("SCHWARM", 24, 18, 170, 34, Justification::left);
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(22, Font::plain)));
    String pack = info.loading ? info.status : info.name;
    if (!info.loading && info.fragments > 0) pack << "  " << info.fragments << " frags";
    if (!info.loading && info.status.isNotEmpty()) pack << "  (" << info.status.replaceCharacters("\n", " ") << ")";
    g.drawText(pack, 200, 18, 700, 34, Justification::left, true);

    // top right: state, energy, voices, clock
    const int rx = 1180;
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.setColour(s.state == int(schwarm::State::Merging) ? kAccent : Colours::white);
    g.drawText(schwarm::stateName(schwarm::State(s.state)), rx, 18, 140, 30, Justification::left);
    g.setColour(kDim);
    g.fillRect(rx + 140, 26, 120, 14);
    g.setColour(kParticle);
    g.fillRect(float(rx + 140), 26.0f, 120.0f * jlimit(0.0f, 1.0f, s.energy), 14.0f);
    g.setColour(Colours::grey);
    g.drawText(String(s.activeVoices) + " v", rx + 270, 18, 120, 30, Justification::right);

    auto& pr = processor_.params_;
    const auto clock = processor_.activeClock();
    String clockText = String("clock: ") + kClockNames[clock];
    if (clock == PluginProcessor::CLK_INTERNAL) clockText << "  " << int(val(pr.bpm) + 0.5f) << " bpm";
    g.drawText(clockText, rx, 48, 390, 26, Justification::left);

    // autonomous phrase: 16 dots + phrase number
    if (s.autoOn) {
        for (int i = 0; i < schwarm::kPhraseSteps; ++i) {
            g.setColour(i == s.phraseStep ? kAccent : (i % 4 == 0 ? Colours::grey : Colours::darkgrey));
            g.fillEllipse(float(rx + i * 18), 80.0f, 12.0f, 12.0f);
        }
        g.setColour(s.hold ? kAccent : Colours::grey);
        g.drawText((s.hold ? "HOLD  #" : "#") + String(s.phraseIndex), rx + 290, 72, 100, 26, Justification::right);
    }

    // bottom left of the field: current page and pattern
    const int page = std::min(int(paramPage_), kPages - 1);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(String(kPageNames[page]) + "  " + String(page + 1) + "/" + String(kPages) + "   pattern: " +
                   schwarm::patternName(s.pattern),
               24, 336, 700, 26, Justification::left);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    packs_ = std::make_shared<PackBrowser>(p, [this] { setView(V_MAIN); });
    addView(main_);
    addView(packs_);

    leftBtn_.setVisible(false);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    const bool packs = newView == V_PACKS;
    rightShiftBtn_.label(packs ? "LOAD" : "PACKS");
    leftShiftBtn_.label(packs ? "BACK" : "");
    leftShiftBtn_.setVisible(packs);
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (v) return;                           // act on release
    if (view_ == V_PACKS)
        packs_->loadSelected();  // goes back to the main view
    else
        setView(V_PACKS);
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (v) return;
    if (view_ == V_PACKS) setView(V_MAIN);
}
