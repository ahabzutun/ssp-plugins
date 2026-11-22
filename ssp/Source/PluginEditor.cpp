#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

// pages as you step through them; "RING" is the selected ring's page (one of six)
const char* kPageNames[] = { "RING", "RINGS", "NETWORK", "MOTION", "SOUND", "TONE", "AUTO", "CLOCK", "INPUT", "SPACE" };
constexpr int kPages = 10;
constexpr int kRingPages = schwarm::kRings;  // physical pages 0..5
const char* kClockNames[] = { "auto", "internal", "clock in", "midi" };

// field area (the parameter row starts at y 380)
// below the SSP's title line and two status rows, left of the SSP's menu column (x 1530)
constexpr float kFx = 14.0f, kFy = 98.0f, kFw = 1500.0f, kFh = 272.0f;

const Colour kDim(0xff1c2a2e);
const Colour kLink(0xff3a5a60);
const Colour kParticle(0xff4fb3bf);
const Colour kHot(0xfffff2d0);
const Colour kAccent(0xffff9a1f);
const Colour kRingCol(0xff7fa8b0);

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
    for (int k = 0; k < schwarm::kRings; ++k)
        addParamPage(c(*pr.ringX[size_t(k)], 0.02f, 0.005f), c(*pr.ringY[size_t(k)], 0.02f, 0.005f),
                     c(*pr.ringZ[size_t(k)], 0.02f, 0.005f), c(*pr.ringAngle[size_t(k)], 5.0f, 1.0f));
    addParamPage(c(*pr.rings, 1.0f, 1.0f), c(pr.radius, 0.02f, 0.005f), c(*pr.inset, 0.05f, 0.01f),
                 c(*pr.orbit, 0.25f, 0.05f));
    addParamPage(c(pr.reach, 1.0f, 1.0f), c(pr.likeness, 0.05f, 0.01f), c(pr.spread, 0.05f, 0.01f),
                 c(pr.rest, 0.05f, 0.01f));
    addParamPage(c(pr.pattern, 1.0f, 1.0f), c(pr.motion, 0.05f, 0.01f), c(pr.rate, 0.05f, 0.01f),
                 c(pr.swell, 0.05f, 0.01f));
    addParamPage(c(pr.stretch, 0.05f, 0.01f), c(pr.grain, 5.0f, 1.0f), c(pr.gspread, 0.05f, 0.01f),
                 c(pr.borrow, 0.05f, 0.01f));
    addParamPage(c(pr.pitch, 1.0f, 1.0f), c(pr.delay, 0.05f, 0.01f), c(pr.level, 0.05f, 0.01f),
                 c(pr.pan, 1.0f, 1.0f));
    addParamPage(c(pr.autoOn, 1.0f, 1.0f), c(pr.bars, 1.0f, 1.0f), c(pr.hold, 1.0f, 1.0f), c(pr.seed, 1.0f, 1.0f));
    addParamPage(c(pr.clockSrc, 1.0f, 1.0f), c(pr.bpm, 1.0f, 0.1f), c(pr.sync, 1.0f, 1.0f), c(pr.msync, 1.0f, 1.0f));
    addParamPage(c(pr.follow, 1.0f, 1.0f), c(pr.tcircle, 1.0f, 1.0f), c(pr.notes, 1.0f, 1.0f),
                 c(pr.velocity, 0.05f, 0.01f));
    addParamPage(c(pr.depth, 0.05f, 0.01f), c(pr.view, 5.0f, 1.0f), c(*pr.pull, 0.05f, 0.01f), nullptr);

    std::shared_ptr<bcontrol_type> b[8];
    for (int i = 0; i < PluginProcessor::kTouchPads; ++i)
        b[i] = std::make_shared<bcontrol_type>(*pr.touch[i], 24, kParticle, Colours::black, true);
    b[6] = std::make_shared<bcontrol_type>(pr.hold, 24, kAccent, Colours::black, false);  // latching
    b[7] = std::make_shared<bcontrol_type>(pr.next, 24, kAccent, Colours::black, true);
    addButtonPage(b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
}

int MainView::logicalPage() const {
    return paramPage_ < unsigned(kRingPages) ? 0 : int(paramPage_) - kRingPages + 1;
}

void MainView::showPage(unsigned np) {
    if (np == paramPage_ || np >= controlPages_.size()) return;
    for (auto& c : controlPages_[paramPage_].control_)
        if (c) {
            c->setVisible(false);
            c->active(false);
        }
    paramPage_ = np;
    for (auto& c : controlPages_[paramPage_].control_)
        if (c) {
            c->setVisible(true);
            c->active(true);
        }
}

