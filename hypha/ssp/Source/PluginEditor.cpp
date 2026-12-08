#include "PluginEditor.h"

#include <map>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "POINT", "MODE", "FIELD", "SOUND", "TONE", "AUTO", "CLOCK", "INPUT", "SPACE", "MORE" };
constexpr int kPages = 10;
const char* kClockNames[] = { "auto", "internal", "clock in", "midi" };
const char* kStateNames[] = { "APART", "MERGING", "RETURNING" };

// the cloud panel: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530)
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;

const Colour kParticle(0xff4fb3bf);
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kTextDim(0xffe6e9ea);
const Colour kShade(0x40000000);

float val(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

Font mono(float size) {
    // kept per size: a font built fresh for every text costs a typeface lookup by name (~5 % of a
    // screen's time on the SSP, UiProfiler, Dec 2026)
    thread_local std::map<float, Font> fonts;
    auto it = fonts.find(size);
    if (it == fonts.end())
        it = fonts.emplace(size, Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain))).first;
    return it->second;
}

// text with a faint shade under it, so it reads on the light panel
void label(Graphics& g, const String& s, int x, int y, int w, int h, Justification j, Colour c) {
    g.setColour(kShade);
    g.drawText(s, x + 1, y + 1, w, h, j, false);
    g.setColour(c);
    g.drawText(s, x, y, w, h, j, false);
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p), image_(Image::ARGB, kFw, kFh, true) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kParticle);
    };
    // order must match kPageNames; the first five follow MYCEL's controls
    addParamPage(c(pr.attrX, 0.02f, 0.005f), c(pr.attrY, 0.02f, 0.005f), c(pr.attrZ, 0.02f, 0.005f),
                 c(pr.radius, 0.02f, 0.005f));
    addParamPage(c(*pr.mode, 1.0f, 1.0f), c(*pr.explore, 0.05f, 0.01f), c(pr.pattern, 1.0f, 1.0f),
                 c(pr.swell, 0.05f, 0.01f));
    addParamPage(c(pr.spread, 0.05f, 0.01f), c(pr.motion, 0.05f, 0.01f), c(pr.rate, 0.05f, 0.01f),
                 c(*pr.memory, 0.05f, 0.01f));
    addParamPage(c(pr.stretch, 0.05f, 0.01f), c(pr.borrow, 0.05f, 0.01f), c(*pr.chop, 50.0f, 5.0f),
                 c(pr.rest, 0.05f, 0.01f));
    addParamPage(c(pr.pitch, 1.0f, 1.0f), c(pr.level, 0.05f, 0.01f), c(pr.pan, 1.0f, 1.0f), c(pr.delay, 0.05f, 0.01f));
    addParamPage(c(pr.autoOn, 1.0f, 1.0f), c(pr.bars, 1.0f, 1.0f), c(pr.hold, 1.0f, 1.0f), c(pr.seed, 1.0f, 1.0f));
    addParamPage(c(pr.clockSrc, 1.0f, 1.0f), c(pr.clkRate, 1.0f, 1.0f), c(pr.bpm, 1.0f, 0.1f), c(pr.sync, 1.0f, 1.0f));
    addParamPage(c(pr.msync, 1.0f, 1.0f), nullptr, nullptr, nullptr);
    addParamPage(c(pr.follow, 1.0f, 1.0f), c(*pr.gate, 3.0f, 1.0f), c(pr.notes, 1.0f, 1.0f), c(pr.velocity, 0.05f, 0.01f));
    addParamPage(c(pr.depth, 0.05f, 0.01f), c(pr.view, 5.0f, 1.0f), c(*pr.tilt, 2.0f, 1.0f), c(*pr.pull, 0.05f, 0.01f));
    addParamPage(c(pr.reach, 1.0f, 1.0f), c(pr.likeness, 0.05f, 0.01f), c(pr.grain, 5.0f, 1.0f),
                 c(pr.gspread, 0.05f, 0.01f));

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(*pr.touch[0], kParticle, true), b(pr.autoOn, kAccent, false), b(pr.hold, kAccent, false),
                  b(pr.next, kAccent, true), b(pr.follow, kParticle, false), nullptr, nullptr, nullptr);
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    processor_.uiSnapshot(snap_);
    lastSnap_ = Time::getMillisecondCounterHiRes();
    drawField(g);
    if (!overlay_.active()) drawStatus(g);  // otherwise overlay() draws it
}

