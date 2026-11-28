#include <map>
#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

// order must match the addParamPage calls below
const char* kPageNames[] = { "KICK", "SNARE", "GROOVE", "BURST", "SHAPE", "TIME",
                             "PITCH", "FX", "FX %", "ROOM", "PLAY", "SEED" };
constexpr int kPages = int(sizeof(kPageNames) / sizeof(kPageNames[0]));
const char* kClockNames[] = { "auto", "internal", "clock in", "midi" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;

const Colour kColour(0xff9fd36a);  // fern green; keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);

// Fonts are made once per size and kept: building one looks up the typeface, every frame adds up.
const Font& mono(float size) {
    static std::map<int, Font> fonts;
    const int key = int(size * 4.0f);
    auto it = fonts.find(key);
    if (it == fonts.end())
        it = fonts.emplace(key, Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain))).first;
    return it->second;
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    auto one = [&](RangedAudioParameter& param) { return c(param, 1.0f, 1.0f); };  // ints, choices
    auto pct = [&](RangedAudioParameter& param) { return c(param, 0.05f, 0.01f); };
    addParamPage(one(pr.kHits), one(pr.kRot), pct(pr.kChance), one(pr.kLen));
    addParamPage(one(pr.sHits), one(pr.sRot), pct(pr.sChance), one(pr.sLen));
    addParamPage(pct(pr.bSwing), c(pr.kDrift, 1.0f, 0.5f), c(pr.sDrift, 1.0f, 0.5f), c(pr.flam, 1.0f, 0.5f));
    addParamPage(one(pr.spawnFrom), one(pr.span), one(pr.split), one(pr.depth));
    addParamPage(pct(pr.branch), pct(pr.bDecay), pct(pr.lean), c(pr.jitter, 1.0f, 0.1f));
    addParamPage(c(pr.lDrag, 0.5f, 0.1f), pct(pr.swing), pct(pr.snap), one(pr.snapGrid));
    addParamPage(c(pr.ratio, 1.0f, 0.5f), c(pr.pSpread, 1.0f, 0.5f), pct(pr.bLevel), pct(pr.level));
    addParamPage(pct(pr.crush), pct(pr.decimate), pct(pr.drive), pct(pr.filter));
    addParamPage(pct(pr.cCrush), pct(pr.cDecim), pct(pr.cDrive), pct(pr.cFilter));
    addParamPage(pct(pr.spread), pct(pr.distance), one(pr.rotBars), c(pr.rotOffset, 0.025f, 0.005f));
    addParamPage(one(pr.speed), c(pr.fine, 0.05f, 0.005f), one(pr.gateMode), c(pr.io.bpm, 1.0f, 0.5f));
    addParamPage(one(pr.seed), one(pr.baseSeed), pct(pr.mutAmt), one(pr.lock));

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.run, kColour, false), b(pr.gate, kAccent, true), b(pr.spawn, kColour, true),
                  b(pr.kickFire, kText, true), b(pr.snareFire, kText, true), b(pr.mutate, kAccent, true),
                  b(pr.undo, kDim.brighter(0.6f), true), nullptr);
}

// The main view:
//   bar view (left)    one bar, left to right, the playhead sweeping over it. Kick and snare as
//                      marks along the bottom; every burst a small tree growing up from its root,
//                      one row per level. Lines join each part to its parent, dots are the hits
//                      (size = velocity, colour = the effect it rolled, ring = thrown). The last
//                      bar fades out as the playhead passes over it again.
//   status (top right) transport, speed, gate, bursts, lock, seed, undo, clock
//   room (lower right) the room from above, each fractal hit flashing where it sounded