void MainView::chgParamPage(int delta, bool) {
    const int next = jlimit(0, kPages - 1, logicalPage() + (delta > 0 ? 1 : delta < 0 ? -1 : 0));
    showPage(next == 0 ? unsigned(processor_.selectedRing()) : unsigned(next - 1 + kRingPages));
}

void MainView::nextRing() {
    processor_.selectRing((processor_.selectedRing() + 1) % processor_.ringsInUse());
}

void MainView::drawView(Graphics& g) {
    // the RING page follows the selected ring (pads and RING+ select)
    if (logicalPage() == 0 && paramPage_ != unsigned(processor_.selectedRing()))
        showPage(unsigned(processor_.selectedRing()));
    ssp::LineParamEditor::drawView(g);
    processor_.uiSnapshot(snap_);
    drawField(g);
    drawStatus(g);
}

void MainView::drawField(Graphics& g) {
    g.setColour(kDim);
    g.drawRect(Rectangle<float>(kFx - 2, kFy - 2, kFw + 4, kFh + 4), 1.0f);

    // the SSP only runs modules that are patched: say so instead of showing an empty field
    const double now = Time::getMillisecondCounterHiRes();
    const uint32_t blocks = processor_.audioBlocks();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = now;
    }
    const bool running = blocks > 0 && now - lastBlocksChange_ < 500.0;
    const auto& s = snap_;
    if (!running || s.n == 0) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(28, Font::plain)));
        String msg = "no pack loaded - press PACKS";
        if (!running) msg = "not running - patch Mix L / Mix R to an output";
        g.drawText(msg, Rectangle<float>(kFx, kFy, kFw, kFh), Justification::centred);
        if (s.n == 0) return;
    }

    // 3D -> screen: turn around the vertical axis by View (does not change the sound). Seen from
    // the front (View 0) depth shows as size and shade: smaller and dimmer = further back.
    const float yaw = val(processor_.params_.view) * 0.01745329f, cy = std::cos(yaw), sy = std::sin(yaw);
    const float depth = jlimit(0.0f, 1.0f, s.depth);
    struct P2 {
        float x, y, back;  // back: 0 front .. 1 back, after turning
    };
    auto project = [&](float x, float y, float z) {
        const float X = x - 0.5f, Z = (z - 0.5f) * depth;
        const float xr = X * cy + Z * sy, zr = -X * sy + Z * cy;
        return P2{ fieldX(jlimit(0.0f, 1.0f, 0.5f + xr)), fieldY(y), jlimit(0.0f, 1.0f, 0.5f + zr) };
    };
    P2 pp[schwarm::kMaxFragments];
    for (int i = 0; i < s.n; ++i) pp[i] = project(s.x[i], s.y[i], s.z[i]);

    drawRings(g, [&](float x, float y, float z, float& sx, float& sy, float& back) {
        const auto q = project(x, y, z);
        sx = q.x;
        sy = q.y;
        back = q.back;
    });

    // links, each pair once, batched into three paths by activity (one stroke each is much
    // cheaper on the SSP than a stroke per line)
    Path links[3];
    for (int i = 0; i < s.n; ++i) {
        for (int k = 0; k < schwarm::kMaxLinks; ++k) {
            const int j = s.links[i][k];
            if (j == i || j >= s.n) continue;
            if (j < i) {  // drawn already if j links back to i
                bool back = false;
                for (int q = 0; q < schwarm::kMaxLinks; ++q) back |= s.links[j][q] == i;
                if (back) continue;
            }
            const float a = std::max(s.act[i], s.act[j]);
            Path& p = links[a > 0.5f ? 2 : a > 0.12f ? 1 : 0];
            p.startNewSubPath(pp[i].x, pp[i].y);
            p.lineTo(pp[j].x, pp[j].y);
        }
    }
    g.setColour(kLink.withAlpha(0.45f));
    g.strokePath(links[0], PathStrokeType(1.0f));
    g.setColour(kLink.interpolatedWith(kHot, 0.5f).withAlpha(0.7f));
    g.strokePath(links[1], PathStrokeType(2.0f));
    g.setColour(kHot.withAlpha(0.9f));
    g.strokePath(links[2], PathStrokeType(3.0f));

    // borrows: a sound lending its material to a neighbour
    if (s.nBorrows > 0) {
        Path borrows;
        for (int b = 0; b < s.nBorrows; ++b) {
            const auto& br = s.borrows[b];
            if (br.from >= s.n || br.to >= s.n) continue;
            borrows.startNewSubPath(pp[br.from].x, pp[br.from].y);
            borrows.lineTo(pp[br.to].x, pp[br.to].y);
        }
        g.setColour(kAccent.withAlpha(0.8f));
        g.strokePath(borrows, PathStrokeType(3.0f));
    }

    // particles, batched by depth (3 bands, drawn back to front) and activity (4 shades);
    // ones that just fired get a soft halo (two faint rings of light, one path each)
    Path dots[3][4], halo[2];
    for (int i = 0; i < s.n; ++i) {
        const float a = std::min(1.0f, s.act[i]);
        const float near = 1.25f - 0.6f * pp[i].back;  // 1.25 at the front .. 0.65 at the back
        const float r = (4.0f + 4.0f * std::min(2.0f, s.size[i]) + 7.0f * a) * near;
        const int band = std::min(2, int(pp[i].back * 3.0f));
        dots[band][std::min(3, int(a * 4.0f))].addEllipse(pp[i].x - r, pp[i].y - r, 2 * r, 2 * r);
        if (a > 0.25f) {
            const float h1 = r * (1.6f + a), h2 = r * (2.4f + 2.0f * a);
            halo[0].addEllipse(pp[i].x - h1, pp[i].y - h1, 2 * h1, 2 * h1);
            halo[1].addEllipse(pp[i].x - h2, pp[i].y - h2, 2 * h2, 2 * h2);
        }
    }
    g.setColour(kHot.withAlpha(0.06f));
    g.fillPath(halo[1]);
    g.setColour(kHot.withAlpha(0.12f));
    g.fillPath(halo[0]);
    for (int band = 2; band >= 0; --band)
        for (int b = 0; b < 4; ++b) {
            const Colour c = kParticle.interpolatedWith(kHot, float(b) / 3.0f);
            g.setColour(c.interpolatedWith(kDim, 0.25f * float(band)));
            g.fillPath(dots[band][b]);
        }

    // trigger points on top of everything
    const int sel = processor_.selectedRing();
    for (int k = 0; k < s.rings; ++k) {
        const auto q = project(s.pointX[k], s.pointY[k], s.pointZ[k]);
        const float heat = jlimit(0.0f, 1.0f, s.ringHeat[k]);
        const float r = (5.0f + 3.0f * (k == sel)) * (1.2f - 0.5f * q.back);
        if (heat > 0.05f) {
            const float hr = r + 18.0f * heat;
            g.setColour(kHot.withAlpha(0.35f * heat));
            g.fillEllipse(q.x - hr, q.y - hr, 2 * hr, 2 * hr);
        }
        g.setColour((k == sel ? kAccent : kRingCol).interpolatedWith(kHot, heat));
        g.fillEllipse(q.x - r, q.y - r, 2 * r, 2 * r);
    }
}

