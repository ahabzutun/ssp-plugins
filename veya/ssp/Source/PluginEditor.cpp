#include "PluginEditor.h"

#include <map>

#include <cmath>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "MAIN", "TUNING", "CURVE", "BEND", "ATTACK", "SHAPE", "TONE", "MOD 1", "MOD 2" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;
// the curve square, the spectrum, the lanes column
constexpr int kCx = kFx, kCy = kFy + 2, kCs = 328;
constexpr int kSx = kFx + kCs + 22, kSy = kFy + 44, kSw = 770, kSh = kFh - 48;
constexpr int kLx = kSx + kSw + 20, kLw = kFx + kFw - kLx;

const Colour kColour(0xffb48cff);  // keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffffc857);
const Colour kCut(0xffff6b6b);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);

// Fonts are kept per size: built fresh for every text, the typeface lookup by name was ~5 % of the
// screen's time on the SSP (UiProfiler, Dec 2026)
Font mono(float size) {
    thread_local std::map<float, Font> fonts;
    auto it = fonts.find(size);
    if (it == fonts.end())
        it = fonts.emplace(size, Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain))).first;
    return it->second;
}

String hzText(float hz) {
    return hz < 1000.0f ? String(int(std::lround(hz))) + " Hz" : String(hz / 1000.0f, hz < 10000.0f ? 2 : 1) + " kHz";
}

// 0..1 across 20 Hz .. 20 kHz (log)
float pos(float hz) { return std::log2(jlimit(1.0f, 40000.0f, hz) / 20.0f) / 9.965784f; }

// the tuning's notes between lo and hi Hz (at most max of them; none when there would be more)
int notes(const veya::Tuning& t, float lo, float hi, float* out, int max) {
    if (t.count <= 0 || t.period <= 0.0f) return 0;
    int n = 0;
    const float c0 = 1200.0f * std::log2(lo / t.rootHz), c1 = 1200.0f * std::log2(hi / t.rootHz);
    for (float base = std::floor(c0 / t.period) * t.period; base <= c1; base += t.period)
        for (int d = 0; d < t.count; ++d) {
            const float c = base + t.degrees[d];
            if (c < c0 || c > c1) continue;
            if (n == max) return 0;
            out[n++] = t.rootHz * std::exp2(c / 1200.0f);
        }
    return n;
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // pages in the order of the enum
    addParamPage(c(pr.attraction, 5.0f, 1.0f), c(pr.warp, 5.0f, 1.0f), c(pr.edge, 5.0f, 1.0f), c(pr.mix, 0.05f, 0.01f));
    addParamPage(c(pr.root, 1.0f, 1.0f), c(pr.scale, 1.0f, 1.0f), c(pr.source, 1.0f, 1.0f), c(pr.glide, 5.0f, 1.0f));
    for (int i = 0; i < veya::kMaxPoints; ++i)  // In / Out move in 1/48 octave (fine: 1/240)
        addParamPage(c(pr.point, 1.0f, 1.0f), c(*pr.in[size_t(i)], 0.0021f, 0.00042f),
                     c(*pr.out[size_t(i)], 0.0021f, 0.00042f), c(*pr.size[size_t(i)], 5.0f, 1.0f));
    addParamPage(c(pr.shift, 1.0f, 0.1f), c(pr.bend, 5.0f, 1.0f), c(pr.pivot, 0.0084f, 0.0021f),
                 c(pr.smooth, 5.0f, 1.0f));
    addParamPage(c(pr.sensitivity, 5.0f, 1.0f), c(pr.hold, 1.0f, 0.5f), c(pr.fade, 5.0f, 1.0f),
                 c(pr.speed, 1.0f, 1.0f));
    addParamPage(c(pr.purity, 5.0f, 1.0f), c(pr.output, 1.0f, 0.5f), nullptr, nullptr);
    addParamPage(c(pr.focus, 5.0f, 1.0f), c(pr.ring, 0.05f, 0.01f), nullptr, nullptr);
    addParamPage(c(pr.modRate, 2.0f, 0.5f), c(pr.modShape, 1.0f, 1.0f), c(pr.modTarget, 1.0f, 1.0f),
                 c(pr.modAmount, 5.0f, 1.0f));
    addParamPage(c(pr.folAmount, 5.0f, 1.0f), c(pr.folTarget, 1.0f, 1.0f), c(pr.life, 5.0f, 1.0f),
                 c(pr.folTime, 2.0f, 0.5f));

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.addPoint, kAccent, true), b(pr.delPoint, kAccent, true), b(pr.curves, kAccent, true),
                  b(*pr.ch[0], kColour, false), b(*pr.ch[1], kColour, false), b(*pr.ch[2], kColour, false),
                  b(*pr.ch[3], kColour, false), nullptr);
}

