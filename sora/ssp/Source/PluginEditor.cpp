#include "PluginEditor.h"

#include <map>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "MORPH", "SHAPE", "FREEZE", "LAYERS", "ROOM", "SETUP" };
constexpr int kPages = 6;
const char* kChannelNames[] = { "FL", "FR", "RL", "RR" };
const char* kLayerNames[] = { "A", "B", "C", "D" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;
constexpr int kMovingH = kFh - 40;  // header, channel rows and room: down to the status line

const Colour kColour(0xff9fc8ff);  // keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);
const Colour kFrost(0xffdfefff);

Font mono(float size) {
    // kept per size: a font built fresh for every text costs a typeface lookup by name (~5 % of a
    // screen's time on the SSP, UiProfiler, Dec 2026)
    thread_local std::map<float, Font> fonts;
    auto it = fonts.find(size);
    if (it == fonts.end())
        it = fonts.emplace(size, Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain))).first;
    return it->second;
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    for (auto& row : disp_)
        for (auto& d : row) d = -84.0f;  // the spectrum starts at the floor
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // one page per row of four encoders; order must match kPageNames
    addParamPage(c(pr.morph, 0.05f, 0.01f), c(pr.front, 0.05f, 0.01f), c(pr.flow, 0.05f, 0.01f),
                 c(pr.glide, 0.1f, 0.01f));
    addParamPage(c(pr.blur, 0.05f, 0.01f), c(pr.thin, 0.05f, 0.01f), c(pr.tilt, 0.05f, 0.01f),
                 c(pr.shift, 1.0f, 0.1f));
    addParamPage(c(pr.fade, 0.1f, 0.01f), c(pr.drift, 0.05f, 0.01f), c(pr.capture, 1.0f, 1.0f),
                 c(pr.mix, 0.05f, 0.01f));
    addParamPage(c(pr.target, 1.0f, 1.0f), c(pr.grabs, 1.0f, 1.0f), c(pr.direction, 1.0f, 1.0f),
                 c(pr.level, 0.05f, 0.01f));
    addParamPage(c(pr.room, 1.0f, 1.0f), c(pr.spread, 0.05f, 0.01f), c(pr.rotate, 0.05f, 0.01f), nullptr);
    addParamPage(c(pr.size, 1.0f, 1.0f), c(pr.overlap, 1.0f, 1.0f), c(pr.notes, 1.0f, 1.0f),
                 c(pr.shapeOn, 1.0f, 1.0f));

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(*pr.frz[0], kFrost, false), b(*pr.frz[1], kFrost, false), b(*pr.frz[2], kFrost, false),
                  b(*pr.frz[3], kFrost, false), b(pr.frzAll, kFrost, false), b(pr.grab, kAccent, true),
                  b(pr.clear, kAccent, true), nullptr);
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    if (!overlay_.active()) drawMoving(g);  // otherwise overlay() draws it on every frame

    // status line
    g.setFont(mono(26.0f));
    g.setColour(kText);
    const int page = std::min(int(paramPage_), kPages - 1);
    g.drawText(String(kPageNames[page]) + " " + String(page + 1) + "/" + String(kPages), kFx, kFy + kFh - 40, 400,
               30, Justification::left);
    g.setColour(kDim.brighter(0.6f));
    g.drawText("R-SHIFT GRAB   R-ARROW FROSTS   L-ARROW BYPASS", kFx + kFw - 900, kFy + kFh - 40, 900, 30,
               Justification::right);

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
        g.drawText("not running - patch the outputs", kFx, kFy + 120, kFw, 40, Justification::centred);
    }
}

// Every frame the host asks for, after the gate's image (the last paint, which leaves this block
// empty while the overlay runs) is in its buffer: header, channel rows and room, drawn into it.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    patch_.draw(buffer, width, height, { kFx, kFy, kFw, kMovingH }, [&](Graphics& g) { drawMoving(g); });
}