// Each ring as an ellipse in 3D at its depth (fogged towards the back), its number, and a short
// fading trail behind its trigger point while Orbit turns it. Ring 1 keeps the attractor's cross.
void MainView::drawRings(Graphics& g, const std::function<void(float, float, float, float&, float&, float&)>& project) {
    const auto& s = snap_;
    const int sel = processor_.selectedRing();
    const float orbit = val(*processor_.params_.orbit);
    const float inset = jlimit(0.0f, 1.0f, val(*processor_.params_.inset));
    constexpr int kSeg = 40;
    g.setFont(Font(FontOptions(18, Font::plain)));
    for (int k = 0; k < s.rings; ++k) {
        const float cx = s.ringX[k], cy = s.ringY[k], cz = s.ringZ[k], rad = s.radius;
        Path ring;
        float back = 0.0f, sx, sy, b;
        for (int i = 0; i <= kSeg; ++i) {
            const float th = 6.2831853f * float(i) / float(kSeg);
            project(cx + rad * std::cos(th), cy - rad * std::sin(th), cz, sx, sy, b);
            if (i == 0) ring.startNewSubPath(sx, sy);
            else ring.lineTo(sx, sy);
            back += b;
        }
        back /= float(kSeg + 1);
        const float heat = jlimit(0.0f, 1.0f, s.ringHeat[k]);
        const Colour base = k == sel ? kAccent : kRingCol;
        const Colour col = base.interpolatedWith(kDim, 0.6f * back).interpolatedWith(kHot, 0.5f * heat);
        g.setColour(col.withAlpha(0.85f - 0.45f * back));
        g.strokePath(ring, PathStrokeType((k == sel ? 2.0f : 1.2f) + 2.0f * heat));

        // trail: the last tenth of a turn behind the point, fading out
        if (std::fabs(orbit) > 0.01f) {
            const float pr = rad * (1.0f - inset);
            const float th0 = std::atan2(-(s.pointY[k] - cy), s.pointX[k] - cx);
            const float dir = orbit > 0 ? -1.0f : 1.0f;
            for (int seg = 0; seg < 4; ++seg) {
                Path tr;
                for (int i = 0; i <= 4; ++i) {
                    const float th = th0 + dir * 0.157f * (float(seg) + float(i) / 4.0f);
                    project(cx + pr * std::cos(th), cy - pr * std::sin(th), cz, sx, sy, b);
                    if (i == 0) tr.startNewSubPath(sx, sy);
                    else tr.lineTo(sx, sy);
                }
                g.setColour(base.withAlpha(0.6f * (1.0f - float(seg) / 4.0f)));
                g.strokePath(tr, PathStrokeType(2.5f - 0.5f * float(seg)));
            }
        }

        // number above the ring; ring 1 also gets its cross at the centre
        project(cx, cy - rad, cz, sx, sy, b);
        g.setColour(col);
        g.drawText(String(k + 1), int(sx) - 20, int(sy) - 24, 40, 20, Justification::centred);
        if (k == 0) {
            project(cx, cy, cz, sx, sy, b);
            g.drawLine(sx - 10, sy, sx + 10, sy, 1.5f);
            g.drawLine(sx, sy - 10, sx, sy + 10, 1.5f);
        }
    }
}