namespace {
constexpr int kDrawHits = 400;  // the newest hits drawn
constexpr int kBarX = kFx, kBarW = 1060, kBaseY = 300, kRowH = 40, kTopY = kFy + 6;
constexpr float kRoomCx = 1440.0f, kRoomCy = 296.0f, kRoomHalf = 66.0f;

Colour fxColour(uint8_t fx) {
    if (fx & frond::FX_DRIVE) return Colour(0xffff4f4f);
    if (fx & frond::FX_CRUSH) return kAccent;
    if (fx & frond::FX_DECIMATE) return Colour(0xffb07cff);
    if (fx & frond::FX_FILTER) return Colour(0xff5fb4ff);
    return kColour;
}

float levelY(int level) { return float(kBaseY - 8 - level * kRowH); }
}  // namespace

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    const double t0 = Time::getMillisecondCounterHiRes();
    const auto u = processor_.uiState();

    // The bar view and the room are built as lines and triangles, at most every 45 ms, and drawn
    // by the GPU in the host's draw() pass (drawGL). Once that pass has been seen it is relied on
    // for good (a gap in it only skips a frame); before it, or with /tmp/frond-nogl on the SSP,
    // the same geometry is painted here in software.
    const bool gpu = glSeen_ && !gl_.failed() && !processor_.cpuDrawing();
    if (t0 - lastBuild_ >= 45.0 || gpu != builtForGpu_) {
        const int n = processor_.copyUiHits(hits_.data(), kDrawHits);
        geo_.clear();
        buildBar(u, n);
        buildRoom(u, n);
        lastBuild_ = t0;
        builtForGpu_ = gpu;
    }
    if (!gpu) paintGeometry(g);
    drawLabels(g);
    drawStatus(g, u);

    // page
    g.setFont(mono(24.0f));
    g.setColour(kText);
    const int page = jlimit(0, kPages - 1, int(paramPage_));
    g.drawText(String(kPageNames[page]) + "  " + String(page + 1) + "/" + String(kPages), kFx, kFy + kFh - 30,
               600, 28, Justification::left);

    // the SSP only runs modules that are patched: say so instead of looking broken
    const uint32_t blocks = processor_.audioBlocks();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = t0;
    }
    if (t0 - lastBlocksChange_ > 500.0) {
        g.setColour(Colours::black.withAlpha(0.7f));
        g.fillRect(kBarX, kFy + 120, kBarW, 70);
        g.setColour(kAccent);
        g.setFont(mono(34.0f));
        g.drawText("not running - patch Mix FL / Mix FR", kBarX, kFy + 135, kBarW, 40, Justification::centred);
    }
    processor_.reportDrawing(gpu, float(Time::getMillisecondCounterHiRes() - t0));
}

void MainView::drawGL(int width, int height) {
    lastGL_ = Time::getMillisecondCounterHiRes();
    glSeen_ = true;
    // the editor is 1600 x 480; draw between the title line and the parameter row, left of the
    // SSP's menu column
    static const int clip[4] = { 0, 38, 1528, 376 - 38 };
    if (builtForGpu_) gl_.draw(geo_, 1600, 480, clip, width, height);
}

// Software fallback: the GPU geometry, painted with JUCE (only when there is no GPU pass). The
// triangles of one shape share a colour, so runs of the same colour are filled as one path.
void MainView::paintGeometry(Graphics& g) {
    auto colour = [](const float* v) { return Colour::fromFloatRGBA(v[2], v[3], v[4], v[5]); };
    const auto& t = geo_.tris;
    Path p;
    Colour run;
    auto flush = [&] {
        if (p.isEmpty()) return;
        g.setColour(run);
        g.fillPath(p);
        p.clear();
    };
    for (size_t i = 0; i + 18 <= t.size(); i += 18) {
        const Colour c = colour(&t[i]);
        if (c != run) {
            flush();
            run = c;
        }
        p.addTriangle(t[i], t[i + 1], t[i + 6], t[i + 7], t[i + 12], t[i + 13]);
    }
    flush();
    const auto& l = geo_.lines;
    for (size_t i = 0; i + 12 <= l.size(); i += 12) {
        g.setColour(colour(&l[i]));
        g.drawLine(l[i], l[i + 1], l[i + 6], l[i + 7], 1.0f);
    }
}