// the header, the four channel rows and the room: everything on the main view that moves
void MainView::drawMoving(Graphics& g) {
    auto& pr = processor_.params_;
    auto val = [](RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); };

    // header: the morph and shaping settings, the engine
    g.setFont(mono(24.0f));
    g.setColour(kText);
    String head;
    head << "FRONT " << String(val(pr.front), 2) << (val(pr.direction) > 0.5f ? " dn" : " up") << "  FLOW "
         << String(val(pr.flow), 2) << "  DRIFT " << String(val(pr.drift), 2);
    const float st = processor_.shiftNow();
    if (std::fabs(st) > 0.05f) head << "  SHIFT " << (st > 0 ? "+" : "") << String(st, 1);
    if (processor_.roomOn()) {
        const float rot = processor_.rotateNow();
        head << "  ROOM " << String(processor_.spreadNow(), 2);
        if (std::fabs(rot) > 0.005f) head << (rot > 0 ? " +" : " ") << String(rot, 2);
    }
    g.drawText(head, kFx, kFy + 4, 1000, 30, Justification::left);
    String eng;
    eng << "N " << processor_.fftSize() << " / " << processor_.fftOverlap() << "   "
        << String(roundToInt(processor_.latencyMs())) << " ms";  // String(x, 0) prints every decimal
    if (processor_.bypassed()) eng = "BYPASS   " + eng;
    g.setColour(processor_.bypassed() ? kAccent : kDim.brighter(0.6f));
    g.drawText(eng, kFx + kFw - 500, kFy + 4, 500, 30, Justification::right);

    // one row per channel: name, freeze bar, layers A-D with the morph marker, spectrum
    const int rowY = kFy + 52, rowH = 62;
    const int barX = kFx + 50, barW = 110;
    const int lx = kFx + 180, lw = 100, lstep = 112;  // layer chips
    const int sx = kFx + 640, sw = kFw - 640 - 290;   // spectrum strip (the room view to its right)
    constexpr float kFloorDb = -84.0f;
    for (int c = 0; c < 4; ++c) {
        const auto v = processor_.channelView(c);
        const int y = rowY + c * rowH;
        const Colour on = v.active ? kText : kDim;
        g.setColour(on);
        g.setFont(mono(26.0f));
        g.drawText(kChannelNames[c], kFx, y, 50, rowH - 12, Justification::centredLeft);
        // freeze amount
        g.setColour(kDim);
        g.drawRect(barX, y + 10, barW, rowH - 32, 2);
        if (v.freeze > 0.0f) {
            g.setColour(v.active ? kFrost : kDim);
            g.fillRect(barX + 3, y + 13, int(float(barW - 6) * v.freeze), rowH - 38);
        }
        // layers
        g.setFont(mono(20.0f));
        for (int l = 0; l < sora::kLayers; ++l) {
            const Rectangle<int> r(lx + l * lstep, y + 6, lw, rowH - 24);
            const int np = v.partials[size_t(l)];
            if (np > 0) {
                g.setColour((v.active ? kColour : kDim).withAlpha(0.35f));
                g.fillRect(r);
            }
            g.setColour(np > 0 ? on : kDim);
            g.drawRect(r, 2);
            g.drawText(String(kLayerNames[l]) + (np > 0 ? " " + String(np) : String(" -")), r.reduced(8, 0),
                       Justification::centredLeft);
        }
        const int mx = lx + lw / 2 + int(v.morph * float(lstep));
        g.setColour(v.frozen ? kAccent : kAccent.withAlpha(0.35f));
        g.fillRect(mx - 3, y + 2, 6, rowH - 16);
        // spectrum: 20 Hz .. 20 kHz, -84 .. 0 dBFS; peaks fall 1.5 dB per frame
        const int sy = y + 4, sh = rowH - 14;
        g.setColour(kDim.withAlpha(0.6f));
        g.drawHorizontalLine(sy + sh, float(sx), float(sx + sw));
        g.setColour(v.freeze > 0.5f ? kFrost : kColour);
        for (int k = 0; k < sora::kBands; ++k) {
            const float p = processor_.band(c, k);
            const float db = p > 1e-12f ? 10.0f * std::log10(p) : kFloorDb;
            float& d = disp_[c][k];
            d = std::max(db, std::max(kFloorDb, d - 1.5f));
            const int hgt = int(float(sh) * jlimit(0.0f, 1.0f, (d - kFloorDb) / -kFloorDb));
            if (hgt <= 0) continue;
            const int x0 = sx + k * sw / sora::kBands, x1 = sx + (k + 1) * sw / sora::kBands;
            g.fillRect(x0, sy + sh - hgt, std::max(1, x1 - x0 - 1), hgt);
        }
    }

    drawRoom(g, kFx + kFw - 140, rowY + 2 * rowH - 12, 100);
}