int MainView::visiblePage() const {
    if (paramPage_ < P_CURVE) return int(paramPage_);
    if (paramPage_ < P_BEND) return 2;
    return 3 + int(paramPage_) - P_BEND;
}

void MainView::goToVisible(int vis) {
    vis = jlimit(0, kVisible - 1, vis);
    if (vis < 2)
        goToPage(unsigned(vis));
    else if (vis == 2)
        goToPage(unsigned(P_CURVE + std::max(0, processor_.selectedPoint())));
    else
        goToPage(unsigned(P_BEND + vis - 3));
}

// SingleViewEditor::chgParamPage moves one page at a time; the curve pages need a jump
void MainView::goToPage(unsigned page) {
    if (page >= controlPages_.size() || page == paramPage_) return;
    for (auto& c : controlPages_[paramPage_].control_)
        if (c) {
            c->setVisible(false);
            c->active(false);
        }
    paramPage_ = page;
    for (auto& c : controlPages_[paramPage_].control_)
        if (c) {
            c->setVisible(true);
            c->active(true);
        }
}

void MainView::eventUp(bool v) {
    ssp::SingleViewEditor::eventUp(v);
    if (!v) goToVisible(visiblePage() - 1);
}

void MainView::eventDown(bool v) {
    ssp::SingleViewEditor::eventDown(v);
    if (!v) goToVisible(visiblePage() + 1);
}

void MainView::drawView(Graphics& g) {
    // on a curve page, follow the Point selector
    if (visiblePage() == 2) goToVisible(2);
    ssp::LineParamEditor::drawView(g);

    const auto w = processor_.warpSettings();
    const auto t = processor_.tuning();
    drawCurve(g, w, t);
    if (!overlay_.active()) {  // otherwise overlay() draws them on every frame
        drawSpectrum(g, t);
        drawLanes(g);
    }

    // the SSP only runs modules that are patched: say so instead of looking broken
    const uint32_t blocks = processor_.audioBlocks();
    const double now = Time::getMillisecondCounterHiRes();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = now;
    }
    if (now - lastBlocksChange_ > 500.0) {
        g.setColour(kAccent);
        g.setFont(mono(30.0f));
        g.drawText("not running - patch an input and its output", kSx, kSy + kSh / 2 - 20, kSw, 40,
                   Justification::centred);
    }
}

// Every frame the host asks for, after the gate's image (the last paint, which leaves these two
// blocks empty while the overlay runs) is in its buffer: the spectrum block and the lanes, drawn
// into it. They are cheap to draw; the curve and the parameter row are what made the full paint slow.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    const auto t = processor_.tuning();
    // the still parts are drawn once and kept until the next paint, or until the tuning (the note
    // lines) or which lanes are patched changes (FramePatch::drawCached)
    double tk = double(t.rootHz) + 0.37 * double(t.period) + 1000.0 * double(t.count);
    for (int d = 0; d < t.count; ++d) tk += double(t.degrees[d]) * double(d + 3) * 0.001;
    tk += double(titleText().hashCode64() & 0xffffffffffffLL) * 1e-3;  // the title line is in the still part
    int lanes = 0;
    for (int l = 0; l < veya::kLanes; ++l) lanes |= processor_.laneActive(l) ? 1 << l : 0;
    spectrumPatch_.drawCached(buffer, width, height, { kSx, kFy, kSw, kSy + kSh - kFy }, tk,
                              [&](Graphics& g) { drawSpectrumStill(g, t); },
                              [&](Graphics& g) { drawSpectrumMoving(g, t); });
    lanesPatch_.drawCached(buffer, width, height, { kLx, kFy, kLw, kFh }, double(lanes),
                           [&](Graphics& g) { drawLanesStill(g); }, [&](Graphics& g) { drawLanesMoving(g); });
}