void MainView::buildBar(const PluginProcessor::UiState& u, int n) {
    constexpr double bar = frond::kStepsPerBar;
    auto xOf = [](double pos) {
        double p = std::fmod(pos, bar);
        if (p < 0.0) p += bar;
        return float(kBarX + p / bar * kBarW);
    };
    auto& G = geo_;

    // grid: 16 steps, beats brighter; level rows faint; the base line
    for (int k = 0; k <= frond::kStepsPerBar; ++k) {
        const float x = float(kBarX + k * kBarW / frond::kStepsPerBar);
        G.rect(x, float(kTopY), 1.0f, float(kBaseY + 30 - kTopY), kDim, k % 4 == 0 ? 0.7f : 0.25f);
    }
    for (int l = 1; l <= frond::kMaxDepth; ++l) G.rect(float(kBarX), levelY(l), float(kBarW), 1.0f, kDim, 0.12f);
    G.rect(float(kBarX), float(kBaseY), float(kBarW), 1.0f, kDim, 0.6f);

    // busy bars: fainter tree lines, so the hits stay readable
    int visible = 0;
    for (int i = 0; i < n; ++i) {
        const double age = u.pos - hits_[size_t(i)].pos;
        if (hits_[size_t(i)].kind == frond::HIT_FRACTAL && age >= -0.5 && age <= bar) ++visible;
    }
    const float lineAlpha = 0.45f * std::min(1.0f, 120.0f / float(std::max(visible, 1)));

    // hits from the last bar; older ones fade as the playhead comes round again
    for (int i = 0; i < n; ++i) {
        const auto& h = hits_[size_t(i)];
        const double age = u.pos - h.pos;
        if (age < -0.5 || age > bar) continue;
        const float alpha = jlimit(0.12f, 1.0f, float(1.0 - std::max(0.0, age) / bar));
        const float x = xOf(h.pos);
        if (h.kind == frond::HIT_KICK || h.kind == frond::HIT_SNARE) {
            // own lanes under the base line: kick on top, snare below (they share anchor steps)
            const bool kick = h.kind == frond::HIT_KICK;
            const float w = 4.0f + 8.0f * h.velocity;
            G.rect(x - w * 0.5f, float(kBaseY + (kick ? 3 : 17)), w, 11.0f, kick ? kText : kColour.brighter(0.3f), alpha);
            continue;
        }
        const int level = jlimit(1, frond::kMaxDepth, int(h.level));
        const Colour c = fxColour(h.fx);
        const float xp = xOf(h.parentPos), xn = xOf(h.nodePos);
        if (age < bar * 0.5 && xn >= xp - 1.0f && h.nodePos - h.parentPos < bar)  // lines: the last half bar
            G.line(xp, levelY(level - 1), xn, levelY(level), c, alpha * lineAlpha);
        const float r = 2.5f + 5.0f * h.velocity * (age < 0.25 ? 1.6f : 1.0f);
        G.disc(x, levelY(level), r, c, alpha);
        if (h.fx & frond::FX_THROW) G.ring(x, levelY(level), r + 3.0f, kText, alpha * 0.8f);
    }

    // playhead
    G.rect(xOf(u.pos) - 1.0f, float(kTopY), 2.0f, float(kBaseY + 30 - kTopY), u.running ? kAccent : kDim, 0.9f);

    // legend dots (their names are text, see drawLabels)
    const Colour legend[] = { kColour, fxColour(frond::FX_FILTER), fxColour(frond::FX_CRUSH),
                              fxColour(frond::FX_DECIMATE), fxColour(frond::FX_DRIVE) };
    for (int k = 0; k < 5; ++k) G.disc(float(kBarX + kBarW - 500 + 100 * k + 5), float(kFy + kFh - 17), 5.0f, legend[k]);
}

void MainView::buildRoom(const PluginProcessor::UiState& u, int n) {
    const float cx = kRoomCx, cy = kRoomCy, half = kRoomHalf;
    auto& G = geo_;
    G.frame(cx - half, cy - half, 2 * half, 2 * half, kDim);
    // hits fade over 1.2 s where they sounded (fractal hits only: kick and snare sit in the middle)
    for (int i = 0; i < n; ++i) {
        const auto& h = hits_[size_t(i)];
        if (h.kind != frond::HIT_FRACTAL) continue;
        const double age = u.seconds - h.t;
        if (age < 0.0 || age > 1.2) continue;
        const float a = 6.2831853f * h.angle, alpha = float(1.0 - age / 1.2);
        G.disc(cx + std::sin(a) * h.dist * half, cy - std::cos(a) * h.dist * half, 2.0f + 4.0f * h.velocity,
               fxColour(h.fx), alpha);
    }
    // the room's rotation: 0 = facing front (up)
    const float a = 6.2831853f * u.rotation;
    G.line(cx, cy, cx + std::sin(a) * half * 0.85f, cy - std::cos(a) * half * 0.85f, kColour, 0.8f);
    G.disc(cx, cy, 4.0f, kColour, 0.8f);
}