// The room seen from above, front up: the four outputs at the corners, every frozen partial a dot at
// its place on the ring (Room: spread by pitch and turning; without Room: on its own speaker), low
// pitches near the centre, high ones at the rim, brighter and bigger when louder.
void MainView::drawRoom(Graphics& g, int cx, int cy, int r) {
    static const Colour chanCol[4] = { Colour(0xffdfefff), Colour(0xff9fc8ff), Colour(0xffc3b4ff), Colour(0xff9fe8d8) };
    const bool room = processor_.roomOn();
    g.setColour(kDim.withAlpha(0.7f));
    g.drawEllipse(float(cx - r), float(cy - r), float(2 * r), float(2 * r), 2.0f);
    g.setColour(kDim.withAlpha(0.35f));
    const int rm = r / 2;
    g.drawEllipse(float(cx - rm), float(cy - rm), float(2 * rm), float(2 * rm), 1.0f);
    // the outputs, at the corners (FL front left .. RR rear right); patched ones bright
    static const float turnOf[4] = { 0.875f, 0.125f, 0.625f, 0.375f };
    g.setFont(mono(20.0f));
    for (int c = 0; c < 4; ++c) {
        const float a = turnOf[c] * MathConstants<float>::twoPi;
        const float sx = std::sin(a), sy = -std::cos(a);
        const bool on = processor_.outputOn(c);
        g.setColour(on ? (room ? kColour : kText) : kDim);
        const float px = float(cx) + sx * float(r), py = float(cy) + sy * float(r);
        g.fillRect(px - 5.0f, py - 5.0f, 10.0f, 10.0f);
        const int lx = cx + (sx > 0 ? r - 10 : -r - 30), ly = cy + (sy > 0 ? r - 12 : -r - 10);
        g.drawText(kChannelNames[c], lx, ly, 40, 22, sx > 0 ? Justification::right : Justification::left);
    }
    // the partials
    constexpr float kFloorDb = -84.0f;
    const int r0 = 18, r1 = r - 10;
    for (int c = 0; c < 4; ++c)
        for (int k = 0; k < sora::Spectral::kRoomSlots; ++k) {
            const float p = processor_.dotLevel(c, k);
            if (p <= 1e-9f) continue;
            const float amt = jlimit(0.0f, 1.0f, (10.0f * std::log10(p) - kFloorDb) / -kFloorDb);
            if (amt <= 0.0f) continue;
            const float a = processor_.dotTurn(c, k) * MathConstants<float>::twoPi;
            const float rr = float(r0) + float(r1 - r0) * (float(k) + 0.5f) / float(sora::Spectral::kRoomSlots);
            const float px = float(cx) + std::sin(a) * rr, py = float(cy) - std::cos(a) * rr;
            const float d = 3.0f + 7.0f * amt;
            g.setColour(chanCol[c].withAlpha(0.25f + 0.75f * amt));
            g.fillEllipse(px - d * 0.5f, py - d * 0.5f, d, d);
        }
}

// ---- about view ----

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(mono(30.0f));
    g.drawText("sora", kFx, kFy + 20, kFw, 40, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawMultiLineText(
        "quad live spectral freeze and morph\n\n"
        "freeze each channel, capture layers A-D, morph through them:\n"
        "a front sweeps across frequency, partials flow toward their partners\n"
        "Room spreads frozen partials around the outputs; frosts keep layers as WAVs\n\n"
        "FFT: pffft by Julien Pommier (BSD-style licence)\n"
        "ahabzutun/ssp-plugins - AGPL-3.0 - built on TheTechnobear's SSP framework",
        kFx, kFy + 100, kFw);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    about_ = std::make_shared<AboutView>(p);
    frosts_ = std::make_shared<FrostBrowser>(p, [this] { setView(V_MAIN); });
    addView(main_);  // in enum order
    addView(about_);
    addView(frosts_);

    leftBtn_.label("BYPASS");
    addAndMakeVisible(leftBtn_);
    rightBtn_.label("FROSTS");
    addAndMakeVisible(rightBtn_);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    const bool main = newView == V_MAIN;
    const bool frosts = newView == V_FROSTS;
    rightShiftBtn_.label(main ? "GRAB" : frosts ? "LOAD" : "");
    rightShiftBtn_.setVisible(main || frosts);
    leftShiftBtn_.label(main ? "ABOUT" : "BACK");
    leftShiftBtn_.setVisible(true);
    leftBtn_.setVisible(main);
    rightBtn_.setVisible(main);
    rightBtn_.toFront(false);
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    leftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    if (view_ == V_MAIN) processor_.requestCapture();
    else if (view_ == V_FROSTS) frosts_->loadSelected();
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    setView(view_ == V_MAIN ? V_ABOUT : V_MAIN);
}

void PluginEditor::onRightButton(bool v) {
    ssp::BaseEditor::onRightButton(v);
    if (!v && view_ == V_MAIN) setView(V_FROSTS);
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);
    if (!v && view_ == V_MAIN) processor_.toggleBypass();
}
