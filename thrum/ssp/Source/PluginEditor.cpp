#include "PluginEditor.h"

#include <cmath>
#include <cstring>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

constexpr int kPages = 10;
const char* kPageNames[kPages] = { "MAIN", "SPLIT", "BAND 1", "BAND 2", "BAND 3", "BAND 4",
                                   "GAIN",  "LIFT",  "RANGE",  "DETECT" };
const char* kLinkNames[4] = { "independent", "front/rear", "left/right", "all" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;

// band map: dB labels left of it, a header line above, the frequency axis below
constexpr int kMx0 = 66, kMx1 = 1112;      // x range of 20 Hz .. 20 kHz
constexpr int kRy = 76, kRh = 216;         // regions (bars hang from the top: 0..24 dB)
constexpr float kGrFull = 24.0f;
// transfer curve: a square the height of the regions
constexpr int kCx = 1162, kCy = kRy, kCs = kRh;
constexpr float kCurveLo = -60.0f;         // dB at the curve's left / bottom edge (0 dB at right / top)

const Colour kColour(0xffe0a050);  // keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff5a4a);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);
const Colour kGrid(0xff2a2e33);
const Colour kSelected(0xff1b1f24);

Font mono(float size) {
    return Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain));
}

String hz(float f) {
    return f < 1000.0f ? String(int(std::lround(f))) : String(f / 1000.0f, f < 10000.0f ? 1 : 0) + "k";
}

float value(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

float freqX(float f) {
    const float t = std::log(std::max(f, 20.0f) / 20.0f) / std::log(1000.0f);
    return float(kMx0) + std::min(t, 1.0f) * float(kMx1 - kMx0);
}

// the bars of one region: 4 slots, in screen x
struct Slots {
    float x[4];
    float w;
};
Slots slots(float x0, float x1) {
    const float w = x1 - x0;
    const float pad = std::min(10.0f, w * 0.08f), gap = std::clamp(w * 0.05f, 2.0f, 12.0f);
    Slots s{};
    s.w = std::max(2.0f, (w - 2.0f * pad - 3.0f * gap) / 4.0f);
    for (int l = 0; l < 4; ++l) s.x[l] = x0 + pad + float(l) * (s.w + gap);
    return s;
}

float curveX(float db) { return float(kCx) + (std::clamp(db, kCurveLo, 0.0f) - kCurveLo) / -kCurveLo * float(kCs); }
float curveY(float db) { return float(kCy + kCs) - (std::clamp(db, kCurveLo, 0.0f) - kCurveLo) / -kCurveLo * float(kCs); }

bool bandOff(PluginProcessor::PluginParams& pr, int k, int bands) {
    bool anySolo = false;
    for (int i = 0; i < bands; ++i) anySolo = anySolo || value(*pr.solo[size_t(i)]) > 0.5f;
    return value(*pr.byp[size_t(k)]) > 0.5f || (anySolo && value(*pr.solo[size_t(k)]) < 0.5f);
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // one page per row of four encoders; order must match kPageNames
    addParamPage(c(pr.input, 1.0f, 0.1f), c(pr.output, 1.0f, 0.1f), c(pr.mix, 0.05f, 0.01f), c(pr.link, 1.0f, 1.0f));
    addParamPage(c(pr.bands, 1.0f, 1.0f), c(pr.x1, 0.01f, 0.002f), c(pr.x2, 0.01f, 0.002f), c(pr.x3, 0.01f, 0.002f));
    for (size_t k = 0; k < 4; ++k)
        addParamPage(c(*pr.thr[k], 1.0f, 0.1f), c(*pr.ratio[k], 0.5f, 0.1f), c(*pr.atk[k], 0.02f, 0.005f),
                     c(*pr.rel[k], 0.02f, 0.005f));
    addParamPage(c(*pr.mk[0], 0.5f, 0.1f), c(*pr.mk[1], 0.5f, 0.1f), c(*pr.mk[2], 0.5f, 0.1f),
                 c(*pr.mk[3], 0.5f, 0.1f));
    addParamPage(c(*pr.lift[0], 1.0f, 0.1f), c(*pr.lift[1], 1.0f, 0.1f), c(*pr.lift[2], 1.0f, 0.1f),
                 c(*pr.lift[3], 1.0f, 0.1f));
    addParamPage(c(*pr.bandRange[0], 1.0f, 1.0f), c(*pr.bandRange[1], 1.0f, 1.0f), c(*pr.bandRange[2], 1.0f, 1.0f),
                 c(*pr.bandRange[3], 1.0f, 1.0f));
    // (the global Range parameter is still there for MIDI / saved patches, but not on a page:
    // the per-band ranges replace it; the engine uses the smaller of the two)
    addParamPage(c(pr.detect, 1.0f, 1.0f), c(pr.knee, 1.0f, 0.1f), c(pr.autoRel, 0.05f, 0.01f),
                 c(pr.linkAmt, 0.05f, 0.01f));

    auto b = [](RangedAudioParameter& param, Colour col) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, false);  // toggles
    };
    addButtonPage(b(*pr.byp[0], kDim.brighter(0.8f)), b(*pr.byp[1], kDim.brighter(0.8f)),
                  b(*pr.byp[2], kDim.brighter(0.8f)), b(*pr.byp[3], kDim.brighter(0.8f)), b(*pr.solo[0], kColour),
                  b(*pr.solo[1], kColour), b(*pr.solo[2], kColour), b(*pr.solo[3], kColour));
}