// the text parts of the bar view and the room (fonts are software, cached)
void MainView::drawLabels(Graphics& g) {
    g.setFont(mono(14.0f));
    g.setColour(kDim.brighter(0.3f));
    g.drawText("K", kBarX + kBarW + 4, kBaseY + 2, 14, 13, Justification::left);
    g.drawText("S", kBarX + kBarW + 4, kBaseY + 16, 14, 13, Justification::left);
    const float cx = kRoomCx, cy = kRoomCy, half = kRoomHalf;
    g.setColour(kDim.brighter(0.4f));
    g.drawText("FL", int(cx - half) + 3, int(cy - half) + 2, 24, 14, Justification::left);
    g.drawText("FR", int(cx + half) - 27, int(cy - half) + 2, 24, 14, Justification::right);
    g.drawText("RL", int(cx - half) + 3, int(cy + half) - 16, 24, 14, Justification::left);
    g.drawText("RR", int(cx + half) - 27, int(cy + half) - 16, 24, 14, Justification::right);
    static const char* names[] = { "clean", "filter", "crush", "decim", "drive" };
    g.setFont(mono(18.0f));
    g.setColour(kDim.brighter(0.5f));
    for (int k = 0; k < 5; ++k)
        g.drawText(names[k], kBarX + kBarW - 500 + 100 * k + 14, kFy + kFh - 28, 80, 22, Justification::left);
}

void MainView::drawStatus(Graphics& g, const PluginProcessor::UiState& u) {
    static const char* clocks[] = { "OWN", "MIDI", "CLOCK IN", "AUTO" };
    static const char* modes[] = { "SEQ", "TRIG", "SEQ+TRIG" };
    const int x = kBarX + kBarW + 30, w = kFx + kFw - x;
    const int bar = int(u.pos / frond::kStepsPerBar) + 1;
    const int step = int(std::fmod(u.pos, double(frond::kStepsPerBar))) + 1;

    g.setFont(mono(52.0f));
    g.setColour(u.running ? kColour : u.waiting ? kAccent : kDim);
    g.drawText(u.running ? "RUN" : u.waiting ? "WAIT" : "STOP", x, kFy + 4, 170, 56, Justification::left);
    g.setColour(kText);
    g.drawText(String(bar) + "." + String(step).paddedLeft('0', 2), x + 170, kFy + 4, w - 170, 56,
               Justification::right);

    g.setFont(mono(30.0f));
    g.setColour(std::fabs(u.speed - 1.0f) > 1e-3f ? kAccent : kText);
    g.drawText(String(frond::kSpeedNames[jlimit(0, frond::kSpeedCount - 1, u.speedStep)]), x, kFy + 66, 130, 34,
               Justification::left);
    g.setColour(u.gate ? kAccent : kDim);
    g.drawText("GATE", x + 140, kFy + 66, 90, 34, Justification::left);
    g.setColour(u.fractalOn ? kColour : kDim);
    g.drawText(u.fractalOn ? "BURSTS" : "bursts", x + 240, kFy + 66, w - 240, 34, Justification::left);

    g.setFont(mono(22.0f));
    g.setColour(u.lockBars > 0 ? kAccent : kDim.brighter(0.5f));
    g.drawText(u.lockBars > 0 ? "LOCK " + String(u.lockBars) : "lock off", x, kFy + 106, 130, 26,
               Justification::left);
    g.setColour(kDim.brighter(0.5f));
    g.drawText("seed " + String(u.seed), x + 140, kFy + 106, 150, 26, Justification::left);
    g.drawText("undo " + String(u.undo), x + 300, kFy + 106, w - 300, 26, Justification::left);
    g.drawText(String(modes[jlimit(0, 2, int(u.mode))]) + " " + clocks[jlimit(0, 3, int(u.clock))] + " "
                   + String(u.bpm, 1),
               x, kFy + 134, 290, 26, Justification::left);
    g.drawText("voices " + String(u.voices), x + 300, kFy + 134, w - 300, 26, Justification::left);
    const auto kit = processor_.kitInfo();
    g.setColour(kit.path.isEmpty() ? kDim.brighter(0.5f) : kColour);
    g.drawText("kit " + (kit.loading ? String("loading ...") : kit.name), x, kFy + 162, int(kRoomCx - kRoomHalf) - 8 - x,
               26, Justification::left, true);
}

// ---- setup view ----