namespace {
// the status' three parts on screen (drawStatus' positions; text shade 1 px right and down)
const Rectangle<int> kStatusTL(kFx + 22, kFy + 12, 600, 74);
const Rectangle<int> kStatusTR(kFx + kFw - 22 - 400, kFy + 12, 400, 56);
const Rectangle<int> kStatusB(kFx + 22, kFy + kFh - 34 - 22, kFw - 44, 46);
}  // namespace

void MainView::overlay(unsigned char* buffer, int width, int height) {
    // only with the cloud on the GPU: drawn as pixels it lies under the status and moves every frame
    // (that paint runs every frame anyway); the overlay then goes inactive and the paint draws it all
    if (!builtForGpu_) return;
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    const double now = Time::getMillisecondCounterHiRes();
    bool fresh = false;
    auto snap = [&] {  // one snapshot for the frame's three parts, if any of them draws
        if (fresh || now - lastSnap_ < 100.0) return;
        processor_.uiSnapshot(snap_);
        lastSnap_ = now;
        fresh = true;
    };
    auto none = [](Graphics&) {};
    topLeftPatch_.drawCached(buffer, width, height, kStatusTL, 0.0, none,
                             [&](Graphics& g) { snap(); drawStatusTopLeft(g); }, 110.0);
    topRightPatch_.drawCached(buffer, width, height, kStatusTR, 0.0, none,
                              [&](Graphics& g) { snap(); drawStatusTopRight(g); }, 110.0);
    bottomPatch_.drawCached(buffer, width, height, kStatusB, 0.0, none,
                            [&](Graphics& g) { snap(); drawStatusBottom(g); }, 110.0);
    overlayControls(buffer, width, height);
}

namespace {
// the framework's parameter row (LineParamEditor: 4 controls from y 384, 900 wide) and soft buttons
// (BaseEditor: from x 900, y 379, 100 x 50 each); the row's background is the UI's 0x111111
const Rectangle<int> kParamArea(0, 379, 900, 101);
const Rectangle<int> kButtonArea(900, 379, 700, 101);
const Colour kUiBg(0xff111111);

// a child component painted into the overlay at its place on the view
void paintChild(Graphics& g, Component& c, Point<int> viewPos) {
    Graphics::ScopedSaveState s(g);
    const auto p = viewPos + c.getPosition();
    g.setOrigin(p);
    g.reduceClipRegion(c.getLocalBounds());
    c.paintEntireComponent(g, false);
}
}  // namespace

double MainView::shownValues() {
    double key = double(paramPage_) * 7919.0;
    int i = 1;
    for (auto* prm : processor_.getParameters()) key += double(prm->getValue()) * double(i++ * 31 + 7);
    return key;
}

void MainView::overlayControls(unsigned char* buffer, int width, int height) {
    const double key = shownValues();
    const double still = double(paramPage_);  // the still part (the background) per page
    if (key != paramKey_ || !paramPatch_.showLast(buffer, width, height, kParamArea, still)) {
        paramPatch_.drawCached(buffer, width, height, kParamArea, still,
                               [](Graphics& g) {
                                   g.setColour(kUiBg);
                                   g.fillRect(kParamArea);
                               },
                               [&](Graphics& g) {
                                   if (paramPage_ < controlPages_.size())
                                       for (auto& c : controlPages_[paramPage_].control_)
                                           if (c && c->isVisible()) paintChild(g, *c, getPosition());
                               });
    }
    // the buttons fill their own rectangles: drawn over the last paint's
    if (key != buttonKey_ || !buttonPatch_.showLast(buffer, width, height, kButtonArea, still)) {
        buttonPatch_.drawCached(buffer, width, height, kButtonArea, still, [](Graphics&) {},
                                [&](Graphics& g) {
                                    for (auto& page : buttonPages_)
                                        for (auto& b : page.control_)
                                            if (b && b->isVisible()) paintChild(g, *b, getPosition());
                                });
    }
    paramKey_ = buttonKey_ = key;
}

schwarm::CloudView MainView::cloudView() const {
    auto& pr = processor_.params_;
    schwarm::CloudView view;
    view.yaw = val(pr.view) * 0.01745329f;
    view.tilt = val(*pr.tilt) * 0.01745329f;
    return view;
}

// the GPU draws the cloud while the host's GL pass keeps coming (it stops when the editor is
// hidden) and nothing switched it off
bool MainView::gpuWanted() const {
    return Time::getMillisecondCounterHiRes() - lastGL_ < 300.0 && !gl_.failed() && !processor_.forceCpuDrawing();
}