// the curve: input across, output up, both 20 Hz .. 20 kHz (log)
void MainView::drawCurve(Graphics& g, const veya::WarpSettings& w, const veya::Tuning& t) {
    const float x0 = float(kCx), y0 = float(kCy), S = float(kCs);
    auto X = [&](float hz) { return x0 + S * pos(hz); };
    auto Y = [&](float hz) { return y0 + S * (1.0f - pos(hz)); };
    g.setColour(kDim.withAlpha(0.15f));
    g.fillRect(x0, y0, S, S);
    // the tuning's notes across the output axis, then a grid at 100 Hz, 1 kHz, 10 kHz
    float nt[160];
    const int nn = notes(t, 20.0f, 20000.0f, nt, 160);
    g.setColour(kColour.withAlpha(0.10f));
    for (int i = 0; i < nn; ++i) g.drawHorizontalLine(int(Y(nt[i])), x0, x0 + S);
    g.setColour(kDim.withAlpha(0.6f));
    for (float hz : { 100.0f, 1000.0f, 10000.0f }) {
        g.drawVerticalLine(int(X(hz)), y0, y0 + S);
        g.drawHorizontalLine(int(Y(hz)), x0, x0 + S);
    }
    g.drawRect(x0, y0, S, S, 1.0f);
    // the straight line, faint
    g.drawLine(x0, y0 + S, x0 + S, y0, 1.0f);

    constexpr int kSteps = 140;
    auto path = [&](bool whole) {
        Path p;
        for (int i = 0; i <= kSteps; ++i) {
            const float hz = 20.0f * std::pow(1000.0f, float(i) / float(kSteps));
            const float out = whole ? veya::warpHz(w, hz) : veya::curveHz(w, hz);
            const float px = X(hz), py = jlimit(y0 - 6.0f, y0 + S + 6.0f, Y(out));
            if (i == 0)
                p.startNewSubPath(px, py);
            else
                p.lineTo(px, py);
        }
        return p;
    };
    // the curve as drawn by the points (dim) when Warp, Bend or Shift change what plays
    const bool more = w.warp < 0.999f || std::fabs(w.bend) > 0.001f || std::fabs(w.shift) > 0.01f;
    if (more && w.count > 0) {
        g.setColour(kColour.withAlpha(0.35f));
        g.strokePath(path(false), PathStrokeType(1.5f));
    }
    g.saveState();
    g.reduceClipRegion(int(x0), int(y0), int(S), int(S));
    g.setColour(kColour);
    g.strokePath(path(true), PathStrokeType(3.0f));
    g.restoreState();

    // the points: a ring per Size (boost / cut), the selected one filled
    const int sel = processor_.selectedPoint();
    for (int i = 0; i < w.count; ++i) {
        const auto& p = w.points[i];
        const float px = X(p.inHz), py = Y(p.outHz);
        if (std::fabs(p.size) > 0.005f) {
            const float r = 8.0f + 18.0f * std::fabs(p.size);
            g.setColour((p.size > 0 ? kAccent : kCut).withAlpha(0.8f));
            g.drawEllipse(px - r, py - r, 2 * r, 2 * r, 2.0f);
        }
        g.setColour(i == sel ? kAccent : kText);
        if (i == sel)
            g.fillEllipse(px - 7, py - 7, 14, 14);
        else
            g.drawEllipse(px - 6, py - 6, 12, 12, 2.0f);
    }
    // what the selected point does, or how to add one
    g.setFont(mono(20.0f));
    if (sel >= 0) {
        const auto& p = w.points[sel];
        g.setColour(kAccent);
        g.drawText(String(sel + 1) + "  " + hzText(p.inHz) + " > " + hzText(p.outHz) +
                       (std::fabs(p.size) > 0.005f ? "  " + String(int(std::lround(p.size * 100))) + "%" : String()),
                   int(x0) + 8, int(y0) + 6, int(S) - 16, 24, Justification::left);
    } else {
        g.setColour(kDim.brighter(0.6f));
        g.drawText("no points: ADD or CURVES", int(x0) + 8, int(y0) + 6, int(S) - 16, 24, Justification::left);
    }
    const int preset = processor_.lastPreset();
    if (preset >= 0) {
        g.setColour(kDim.brighter(0.6f));
        g.drawText(PluginProcessor::presetName(preset), int(x0) + 8, int(y0 + S) - 30, int(S) - 16, 24,
                   Justification::right);
    }
}