namespace {
const char* kSetupNames[] = { "PLAY", "TRANSPORT", "FEEL", "VOICES", "FX MORE", "ROOM MORE", "NOTES", "NOTE MAP" };
constexpr int kSetupPages = int(sizeof(kSetupNames) / sizeof(kSetupNames[0]));
}  // namespace

SetupView::SetupView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    auto one = [&](RangedAudioParameter& param) { return c(param, 1.0f, 1.0f); };
    auto pct = [&](RangedAudioParameter& param) { return c(param, 0.05f, 0.01f); };
    addParamPage(one(pr.io.mode), one(pr.io.clock), one(pr.io.midiUnit), one(pr.io.inputUnit));
    addParamPage(one(pr.quantise), one(pr.choke), one(pr.speedTarget), one(pr.outMode));
    addParamPage(pct(pr.kVel), pct(pr.sVel), one(pr.kAnchor), one(pr.sAnchor));
    addParamPage(one(pr.vMap), one(pr.oneSlot), one(pr.leaves), pct(pr.depthLink));
    addParamPage(pct(pr.throwPct), pct(pr.baseDrive), pct(pr.baseCrush), one(pr.rootAngle));
    addParamPage(one(pr.rotMode), c(pr.rotHz, 0.05f, 0.01f), pct(pr.baseSpread), nullptr);
    addParamPage(one(pr.io.notes), one(pr.io.pitchedVoice), one(pr.io.root), one(pr.io.controlBase));
    addParamPage(one(*pr.io.note[PluginProcessor::V_KICK]), one(*pr.io.note[PluginProcessor::V_SNARE]),
                 one(*pr.io.note[PluginProcessor::V_BURST]), one(pr.fixedCc));
}

void SetupView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    g.setColour(kColour);
    g.setFont(mono(30.0f));
    g.drawText("SETUP", kFx, kFy + 4, 300, 40, Justification::left);
    const int page = jlimit(0, kSetupPages - 1, int(paramPage_));
    g.setColour(kText);
    g.setFont(mono(24.0f));
    g.drawText(String(kSetupNames[page]) + "  " + String(page + 1) + "/" + String(kSetupPages), kFx, kFy + kFh - 30,
               600, 28, Justification::left);

    // what the page is for
    static const char* help[] = {
        "Mode: sequencer (only Frond's own kick / snare), triggers (only notes, the\n"
        "Kick / Snare / Spawn inputs and fire buttons), or both. Bursts answer either.\n"
        "Clock: own bpm (free), midi, clock in, or auto (clock in if patched, else\n"
        "MIDI while it runs, else own). An outside clock leads pulse by pulse;\n"
        "RUN then starts on its next bar line. MIDI clk / Clock in: what one pulse\n"
        "is worth (24 ppqn, or 1/32 ... 1/4: Teletype's I2M.CLK sends one per call).",
        "Stop at: when RUN off takes effect (now, next beat, next bar).\n"
        "Choke: cut sounding bursts when they switch off.\n"
        "Speed acts on: both layers, or only the bursts.\nOutput: quad, or stereo (rear folded into front).",
        "Vel range: how far a hit's velocity may fall below full.\n"
        "Anchor: the kick's first step and the snare's 2nd and 4th quarter always play.",
        "Voice map: which slot a burst level plays (by level: level 1 = slot 3 ...).\n"
        "Leaves only: just the deepest level sounds.\n"
        "Depth link: deeper levels get more of every effect.",
        "Throw %: hits that also go to Throw L / R.\n"
        "Base drive / crush: on kick and snare in the mix.\n"
        "Root angle: kick front / snare back, or random.",
        "Rotate: sync (one turn every Rotate bars) or free (Rotate Hz).\n"
        "Base spread: pushes the snare toward the back.",
        "Notes: drum map (each voice its own note, next page) or pitched (every\n"
        "note plays the Pitched voice, Root = its own pitch). Velocity counts.\n"
        "Ctl notes: from this note up: run/stop, reset, gate (held), mutate, undo\n"
        "(default C1 = 24 .. 28; off = none).",
        "Kick / Snare / Burst note: the drum map (a burst note grows a burst).\n"
        "Fixed CC: 20 speed 21 fine 22 branch 23 depth 24 crush 25 drive\n"
        "26 chance 27 room angle - turn off if a MIDI-learned CC clashes.",
    };
    g.setColour(kDim.brighter(0.6f));
    g.setFont(mono(22.0f));
    g.drawMultiLineText(help[page], kFx, kFy + 80, kFw - 20);

    g.setColour(kDim.brighter(0.3f));
    g.setFont(mono(18.0f));
    g.drawText("frond - fractal percussion machine - ahabzutun/ssp-plugins - AGPL-3.0 - TheTechnobear's SSP framework",
               kFx, kFy + kFh - 64, kFw, 24, Justification::left);
}