MainView::Map MainView::map() const {
    auto& pr = processor_.params_;
    Map m{};
    m.bands = std::clamp(processor_.activeBands(), 2, thrum::kMaxBands);
    const float xs[3] = { PluginProcessor::xoverHz(value(pr.x1)), PluginProcessor::xoverHz(value(pr.x2)),
                          PluginProcessor::xoverHz(value(pr.x3)) };
    m.edge[0] = float(kMx0);
    for (int k = 1; k < m.bands; ++k) m.edge[k] = std::max(freqX(xs[k - 1]), m.edge[k - 1] + 8.0f);
    m.edge[m.bands] = float(kMx1);
    return m;
}

int MainView::selectedBand(int bands) const {
    return std::clamp(lastBand_, 0, bands - 1);
}

bool MainView::overlayActive() const {
    return Time::getMillisecondCounterHiRes() - lastOverlay_ < 500.0;
}

void MainView::takeMeters() {
    meters_ = processor_.uiMeters();
}

// Every frame the host asks for (~17 a second), after the editor image is in the host's buffer
// (painted or the gate's copy, which never holds bars or dot): the GR bars and the curve's dot
// written straight into it. JUCE's ARGB image on the SSP is B G R A in memory.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    // not running: leave the software image alone (it says "not running" across the map)
    if (!buffer || width != 1600 || height != 480 || processor_.cpuMeter().idle()) return;
    const double now = Time::getMillisecondCounterHiRes();
    const float dt = lastOverlay_ > 0.0 ? float(std::min(now - lastOverlay_, 200.0)) : 0.0f;
    lastOverlay_ = now;
    takeMeters();
    auto& pr = processor_.params_;
    const Map m = map();
    auto fill = [&](float xf, float yf, float wf, float hf, Colour c) {
        const int x = int(xf + 0.5f), y = int(yf + 0.5f), w = int(wf + 0.5f), h = int(hf + 0.5f);
        const uint8_t px[4] = { c.getBlue(), c.getGreen(), c.getRed(), 255 };
        for (int row = std::max(y, 0); row < std::min(y + h, height); ++row) {
            uint8_t* p = buffer + (size_t(row) * size_t(width) + size_t(std::max(x, 0))) * 4;
            for (int i = std::max(x, 0); i < std::min(x + w, width); ++i, p += 4) std::memcpy(p, px, 4);
        }
    };
    // bars: rise at once, fall with a short release (~60 ms), so they move without flicker
    const float fall = std::exp(-dt / 60.0f);
    for (int k = 0; k < m.bands; ++k) {
        const bool off = bandOff(pr, k, m.bands);
        const Slots s = slots(m.edge[k], m.edge[k + 1]);
        for (int l = 0; l < 4; ++l) {
            float& v = shown_[k][l];
            v = std::max(meters_.grDb[k][l], v * fall);
            const float h = std::min(v / kGrFull, 1.0f) * float(kRh - 4);
            if (h >= 1.0f) fill(s.x[l], float(kRy + 2), s.w, h, off ? kDim : kColour);
        }
    }
    // the curve's dot: the band's level now, and where the compressor puts it
    const int band = selectedBand(m.bands);
    const float level = meters_.levelDb[band];
    if (level > kCurveLo) {
        float gr = 0.0f;
        for (int l = 0; l < 4; ++l) gr = std::max(gr, shown_[band][l]);
        const float out = level - gr + meters_.liftDb[band] + value(*pr.mk[size_t(band)]);
        fill(curveX(level) - 5.0f, curveY(out) - 5.0f, 11.0f, 11.0f, kAccent);
    }
    sspkit::frameStats().overlays.fetch_add(1, std::memory_order_relaxed);
}