// the selected lane's spectrum: input as an outline, output as bars; the tuning's notes as lines;
// moved peaks as ticks from where they were to where they went
void MainView::drawSpectrum(Graphics& g, const veya::Tuning& t) {
    drawSpectrumStill(g, t);
    drawSpectrumMoving(g, t);
}

// the title line above the panel: page, tuning, delay, chord (in the cached still part: overlay()'s
// key holds titleText(), so it is drawn again only when it changes)
String MainView::titleText() const {
    const int page = visiblePage();
    return String(kPageNames[page]) + " " + String(page + 1) + "/" + String(kVisible) + "|" +
           processor_.tuningName().toUpperCase() + "|delay " + String(processor_.latencyMs(), 1) + " ms|" +
           processor_.chordText();
}

void MainView::drawTitle(Graphics& g) {
    const StringArray f = StringArray::fromTokens(titleText(), "|", "");
    g.setFont(mono(26.0f));
    g.setColour(kText);
    g.drawText(f[0], kSx, kFy, 260, 34, Justification::left);
    g.setFont(mono(30.0f));
    g.drawText(f[1], kSx + 250, kFy, 330, 34, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.8f));
    g.drawText(f[2], kSx + kSw - 200, kFy + 4, 200, 30, Justification::right);
    if (f[3].isNotEmpty()) {
        g.setColour(kAccent);
        g.drawText(f[3], kSx + 590, kFy + 4, kSw - 800, 30, Justification::left);
    }
}

// what doesn't move: the title line, the panel, the tuning's notes, the grid
void MainView::drawSpectrumStill(Graphics& g, const veya::Tuning& t) {
    drawTitle(g);
    const float x0 = float(kSx), y0 = float(kSy), W = float(kSw), H = float(kSh);
    g.setColour(kDim.withAlpha(0.12f));
    g.fillRect(x0, y0, W, H);
    float nt[200];
    const int nn = notes(t, 20.0f, 20000.0f, nt, 200);
    g.setColour(kColour.withAlpha(0.12f));
    for (int i = 0; i < nn; ++i) g.drawVerticalLine(int(x0 + W * pos(nt[i])), y0, y0 + H);
    g.setColour(kDim.withAlpha(0.6f));
    for (float hz : { 100.0f, 1000.0f, 10000.0f }) g.drawVerticalLine(int(x0 + W * pos(hz)), y0, y0 + H);
}