// ---- sound view ----

SoundView::SoundView(PluginProcessor& p) : ssp::BaseEditor(&p), processor_(p) {
    setSize(1600, 480);
}

RangedAudioParameter* SoundView::column(int slot, int col) const {
    const auto& sp = processor_.params_.slots[size_t(jlimit(0, frond::kSlots - 1, slot))];
    switch (col) {
        case 0: return sp.src;
        case 1: return sp.pitch;
        case 2: return sp.decay;
        case 3: return sp.ctrl;
        case 4: return sp.level;
        default: return nullptr;
    }
}

void SoundView::onEncoder(unsigned enc, float v) {
    const int dir = v > 0.01f ? 1 : (v < -0.01f ? -1 : 0);
    if (dir == 0) return;
    if (enc == 0) {
        slot_ = jlimit(0, frond::kSlots - 1, slot_ + dir);
        return;
    }
    const int col = set_ * 3 + int(enc) - 1;
    RangedAudioParameter* p = column(slot_, col);
    if (!p) return;
    const bool fine = enc < 4 && held_[enc];
    static const float coarse[] = { 1.0f, 1.0f, 0.02f, 0.05f, 0.05f };
    static const float fineStep[] = { 1.0f, 0.5f, 0.005f, 0.01f, 0.01f };
    const float step = fine ? fineStep[col] : coarse[col];
    const float now = p->convertFrom0to1(p->getValue());
    const float next = p->convertTo0to1(p->getNormalisableRange().snapToLegalValue(now + float(dir) * step));
    p->beginChangeGesture();
    p->setValueNotifyingHost(next);
    p->endChangeGesture();
}

void SoundView::onEncoderSwitch(unsigned enc, bool v) {
    ssp::BaseEditor::onEncoderSwitch(enc, v);
    if (enc < 4) held_[enc] = v;
    if (enc == 0 && v) processor_.audition(slot_);
}

void SoundView::onUpButton(bool v) {
    ssp::BaseEditor::onUpButton(v);
    if (!v) set_ = 0;
}

void SoundView::onDownButton(bool v) {
    ssp::BaseEditor::onDownButton(v);
    if (!v) set_ = 1;
}

void SoundView::onButton(unsigned btn, bool v) {
    ssp::BaseEditor::onButton(btn, v);
    if (v && btn < unsigned(frond::kSlots)) {
        slot_ = int(btn);
        processor_.audition(slot_);
    }
}