void MainView::drawField(Graphics& g) {
    const bool gpu = gpuWanted();
    if (gpu) {
        // built and drawn in drawGL; here only the panel's background under it
        builtForGpu_ = true;
        g.setColour(Colour(0xff111111));  // the SSP UI's background: no visible frame
        g.fillRect(kFx, kFy, kFw, kFh);
    } else {
        const double t0 = Time::getMillisecondCounterHiRes();
        if (t0 - lastBuild_ >= 45.0 || builtForGpu_) {
            auto view = cloudView();
            view.depth = jlimit(0.0f, 1.0f, snap_.depth);
            cloud_.setGeometry(nullptr);
            Image::BitmapData bd(image_, Image::BitmapData::writeOnly);
            cloud_.render(snap_, view, reinterpret_cast<uint32_t*>(bd.data), kFw, kFh, bd.lineStride / 4);
            buildMs_ += (float(Time::getMillisecondCounterHiRes() - t0) - buildMs_) * 0.1f;
            lastBuild_ = t0;
            builtForGpu_ = false;
            processor_.reportDrawing(false, buildMs_);
        }
        g.drawImageAt(image_, kFx, kFy);
    }

    // the SSP only runs modules that are patched: say so instead of showing an empty field
    const double now = Time::getMillisecondCounterHiRes();
    const uint32_t blocks = processor_.audioBlocks();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = now;
    }
    const bool running = blocks > 0 && now - lastBlocksChange_ < 500.0;
    if (!running || snap_.n == 0) {
        g.setFont(mono(26));
        label(g, running ? "NO PACK LOADED - PRESS PACKS" : "NOT RUNNING - PATCH MIX L / MIX R TO AN OUTPUT", kFx, kFy,
              kFw, kFh, Justification::centred, kText);
    }
}

// Every frame while the editor is shown. On the GPU path the cloud's geometry is rebuilt here
// (~20 times a second, from a snapshot of its own) rather than in the software paint, so the
// paint can be gated.
void MainView::drawGL(int width, int height) {
    const double t0 = Time::getMillisecondCounterHiRes();
    lastGL_ = t0;
    if (!builtForGpu_ || gl_.failed() || processor_.forceCpuDrawing()) return;  // the paint draws pixels
    if (t0 - lastBuild_ >= 45.0) {
        processor_.uiSnapshot(glSnap_);
        auto view = cloudView();
        view.depth = jlimit(0.0f, 1.0f, glSnap_.depth);
        cloud_.setGeometry(&geo_);
        cloud_.render(glSnap_, view, nullptr, kFw, kFh, kFw);
        buildMs_ += (float(Time::getMillisecondCounterHiRes() - t0) - buildMs_) * 0.1f;
        lastBuild_ = t0;
        processor_.reportDrawing(true, buildMs_);
    }
    // the editor is 1600 x 480 and fills the screen; lines stay between the title and the
    // parameter row, left of the menu column
    static const int clip[4] = { 0, 38, 1528, 376 - 38 };
    gl_.draw(geo_, float(kFx), float(kFy), 1600, 480, clip, width, height);
}

// MYCEL-style status in the panel's corners
void MainView::drawStatus(Graphics& g) {
    drawStatusTopLeft(g);
    drawStatusTopRight(g);
    drawStatusBottom(g);
}

void MainView::drawStatusTopLeft(Graphics& g) {
    const auto& s = snap_;
    const int x0 = kFx + 22, top = kFy + 12;

    // top left: state (and HOLD), pattern
    g.setFont(mono(20));
    String state = kStateNames[jlimit(0, 2, s.state)];
    if (s.autoOn && s.hold) state = "HOLD " + state;
    label(g, state, x0, top, 600, 24, Justification::centredLeft, kText);
    g.setFont(mono(17));
    String pat = String(schwarm::patternName(s.pattern)).toUpperCase();
    if (s.blend < 0.999f) pat = String(schwarm::patternName(s.patternFrom)).toUpperCase() + " > " + pat;
    label(g, pat, x0, top + 26, 600, 22, Justification::centredLeft, kTextDim);
    label(g, "MODE " + String(schwarm::modeName(s.mode)).toUpperCase(), x0, top + 50, 600, 22,
          Justification::centredLeft, kTextDim);
}

void MainView::drawStatusTopRight(Graphics& g) {
    const auto& s = snap_;
    const int x1 = kFx + kFw - 22, top = kFy + 12;

    // top right: what the voices do right now
    g.setFont(mono(22));
    label(g, "STRETCH " + String(s.stretchNow, 1) + "x", x1 - 400, top, 400, 26, Justification::centredRight, kText);
    label(g, "MIX " + String(int(100.0f * s.mixNow + 0.5f)) + "%", x1 - 400, top + 28, 400, 26,
          Justification::centredRight, kText);
}