void MainView::drawMap(Graphics& g, const Map& m, bool live) {
    auto& pr = processor_.params_;
    const int sel = selectedBand(m.bands);

    // dB scale and grid (reduction grows downward)
    g.setFont(mono(16.0f));
    for (int db = 0; db <= 24; db += 6) {
        const float y = float(kRy + 2) + float(db) / kGrFull * float(kRh - 4);
        g.setColour(kDim);
        g.drawText(db == 0 ? String("0") : "-" + String(db), kFx, int(y) - 9, kMx0 - kFx - 8, 18,
                   Justification::right);
        if (db > 0) {
            g.setColour(kGrid);
            g.drawHorizontalLine(int(y), float(kMx0), float(kMx1));
        }
    }

    for (int k = 0; k < m.bands; ++k) {
        const float x0 = m.edge[k], x1 = m.edge[k + 1];
        const bool off = bandOff(pr, k, m.bands);
        if (k == sel) {
            g.setColour(kSelected);
            g.fillRect(x0, float(kRy), x1 - x0, float(kRh));
        }
        // header: band number, its reduction now
        float worst = 0.0f;
        for (int l = 0; l < 4; ++l) worst = std::max(worst, live ? shown_[k][l] : meters_.grDb[k][l]);
        const int w = int(x1 - x0) - 8;
        g.setFont(mono(22.0f));
        g.setColour(off ? kDim : k == sel ? kColour : kText);
        g.drawText(String(k + 1), int(x0) + 6, kFy + 6, w, 26, Justification::left);
        g.setFont(mono(18.0f));
        const bool byp = value(*pr.byp[size_t(k)]) > 0.5f;
        const float lift = meters_.liftDb[k];
        const String status = byp                ? String("BYP")
                            : off                ? String("MUTE")
                            : worst >= 0.05f     ? "-" + String(worst, 1)
                            : lift >= 0.05f      ? "+" + String(lift, 1)
                                                 : String();
        g.setColour(off ? kDim : kText);
        g.drawText(status, int(x0) + 4, kFy + 8, w, 24, Justification::right);
        // bars before overlay() takes over, and when the screen isn't updated per frame
        if (!live) {
            const Slots s = slots(x0, x1);
            g.setColour(off ? kDim : kColour);
            for (int l = 0; l < 4; ++l) {
                const float h = std::min(meters_.grDb[k][l] / kGrFull, 1.0f) * float(kRh - 4);
                if (h >= 1.0f) g.fillRect(s.x[l], float(kRy + 2), s.w, h);
            }
        }
    }

    // crossover lines with their frequency
    g.setFont(mono(16.0f));
    for (int k = 1; k < m.bands; ++k) {
        g.setColour(kColour.withAlpha(0.6f));
        g.drawVerticalLine(int(m.edge[k]), float(kFy + 2), float(kRy + kRh));
    }
    g.setColour(kDim);
    g.drawRect(float(kMx0), float(kRy), float(kMx1 - kMx0), float(kRh), 1.0f);

    // frequency axis
    static const float ticks[] = { 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000 };
    for (float f : ticks) {
        const float x = freqX(f);
        bool covered = false;  // a crossover's own label sits there
        for (int k = 1; k < m.bands; ++k) covered = covered || std::fabs(x - m.edge[k]) < 52.0f;
        g.setColour(kDim);
        if (covered) {
            g.drawVerticalLine(int(x), float(kRy + kRh), float(kRy + kRh + 6));
            continue;
        }
        g.drawVerticalLine(int(x), float(kRy + kRh), float(kRy + kRh + 6));
        g.drawText(hz(f), int(x) - 30, kRy + kRh + 6, 60, 20, Justification::centred);
    }
    // crossover values on the axis, in the band colour
    const float xs[3] = { PluginProcessor::xoverHz(value(pr.x1)), PluginProcessor::xoverHz(value(pr.x2)),
                          PluginProcessor::xoverHz(value(pr.x3)) };
    g.setFont(mono(18.0f));
    for (int k = 1; k < m.bands; ++k) {
        g.setColour(Colours::black);
        g.fillRect(m.edge[k] - 34.0f, float(kRy + kRh + 6), 68.0f, 22.0f);
        g.setColour(kColour);
        g.drawText(hz(xs[k - 1]), int(m.edge[k]) - 34, kRy + kRh + 6, 68, 22, Justification::centred);
    }
}