// the title line above the panel, the bars, the input outline, the moved peaks
void MainView::drawSpectrumMoving(Graphics& g, const veya::Tuning&) {
    const float x0 = float(kSx), y0 = float(kSy), W = float(kSw), H = float(kSh);
    const int l = processor_.viewLane();
    const auto& lane = processor_.lane(l);
    if (!processor_.laneActive(l)) return;
    constexpr int B = veya::Lane::kViewBands;
    // magnitude -> 0..1 over 72 dB below roughly full scale (a full-scale sine is about 512 here)
    auto level = [](float m) { return jlimit(0.0f, 1.0f, (20.0f * std::log10(m / 512.0f + 1e-9f) + 72.0f) / 72.0f); };
    const float bw = W / float(B);
    Path in;
    RectangleList<float> bars;  // filled in one call (one edge table instead of 160)
    bars.ensureStorageAllocated(B);
    for (int b = 0; b < B; ++b) {
        // fall slowly so hits stay visible between frames
        shownIn_[b] = std::max(level(lane.viewIn(b)), shownIn_[b] - 0.06f);
        shownOut_[b] = std::max(level(lane.viewOut(b)), shownOut_[b] - 0.06f);
        const float h = H * shownOut_[b];
        if (h > 0.0f) bars.addWithoutMerging({ x0 + float(b) * bw, y0 + H - h, std::max(1.0f, bw - 1.0f), h });
        const float py = y0 + H - H * shownIn_[b];
        if (b == 0)
            in.startNewSubPath(x0, py);
        else
            in.lineTo(x0 + float(b) * bw + 0.5f * bw, py);
    }
    g.setColour(kColour.withAlpha(0.75f));
    g.fillRectList(bars);
    g.setColour(kText.withAlpha(0.7f));
    g.strokePath(in, PathStrokeType(1.5f));
    // moved peaks: a tick along the top, dot where they went
    const int nt2 = std::min(lane.viewTicks(), veya::Lane::kMaxTicks);
    const float binHz = lane.binHz();
    g.setColour(kAccent);
    for (int i = 0; i < nt2; ++i) {
        const float a = x0 + W * pos(float(lane.tickFrom(i)) * binHz), b = x0 + W * pos(float(lane.tickTo(i)) * binHz);
        const float y = y0 + 10.0f + float(i % 4) * 6.0f;
        g.drawLine(a, y, b, y, 1.5f);
        g.fillEllipse(b - 3, y - 3, 6, 6);
    }
    g.setFont(mono(18.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawText("lane " + String(l + 1), int(x0) + 6, int(y0 + H) - 24, 100, 22, Justification::left);
}

// the four lanes: level, gate light, peaks found / pulled
void MainView::drawLanes(Graphics& g) {
    drawLanesStill(g);
    drawLanesMoving(g);
}

// what doesn't move: each lane's box, number and gate ring, and what an unused lane says
void MainView::drawLanesStill(Graphics& g) {
    const int rowH = kFh / veya::kLanes;
    for (int l = 0; l < veya::kLanes; ++l) {
        const int x = kLx, y = kFy + l * rowH, w = kLw, h = rowH - 8;
        const bool on = processor_.laneActive(l);
        g.setColour(on ? kColour.withAlpha(0.2f) : kDim.withAlpha(0.15f));
        g.fillRect(x, y, w, h);
        g.setColour(on ? kText : kDim);
        g.setFont(mono(26.0f));
        g.drawText(String(l + 1), x + 8, y + 6, 30, 30, Justification::left);
        g.setColour(on ? kDim : kDim.withAlpha(0.4f));
        g.drawEllipse(float(x + w - 34), float(y + 8), 24.0f, 24.0f, 2.0f);
        if (!on) {
            g.setFont(mono(19.0f));
            g.drawText(processor_.params_.ch[size_t(l)]->getValue() > 0.5f ? "patch In " + String(l + 1) : "off",
                       x + 44, y + 8, w - 90, 24, Justification::left);
        }
    }
}

// the level bar, the gate light, the peak counts (and the shown levels fall, on every frame)
void MainView::drawLanesMoving(Graphics& g) {
    const int rowH = kFh / veya::kLanes;
    for (int l = 0; l < veya::kLanes; ++l) {
        const int x = kLx, y = kFy + l * rowH, w = kLw, h = rowH - 8;
        const bool on = processor_.laneActive(l);
        const float lv = processor_.laneLevel(l);
        shownLevel_[l] = std::max(lv, shownLevel_[l] * 0.7f);
        const float frac = jlimit(0.0f, 1.0f, (Decibels::gainToDecibels(shownLevel_[l], -60.0f) + 60.0f) / 60.0f);
        // gate light: flashes on each hit, dims as the gate fades
        const float gate = processor_.laneGate(l);
        shownGate_[l] = std::max(gate, shownGate_[l] * 0.5f);
        if (on && shownGate_[l] > 0.02f) {
            g.setColour(kAccent.withAlpha(jlimit(0.0f, 1.0f, shownGate_[l])));
            g.fillEllipse(float(x + w - 32), float(y + 10), 20.0f, 20.0f);
        }
        g.setFont(mono(19.0f));
        if (on) {
            g.setColour(kColour);
            g.fillRect(x + 8, y + h - 14, int(float(w - 16) * frac), 8);
            g.setColour(kText);
            g.drawText("peaks " + String(processor_.lanePeaks(l)), x + 44, y + 8, 120, 24, Justification::left);
            g.setColour(kAccent);
            g.drawText("moved " + String(processor_.lanePulled(l)), x + 44, y + 32, 120, 24, Justification::left);
        }
    }
}

// ---- tuning files ----

namespace {
sspkit::ListBrowser::Style browserStyle() {
    sspkit::ListBrowser::Style s;
    s.accent = kColour;
    s.grey = kDim.brighter(0.6f);
    s.titleW = 220;
    s.pathX = 160, s.pathW = 1100;
    s.rowFont = 24;
    s.y0 = 84;
    s.listW = 560;
    return s;
}
}  // namespace

TuningBrowser::TuningBrowser(PluginProcessor& p, std::function<void()> onDone)
    : sspkit::ListBrowser(&p, "TUNINGS", browserStyle()), processor_(p), onDone_(std::move(onDone)) {}

void TuningBrowser::scan() {
    paths_.clear();
    cache_.clear();  // files may have changed on the card
    status_ = {};
    for (const auto& f : File(PluginProcessor::tuningsDir()).findChildFiles(File::findFiles, false, "*.scl"))
        paths_.add(f.getFullPathName());
    paths_.sortNatural();
    cursor_.centre(std::max(0, paths_.indexOf(processor_.tuningFile())));
}

String TuningBrowser::subtitle() const {
    return PluginProcessor::tuningsDir() + "    encoder: choose   push / LOAD: load   BACK";
}

String TuningBrowser::emptyHint() const {
    return "no .scl files here: copy some in (scripts/deploy.sh brings the shipped set)";
}

sspkit::ListBrowser::Row TuningBrowser::row(int i) const {
    const bool loaded = paths_[i] == processor_.tuningFile();
    return { (loaded ? "> " : "  ") + File(paths_[i]).getFileNameWithoutExtension(), kText };
}

void TuningBrowser::activate(int i) {
    String error;
    if (!processor_.loadTuningFile(paths_[i], error)) {
        status_ = { File(paths_[i]).getFileName() + ": " + error, kCut };
        return;
    }
    if (onDone_) onDone_();
}

const TuningBrowser::Preview& TuningBrowser::preview(const String& path) {
    auto it = cache_.find(path);
    if (it != cache_.end()) return it->second;
    Preview pv;
    pv.ok = PluginProcessor::readTuningFile(path, pv.tuning, pv.kbm, pv.description, pv.error);
    return cache_[path] = pv;
}

// description; the degrees as ticks on one period; numbers
void TuningBrowser::drawPreview(Graphics& g, int i) {
    if (!valid(i)) return;
    const auto& pv = preview(paths_[i]);
    const int x = 600, w = 1500 - x, y = 84;
    g.setFont(mono(22.0f));
    if (!pv.ok) {
        g.setColour(kCut);
        g.drawFittedText("can't read: " + pv.error, x, y, w, 60, Justification::topLeft, 2);
        return;
    }
    const auto& t = pv.tuning;
    g.setColour(kText);
    g.drawFittedText(pv.description.isEmpty() ? String("(no description)") : pv.description, x, y, w, 56,
                     Justification::topLeft, 2);
    g.setColour(kDim.brighter(0.8f));
    const String period = std::fabs(t.period - 1200.0f) < 0.01f ? String("octave") : String(t.period, 1) + " cents";
    g.drawText(String(t.count) + " degrees, repeating every " + period, x, y + 64, w, 28, Justification::left);
    g.drawText(pv.kbm ? "a .kbm sets where it sits: degree 0 at " + String(t.rootHz, 2) + " Hz"
                      : String("Root sets where degree 0 sits"),
               x, y + 94, w, 28, Justification::left);
    // one period as a line, a tick per degree
    const float lx = float(x), ly = float(y + 170), lw = float(w - 40);
    g.drawLine(lx, ly, lx + lw, ly, 1.5f);
    g.setColour(kColour);
    for (int d = 0; d < t.count; ++d) {
        const float px = lx + lw * t.degrees[d] / t.period;
        g.drawLine(px, ly - 22, px, ly + 22, d == 0 ? 3.0f : 2.0f);
    }
    g.setColour(kDim.brighter(0.6f));
    g.setFont(mono(18.0f));
    g.drawText("0", int(lx) - 4, int(ly) + 26, 40, 22, Justification::left);
    g.drawText(String(t.period, 0), int(lx + lw) - 60, int(ly) + 26, 60, 22, Justification::right);
    // the first degrees in cents
    String cents;
    for (int d = 0; d < std::min(t.count, 24); ++d) cents << (d ? "  " : "") << String(t.degrees[d], 1);
    if (t.count > 24) cents << "  ...";
    g.setFont(mono(18.0f));
    g.drawFittedText(cents, x, y + 230, w - 20, 60, Justification::topLeft, 3);
}

// ---- about view ----

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(mono(30.0f));
    g.drawText("veya", kFx, kFy + 20, kFw, 40, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawMultiLineText("spectral warp and retune for drums\n\n"
                        "inspired by aquirosa (aquirosa.com); an original design, no code from it\n\n"
                        "ahabzutun/ssp-plugins - AGPL-3.0\nbuilt on TheTechnobear's SSP framework, FFT: pffft",
                        kFx, kFy + 100, kFw);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    tunings_ = std::make_shared<TuningBrowser>(p, [this] { setView(V_MAIN); });
    about_ = std::make_shared<AboutView>(p);
    addView(main_);  // in enum order
    addView(tunings_);
    addView(about_);

    leftBtn_.setVisible(false);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

double PluginEditor::tuningKey() {
    const auto t = processor_.tuning();
    double k = double(t.rootHz) + 0.37 * double(t.period) + 1000.0 * double(t.count) + 13.0 * double(processor_.lastPreset());
    for (int d = 0; d < t.count; ++d) k += double(t.degrees[d]) * double(d + 3) * 0.001;
    return k;
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    rightShiftBtn_.label(newView == V_MAIN ? "TUNINGS" : newView == V_TUNINGS ? "LOAD" : "");
    rightShiftBtn_.setVisible(newView != V_ABOUT);
    leftShiftBtn_.label(newView == V_MAIN ? "ABOUT" : "BACK");
    leftShiftBtn_.setVisible(true);
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    if (view_ == V_MAIN)
        setView(V_TUNINGS);
    else if (view_ == V_TUNINGS)
        tunings_->loadSelected();  // goes back to the main view when it loads
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;  // act on a lone release
    setView(view_ == V_MAIN ? V_ABOUT : V_MAIN);
}