void MainView::drawStatusBottom(Graphics& g) {
    const auto& s = snap_;
    const auto info = processor_.packInfo();
    const int x0 = kFx + 22, x1 = kFx + kFw - 22, bottom = kFy + kFh - 34;
    auto& pr = processor_.params_;

    // bottom left: pack, particles, page
    g.setFont(mono(16));
    String pack = info.loading ? info.status : info.name;
    String left = String(s.n) + " PARTICLES  -  " + pack.toUpperCase();
    if (!info.loading && info.status.isNotEmpty()) left << "  (" << info.status.replaceCharacters("\n", " ") << ")";
    label(g, left, x0, bottom, 760, 22, Justification::centredLeft, kTextDim);
    const int page = jlimit(0, kPages - 1, int(paramPage_));
    label(g, String(kPageNames[page]) + "  " + String(page + 1) + "/" + String(kPages), x0, bottom - 22, 400, 22,
          Justification::centredLeft, kTextDim);

    // middle, one line above the bottom one (the page's line; the voices / clock text on the bottom
    // line can reach to the middle): the phrase in Auto
    if (s.autoOn) {
        const int dx = kFx + kFw / 2 - 150, y = bottom - 22;
        for (int i = 0; i < schwarm::kPhraseSteps; ++i) {
            g.setColour(i == s.phraseStep ? kText : (i % 4 == 0 ? kTextDim : kTextDim.withAlpha(0.45f)));
            g.fillEllipse(float(dx + i * 18), float(y + 6), 10.0f, 10.0f);
        }
        label(g, "PHRASE " + String(s.phraseIndex), dx + schwarm::kPhraseSteps * 18 + 12, y, 160, 22,
              Justification::centredLeft, kTextDim);
    }

    // bottom right: voices, clock
    const auto clock = processor_.activeClock();
    String right = String(s.activeVoices) + " VOICES  -  CLOCK " + String(kClockNames[clock]).toUpperCase();
    if (clock == PluginProcessor::CLK_INTERNAL) right << " " << int(val(pr.bpm) + 0.5f) << " BPM";
    if (clock == PluginProcessor::CLK_MIDI) {
        const float midiBpm = processor_.uiMidiBpm();
        right << (midiBpm > 0.0f ? " " + String(midiBpm, 1) + " BPM" : String(" - NO PULSES"));
    }
    if (val(pr.msync) > 0.5f) right << "  MOTION x" << String(s.tempo, 2);
    right << "  -  " << (builtForGpu_ ? "GPU " : "CPU ") << String(buildMs_, 1) << " MS";
    label(g, right, x1 - 700, bottom, 700, 22, Justification::centredRight, kTextDim);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    packs_ = std::make_shared<PackBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_MAKE); });
    make_ = std::make_shared<MakeView>(p, [this] { setView(V_MAIN); });
    addView(main_);
    addView(packs_);
    addView(make_);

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
    rightShiftBtn_.label(newView == V_PACKS ? "LOAD" : newView == V_MAKE ? "MAKE" : "PACKS");
    leftShiftBtn_.label(main ? "" : "BACK");
    leftShiftBtn_.setVisible(!main);
    leftBtn_.setVisible(main);  // STOP lives on the main view
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    leftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    if (view_ == V_PACKS)
        packs_->loadSelected();  // goes back to the main view, or on to the maker
    else if (view_ == V_MAKE)
        make_->make();  // goes back to the main view when done
    else
        setView(V_PACKS);
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    if (view_ == V_PACKS) setView(V_MAIN);
    else if (view_ == V_MAKE) setView(V_PACKS);
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);  // button highlight only
    if (!v && view_ == V_MAIN) processor_.stop();
}

// the main view's status (MainView::overlay) and, while that runs, the CPU meter (its paint leaves it out)
void PluginEditor::overlay(unsigned char* buffer, int width, int height) {
    if (view_ != V_MAIN) return;
    main_->overlay(buffer, width, height);
    if (main_->overlayActive())
        cpuPatch_.drawCached(buffer, width, height, { 1490 - 330, 6, 330, 30 }, 0.0, [](Graphics&) {},
                             [&](Graphics& g) { drawCpuMeter(g, processor_.cpuMeter()); }, 250.0);
}

void PluginEditor::drawGL(int width, int height) {
    if (view_ == V_MAIN) main_->drawGL(width, height);
}