void MainView::drawCurve(Graphics& g, int band, bool live) {
    auto& pr = processor_.params_;
    const size_t b = size_t(band);
    const float thr = value(*pr.thr[b]), ratioV = value(*pr.ratio[b]), mk = value(*pr.mk[b]);
    const float ratio = ratioV >= 20.95f ? 1000.0f : ratioV;
    const float knee = value(pr.knee), range = std::min(value(pr.range), value(*pr.bandRange[b]));
    const float lift = value(*pr.lift[b]);

    // title
    g.setFont(mono(22.0f));
    g.setColour(kColour);
    g.drawText("BAND " + String(band + 1), kCx, kFy + 6, kCs, 26, Justification::left);

    // frame, grid every 12 dB, the 1:1 line
    g.setColour(kGrid);
    for (int db = -48; db < 0; db += 12) {
        g.drawVerticalLine(int(curveX(float(db))), float(kCy), float(kCy + kCs));
        g.drawHorizontalLine(int(curveY(float(db))), float(kCx), float(kCx + kCs));
    }
    g.setColour(kDim);
    g.drawLine(curveX(kCurveLo), curveY(kCurveLo), curveX(0.0f), curveY(0.0f), 1.0f);
    g.drawRect(float(kCx), float(kCy), float(kCs), float(kCs), 1.0f);
    // threshold
    g.setColour(kColour.withAlpha(0.5f));
    g.drawVerticalLine(int(curveX(thr)), float(kCy), float(kCy + kCs));

    // the curve: output = input - reduction + makeup (input gain is part of the level)
    Path p;
    for (float in = kCurveLo; in <= 0.01f; in += 0.5f) {
        float gr = thrum::Compressor::gainReduction(in - thr, ratio, knee, range);
        if (lift > 0.0f) gr -= thrum::Compressor::gainReduction(thr - in, ratio, knee, lift);
        const float out = in - gr + mk;
        const float x = curveX(in), y = curveY(out);
        if (in == kCurveLo) p.startNewSubPath(x, y);
        else p.lineTo(x, y);
    }
    g.setColour(bandOff(pr, band, std::max(2, processor_.activeBands())) ? kDim : kColour);
    g.strokePath(p, PathStrokeType(2.5f));

    // axis labels
    g.setFont(mono(16.0f));
    g.setColour(kDim);
    g.drawText(String(int(kCurveLo)), kCx - 2, kCy + kCs + 6, 60, 20, Justification::left);
    g.drawText("0 in", kCx + kCs - 60, kCy + kCs + 6, 60, 20, Justification::right);

    // the band's settings, right of the curve
    const int tx = kCx + kCs + 14, tw = kFx + kFw - tx;
    g.setFont(mono(17.0f));
    const float autoRel = value(pr.autoRel);
    const String lines[] = { "thr " + String(thr, 1),
                             "ratio " + (ratio >= 100.0f ? String("inf") : String(ratio, 1)),
                             "atk " + pr.atk[b]->getCurrentValueAsText(),
                             "rel " + pr.rel[b]->getCurrentValueAsText() + (autoRel >= 0.005f ? " A" : ""),
                             "mk " + String(mk, 1),
                             "lift " + (lift >= 0.05f ? "+" + String(lift, 1) : String("off")),
                             "range " + String(int(std::lround(range))),
                             "knee " + String(knee, 1) };
    for (int i = 0; i < 8; ++i) {
        g.setColour(kText.withAlpha(0.85f));
        g.drawText(lines[i], tx, kCy - 2 + i * 23, tw, 22, Justification::left);
    }
    // the level now (the dot shows it too; this is the software rate)
    const float level = meters_.levelDb[band];
    g.setColour(kAccent);
    const String what = processor_.keyActive() ? "key " : "in ";
    g.drawText(level > kCurveLo ? what + String(level, 1) : what + "-", tx, kCy + 8 * 23 + 4, tw, 24,
               Justification::left);
    if (!live && level > kCurveLo) {  // overlay() draws the dot when it runs
        float gr = 0.0f;
        for (int l = 0; l < 4; ++l) gr = std::max(gr, meters_.grDb[band][l]);
        g.fillRect(curveX(level) - 5.0f, curveY(level - gr + meters_.liftDb[band] + mk) - 5.0f, 11.0f, 11.0f);
    }
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    auto& pr = processor_.params_;
    const bool live = overlayActive();
    if (!live) takeMeters();  // otherwise overlay() keeps them fresh every frame
    const Map m = map();
    const int page = std::min(int(paramPage_), kPages - 1);
    if (page >= 2 && page <= 5) lastBand_ = page - 2;  // a BAND page selects the curve's band

    drawMap(g, m, live);
    drawCurve(g, selectedBand(m.bands), live);

    // status line
    const int sy = kFy + kFh - 32;
    g.setFont(mono(24.0f));
    g.setColour(kText);
    g.drawText(String(kPageNames[page]) + "  " + String(page + 1) + "/" + String(kPages), kFx, sy, 300, 28,
               Justification::left);
    g.setFont(mono(20.0f));
    g.setColour(kDim.brighter(0.6f));
    const int link = std::clamp(int(value(pr.link) + 0.5f), 0, 3);
    const float amt = value(pr.linkAmt);
    String info = processor_.keyActive() ? String("KEY in   ") : String();
    info << "link " << kLinkNames[link];
    if (link > 0 && amt < 0.995f) info << " " << int(std::lround(amt * 100.0f)) << "%";
    info << "   " << (value(pr.detect) > 0.5f ? "rms" : "peak") << "   mix " << int(std::lround(value(pr.mix) * 100.0f))
         << "%";
    const float autoRel = value(pr.autoRel);
    if (autoRel >= 0.005f) info << "   auto rel " << int(std::lround(autoRel * 100.0f)) << "%";
    g.drawText(info, kFx + 320, sy + 2, 760, 26, Justification::left);
    if (value(pr.bypass) > 0.5f) {
        g.setFont(mono(24.0f));
        g.setColour(kAccent);
        g.drawText("BYPASSED", kFx + kFw - 300, sy, 300, 28, Justification::right);
    }

    // the SSP only runs modules that are patched: say so instead of looking broken
    if (processor_.cpuMeter().idle()) {
        g.setColour(Colours::black.withAlpha(0.75f));
        g.fillRect(kMx0 + 1, kRy + 70, kMx1 - kMx0 - 2, 60);
        g.setColour(kAccent);
        g.setFont(mono(30.0f));
        g.drawText("not running - patch Out FL / FR / RL / RR", kMx0, kRy + 80, kMx1 - kMx0, 40,
                   Justification::centred);
    }
}