void SoundView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    static const char* roles[] = { "kick", "snare", "lvl 1", "lvl 2", "lvl 3", "lvl 4", "lvl 5", "lvl 6" };
    static const char* heads[] = { "source", "pitch", "decay", "ctrl", "level" };
    static const int colX[] = { 200, 370, 500, 640, 760 };
    const auto kit = processor_.kitInfo();

    g.setColour(kColour);
    g.setFont(mono(30.0f));
    g.drawText("SOUND", kFx, kFy + 4, 200, 40, Justification::left);
    g.setColour(kDim.brighter(0.4f));
    g.setFont(mono(20.0f));
    g.drawText("kit " + kit.name, 200, kFy + 10, 700, 28, Justification::left, true);

    // header: the three columns on the encoders are lit
    const int y0 = 96, rowH = 34;
    g.setFont(mono(20.0f));
    for (int c = 0; c < 5; ++c) {
        const bool lit = c / 3 == set_ && c - set_ * 3 < 3;
        g.setColour(lit ? kAccent : kDim.brighter(0.3f));
        g.drawText(heads[c] + (lit ? " e" + String(c - set_ * 3 + 2) : String()), colX[c], y0 - 30, 130, 26,
                   Justification::left);
    }
    g.setColour(kDim.brighter(0.3f));
    g.drawText("sample", 880, y0 - 30, 200, 26, Justification::left);

    g.setFont(mono(22.0f));
    for (int s = 0; s < frond::kSlots; ++s) {
        const int y = y0 + s * rowH;
        if (s == slot_) {
            g.setColour(kColour.withAlpha(0.25f));
            g.fillRect(kFx, y, kFw, rowH - 2);
        }
        g.setColour(s == slot_ ? kText : kDim.brighter(0.6f));
        g.drawText(String(s + 1) + " " + roles[s], 20, y, 170, rowH, Justification::centredLeft);
        for (int c = 0; c < 5; ++c) {
            RangedAudioParameter* p = column(s, c);
            g.setColour(s == slot_ && c / 3 == set_ ? kText : kDim.brighter(0.6f));
            g.drawText(p ? p->getCurrentValueAsText() : String(), colX[c], y, 125, rowH, Justification::centredLeft,
                       true);
        }
        g.setColour(kit.sampleNames[s] == "-" || kit.sampleNames[s].isEmpty() ? kDim : kColour);
        g.drawText(kit.sampleNames[s].isEmpty() ? String("-") : kit.sampleNames[s], 880, y, 630, rowH,
                   Justification::centredLeft, true);
    }

    g.setColour(kDim.brighter(0.3f));
    g.setFont(mono(18.0f));
    g.drawText("enc 1 slot   enc 2-4 edit (push: fine)   up/down: source pitch decay / ctrl level   "
               "push enc 1 or buttons 1-8: play",
               kFx, 440, kFw, 30, Justification::left);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    setup_ = std::make_shared<SetupView>(p);
    sound_ = std::make_shared<SoundView>(p);
    kits_ = std::make_shared<KitBrowser>(
        p, [this] { setView(V_MAIN); },
        [this](PluginProcessor::MakeMode m) {
            make_->setMode(m);
            setView(V_MAKE);
        });
    make_ = std::make_shared<MakeView>(p, [this] { setView(V_MAIN); });
    addView(main_);   // V_MAIN
    addView(setup_);  // V_SETUP
    addView(kits_);   // V_KITS
    addView(make_);   // V_MAKE
    addView(sound_);  // V_SOUND

    leftBtn_.label("STOP");
    addAndMakeVisible(leftBtn_);
    rightBtn_.label("SOUND");
    addAndMakeVisible(rightBtn_);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    static const char* right[] = { "KITS", "", "LOAD", "MAKE", "" };
    static const char* left[] = { "SETUP", "BACK", "BACK", "BACK", "BACK" };
    const unsigned v = std::min(newView, 4u);
    rightShiftBtn_.label(right[v]);
    rightShiftBtn_.setVisible(right[v][0] != 0);
    leftShiftBtn_.label(left[v]);
    leftShiftBtn_.setVisible(true);
    leftBtn_.setVisible(newView == V_MAIN);
    rightBtn_.setVisible(newView == V_MAIN);
    rightBtn_.toFront(false);
    rightShiftBtn_.toFront(false);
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

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shiftAct(rsAt_, lsAt_, v)) return;  // act on a lone release
    switch (view_) {
        case V_MAIN: setView(V_KITS); break;
        case V_KITS: kits_->loadSelected(); break;
        case V_MAKE: make_->make(); break;
        default: break;
    }
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shiftAct(lsAt_, rsAt_, v)) return;
    switch (view_) {
        case V_MAIN: setView(V_SETUP); break;
        case V_MAKE: setView(V_KITS); break;
        default: setView(V_MAIN); break;
    }
}

bool PluginEditor::changedSinceLastPaint() {
    // a cheap fingerprint of every parameter value and the view (a few hundred floats)
    double key = double(view_) * 7919.0;
    int i = 1;
    for (auto* prm : processor_.getParameters()) key += double(prm->getValue()) * double(i++ * 31 + 7);
    if (key == paintedKey_) return false;
    paintedKey_ = key;  // the caller paints now
    return true;
}

void PluginEditor::drawGL(int width, int height) {
    if (view_ == V_MAIN) main_->drawGL(width, height);
}

void PluginEditor::onRightButton(bool v) {
    ssp::BaseEditor::onRightButton(v);
    if (!v && view_ == V_MAIN) setView(V_SOUND);
}

void PluginEditor::onLeftButton(bool v) {
    ssp::BaseEditor::onLeftButton(v);
    if (!v && view_ == V_MAIN) processor_.stop();
}