// two rows between the SSP's title line and the field
void MainView::drawStatus(Graphics& g) {
    const auto& s = snap_;
    const auto info = processor_.packInfo();
    constexpr int r1 = 38, r2 = 66, right = int(kFx + kFw);

    // row 1: pack (left); state, energy, voices (right)
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(22, Font::plain)));
    String pack = info.loading ? info.status : info.name;
    if (!info.loading && info.fragments > 0) pack << "  " << info.fragments << " fragments";
    if (!info.loading && info.status.isNotEmpty()) pack << "  (" << info.status.replaceCharacters("\n", " ") << ")";
    g.drawText(pack, int(kFx), r1, 900, 26, Justification::centredLeft, true);

    g.setColour(s.state == int(schwarm::State::Merging) ? kAccent : Colours::white);
    g.drawText(schwarm::stateName(schwarm::State(s.state)), right - 420, r1, 130, 26, Justification::centredLeft);
    g.setColour(kDim);
    g.fillRect(right - 285, r1 + 7, 160, 12);
    g.setColour(kParticle);
    g.fillRect(float(right - 285), float(r1 + 7), 160.0f * jlimit(0.0f, 1.0f, s.energy), 12.0f);
    g.setColour(Colours::grey);
    g.drawText(String(s.activeVoices) + " voices", right - 115, r1, 115, 26, Justification::centredRight);

    // row 2: page and pattern (left); autonomous phrase (middle); clock (right)
    const int page = logicalPage();
    String pageName = kPageNames[page];
    if (page == 0) pageName << " " << (processor_.selectedRing() + 1);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.setColour(Colours::grey);
    g.drawText(pageName + "  " + String(page + 1) + "/" + String(kPages) + "    pattern: " +
                   schwarm::patternName(s.pattern),
               int(kFx), r2, 560, 24, Justification::centredLeft);

    if (s.autoOn) {
        const int dx = 600;
        for (int i = 0; i < schwarm::kPhraseSteps; ++i) {
            g.setColour(i == s.phraseStep ? kAccent : (i % 4 == 0 ? Colours::grey : Colours::darkgrey));
            g.fillEllipse(float(dx + i * 18), float(r2 + 6), 12.0f, 12.0f);
        }
        g.setColour(s.hold ? kAccent : Colours::grey);
        g.drawText("phrase " + String(s.phraseIndex) + (s.hold ? "  HOLD" : ""), dx + 300, r2, 200, 24,
                   Justification::centredLeft);
    }

    auto& pr = processor_.params_;
    const auto clock = processor_.activeClock();
    String clockText = String("clock: ") + kClockNames[clock];
    if (clock == PluginProcessor::CLK_INTERNAL) clockText << "  " << int(val(pr.bpm) + 0.5f) << " bpm";
    if (val(pr.msync) > 0.5f) clockText << "   motion x" << String(s.tempo, 2);
    g.setColour(Colours::grey);
    g.drawText(clockText, right - 460, r2, 460, 24, Justification::centredRight);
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
    rightBtn_.label("RING+");
    addAndMakeVisible(rightBtn_);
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
    rightBtn_.setVisible(main);  // RING+ too
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    leftBtn_.toFront(false);
    rightBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (v) return;                           // act on release
    if (view_ == V_PACKS)
        packs_->loadSelected();  // goes back to the main view, or on to the maker
    else if (view_ == V_MAKE)
        make_->make();  // goes back to the main view when done
    else
        setView(V_PACKS);
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (v) return;
    if (view_ == V_PACKS) setView(V_MAIN);
    else if (view_ == V_MAKE) setView(V_PACKS);
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);  // button highlight only
    if (!v && view_ == V_MAIN) processor_.stop();
}

void PluginEditor::onRightButton(bool v) {
    ssp::BaseEditor::onRightButton(v);
    if (!v && view_ == V_MAIN) main_->nextRing();
}