// ---- about view ----

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(mono(30.0f));
    g.drawText("thrum", kFx, kFy + 20, kFw, 40, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawMultiLineText(
        "quad multiband compressor: 2-4 bands over FL FR RL RR\n\n"
        "inputs : In FL/FR/RL/RR, Thresh CV (+-5 V = +-24 dB), Mix CV (+5 V = +100 %),\n"
        "         Key (sidechain: each band listens to the key's same band, all four channels alike)\n"
        "outputs: Out FL/FR/RL/RR, GR 1-4 (0..+5 V = 0..24 dB reduction)\n"
        "left arrow: bypass   left shift: about / back   both shifts: MIDI learn\n\n"
        "ahabzutun/ssp-plugins - AGPL-3.0\nbuilt on TheTechnobear's SSP framework",
        kFx, kFy + 90, kFw);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    about_ = std::make_shared<AboutView>(p);
    addView(main_);
    addView(about_);

    addAndMakeVisible(leftBtn_);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::paintOverChildren(Graphics& g) {
    drawCpuMeter(g, processor_.cpuMeter());
}

void PluginEditor::updateLeftLabel() {
    const bool on = value(processor_.params_.bypass) > 0.5f;
    leftBtn_.label(on ? "BYPASSED" : "BYPASS");
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    const bool main = newView == V_MAIN;
    leftShiftBtn_.label(main ? "ABOUT" : "BACK");
    leftShiftBtn_.setVisible(true);
    rightShiftBtn_.label("");
    rightShiftBtn_.setVisible(false);
    leftBtn_.setVisible(main);
    updateLeftLabel();
    leftShiftBtn_.toFront(false);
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

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);  // button highlight only
    if (!shiftAct(lsAt_, rsAt_, v)) return;  // act on a lone release
    setView(view_ == V_MAIN ? V_ABOUT : V_MAIN);
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);
    shiftAct(rsAt_, lsAt_, v);  // only tracked, for the both-shifts combination (no browser in Thrum)
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);
    if (v || view_ != V_MAIN) return;
    auto& p = processor_.params_.bypass;
    p.beginChangeGesture();
    p.setValueNotifyingHost(p.getValue() > 0.5f ? 0.0f : 1.0f);
    p.endChangeGesture();
    updateLeftLabel();
}
