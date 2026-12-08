#include <map>
#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

// order must match the addParamPage calls below
const char* kPageNames[] = { "GROUND", "CANOPY", "WEATHER", "KIT", "PLAY", "SEED" };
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
    // five pages of macros (frond/Macros.h): 0.5 = the SETUP settings as they are
    auto mac = [&](RangedAudioParameter& param) { return c(param, 0.025f, 0.005f); };
    addParamPage(one(pr.theme), mac(pr.mDensity), mac(pr.wander), mac(pr.sway));          // GROUND
    addParamPage(mac(pr.bloom), mac(pr.contagion), mac(pr.mMutation), mac(pr.rust));      // CANOPY
    addParamPage(mac(pr.weather), one(pr.season), mac(pr.room), pct(pr.level));           // WEATHER
    addParamPage(mac(pr.dynamics), c(pr.kitTune, 1.0f, 0.5f), c(pr.kitTone, 0.05f, 0.01f), pct(pr.kitDrift));  // KIT
    addParamPage(one(pr.speed), c(pr.fine, 0.05f, 0.005f), one(pr.gateMode), c(pr.io.bpm, 1.0f, 0.5f));
    addParamPage(one(pr.seed), one(pr.baseSeed), pct(pr.mutAmt), one(pr.lock));

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.run, kColour, false), b(pr.gate, kAccent, true), b(pr.spawn, kColour, true),
                  b(pr.kickFire, kText, true), b(pr.snareFire, kText, true), b(pr.mutate, kAccent, true),
                  b(pr.undo, kDim.brighter(0.6f), true), b(pr.fill, kAccent, true));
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
constexpr int kBarX = kFx, kBarW = 1060, kBaseY = 300, kTopY = kFy + 6;
constexpr float kRoomCx = 1440.0f, kRoomCy = 296.0f, kRoomHalf = 66.0f;

Colour fxColour(uint8_t fx) {
    if (fx & frond::FX_DRIVE) return Colour(0xffff4f4f);
    if (fx & frond::FX_CRUSH) return kAccent;
    if (fx & frond::FX_DECIMATE) return Colour(0xffb07cff);
    if (fx & frond::FX_FILTER) return Colour(0xff5fb4ff);
    return kColour;
}

// Rows of the network: row 1 just above the base cord, each further row closer to the last, so a
// cascade growing on and on crowds into a fine canopy at the top instead of leaving the view.
float rowY(int row) {
    if (row <= 0) return float(kBaseY);
    return float(kBaseY) - 8.0f - float(kBaseY - 8 - kTopY) * (1.0f - std::exp(-float(row) / 3.0f));
}
uint32_t hashOf(double pos, int row) {
    uint32_t h = uint32_t(int64_t(std::floor(pos * 96.0))) * 2654435761u ^ uint32_t(row) * 40503u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    return h;
}
// where a part of the network sits: its row, moved up or down a little (from where it starts),
// so the rows don't read as rows
float yAt(double pos, int row) {
    if (row <= 0) return float(kBaseY);
    const float gap = rowY(row - 1) - rowY(row);
    return rowY(row) + gap * 0.38f * (float(hashOf(pos, row) & 0xffffu) / 32767.5f - 1.0f);
}
float widthAt(int row) { return std::max(0.7f, 3.4f * std::pow(0.74f, float(row))); }

// cascade generations: a burst's strands take its generation's colour
Colour genColour(uint8_t gen) {
    static const Colour c[] = { kColour, Colour(0xff4fe0d0), Colour(0xffff6fd0), Colour(0xfffff06a) };
    return c[std::min<int>(gen, 3)];
}
}  // namespace

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    const double t0 = Time::getMillisecondCounterHiRes();
    const auto u = processor_.uiState();

    // The bar view and the room are built as lines and triangles, at most every 45 ms, and drawn
    // by the GPU in the host's draw() pass (drawGL). Once that pass has been seen it is relied on
    // for good (a gap in it only skips a frame); before it, or with /tmp/frond-nogl on the SSP,
    // the same geometry is painted here in software.
    // (While the overlay runs and the GPU draws, drawGL builds instead: the paint is rare then.)
    const bool gpu = glSeen_ && !gl_.failed() && !processor_.cpuDrawing();
    if (!(gpu && overlay_.active()) && (t0 - lastBuild_ >= 45.0 || gpu != builtForGpu_)) build(u, gpu, t0);
    if (!gpu) paintGeometry(g);
    drawLabels(g);
    if (!overlay_.active()) drawStatus(g, u);  // otherwise overlay() draws it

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

void MainView::build(const PluginProcessor::UiState& u, bool gpu, double t0) {
    const int n = processor_.copyUiHits(hits_.data(), kDrawHits);
    buildNow_ = now();
    engineAt_ = u.seconds;
    // the playhead's speed, for the shader to carry it on between builds
    const float dt = buildNow_ - lastPosT_;
    if (!u.running) {
        stepsPerSecond_ = 0.0f;
    } else if (dt > 0.02f && dt < 0.5f && u.pos > lastPos_ && u.pos - lastPos_ < 8.0) {
        const float measured = float((u.pos - lastPos_) / double(dt));
        stepsPerSecond_ = stepsPerSecond_ <= 0.0f ? measured : stepsPerSecond_ * 0.8f + measured * 0.2f;
    }
    lastPos_ = u.pos;
    lastPosT_ = buildNow_;
    geo_.clear();
    buildBar(u, n);
    buildRoom(u, n);
    lastBuild_ = t0;
    builtForGpu_ = gpu;
}

namespace {
// the status column, right of the bar view (RUN / bar.step down to the phrase line)
const Rectangle<int> kStatusArea(kBarX + kBarW + 30, kFy + 4, kFx + kFw - (kBarX + kBarW + 30), 246);
}  // namespace

// Every frame the host asks for, after the gate's image (the last paint, which leaves the status
// column out while this runs) is in its buffer; the status changes at most every 100 ms (as it did
// with the gate's pace), in between the last result is shown again.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    statusPatch_.drawCached(buffer, width, height, kStatusArea, 0.0, [](Graphics&) {},
                            [&](Graphics& g) { drawStatus(g, processor_.uiState()); }, 100.0);
}

void MainView::drawGL(int width, int height) {
    lastGL_ = Time::getMillisecondCounterHiRes();
    glSeen_ = true;
    // while the overlay runs the paint is rare: build here, at about the pace the paint had
    if (overlay_.active() && !gl_.failed() && !processor_.cpuDrawing() && (lastGL_ - lastBuild_ >= 100.0 || !builtForGpu_))
        build(processor_.uiState(), true, lastGL_);
    // the editor is 1600 x 480; draw between the title line and the parameter row, left of the
    // SSP's menu column
    static const int clip[4] = { 0, 38, 1528, 376 - 38 };
    if (!builtForGpu_) return;
    if (processor_.takeReloadRequest()) gl_.reloadShaders();
    gl_.draw(geo_, 1600, 480, clip, width, height, now(), float(kBarX), float(kBarW));
    if (processor_.takeShotRequest()) {
        FrondGL::capture(width, height, "/tmp/frond-shot.ppm");
        gl_.writeLog("/tmp/frond-gl.txt", now());
    }
}

// Software fallback: the GPU geometry, painted with JUCE (only when there is no GPU pass), as it
// stands once grown: no animation, hard edges. Runs of triangles of one colour are filled as one
// path; a node or glow quad (found by its first triangle) is a circle.
void MainView::paintGeometry(Graphics& g) {
    constexpr int S = GLGeometry::kStride;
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
    for (size_t i = 0; i + 3 * S <= t.size(); i += 3 * S) {
        const float* v0 = &t[i];
        const float* v1 = v0 + S;
        const float* v2 = v1 + S;
        const int mode = int(v0[9] + 0.5f);
        if (mode == GLGeometry::NODE || mode == GLGeometry::GLOW) {
            if (!(v0[6] < 0.0f && v1[6] > 0.0f && v1[7] < 0.0f)) continue;  // the quad's second triangle
            flush();
            const float cx = 0.5f * (v0[0] + v2[0]), cy = 0.5f * (v0[1] + v2[1]);
            const float r = 0.5f * (v2[0] - v0[0]) / v2[6] * (mode == GLGeometry::GLOW ? 0.6f : 1.0f);
            g.setColour(colour(v0).withMultipliedAlpha(mode == GLGeometry::GLOW ? 0.6f : 1.0f));
            g.fillEllipse(cx - r, cy - r, 2.0f * r, 2.0f * r);
            continue;
        }
        const Colour c = colour(v0);
        if (c != run) {
            flush();
            run = c;
        }
        if (mode == GLGeometry::SWEEP)  // at its left edge plus v (see GLGeometry::sweep)
            p.addTriangle(v0[0] + v0[7], v0[1], v1[0] + v1[7], v1[1], v2[0] + v2[7], v2[1]);
        else
            p.addTriangle(v0[0], v0[1], v1[0], v1[1], v2[0], v2[1]);
    }
    flush();
    const auto& l = geo_.lines;
    for (size_t i = 0; i + 2 * S <= l.size(); i += 2 * S) {
        g.setColour(colour(&l[i]));
        g.drawLine(l[i], l[i + 1], l[i + S], l[i + S + 1], 1.0f);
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

    // a faint grid (beats brighter) and the base cord the network grows from
    for (int k = 0; k <= frond::kStepsPerBar; ++k) {
        const float x = float(kBarX + k * kBarW / frond::kStepsPerBar);
        G.rect(x, float(kTopY), 1.0f, float(kBaseY + 30 - kTopY), kDim, k % 4 == 0 ? 0.32f : 0.08f);
    }
    G.strand(float(kBarX), float(kBaseY), float(kBarX + kBarW), float(kBaseY), 3.0f, 2.0f, kDim.brighter(0.3f), 0.8f, 7u);

    // busy bars: fainter strands, so the hits stay readable
    int visible = 0;
    for (int i = 0; i < n; ++i) {
        const double age = u.pos - hits_[size_t(i)].pos;
        if (hits_[size_t(i)].kind == frond::HIT_FRACTAL && age >= -0.5 && age <= bar) ++visible;
    }
    const float strandAlpha = 0.75f * std::min(1.0f, 140.0f / float(std::max(visible, 1)));

    // The bursts as one mycelium: every hit a node, joined to the part it grew from by a hypha
    // (thick near the base, thinner as it climbs; a cascade grows on from the hit that seeded it,
    // in its generation's colour). Nodes of one voice that sit close are cross-linked, as hyphae
    // fuse. Hits from the last bar; older ones fade as the playhead comes round again.
    int lastOfSlot[frond::kSlots];
    for (int& l : lastOfSlot) l = -1;
    for (int i = 0; i < n; ++i) {
        const auto& h = hits_[size_t(i)];
        const double age = u.pos - h.pos;
        if (age < -0.5 || age > bar) continue;
        const float alpha = jlimit(0.12f, 1.0f, float(1.0 - std::max(0.0, age) / bar));
        const float x = xOf(h.pos);
        if (h.kind == frond::HIT_KICK || h.kind == frond::HIT_SNARE) {
            // the fruiting bodies under the cord: kick on top, snare below
            const bool kick = h.kind == frond::HIT_KICK;
            const Colour c = kick ? kText : kColour.brighter(0.3f);
            const float y = float(kBaseY + (kick ? 9 : 23)), r = 2.5f + 4.0f * h.velocity;
            const float born = birthOf(h.t);
            G.glow(x, y, r * 3.2f, c, alpha * 0.35f, born);
            G.node(x, y, r, c, alpha, born);
            continue;
        }
        const int row = std::max<int>(1, h.row ? h.row : h.level);
        const int prow = h.row ? h.parentRow : row - 1;
        const float xn = xOf(h.nodePos), yn = yAt(h.nodePos, row);
        const float xp = xOf(h.parentPos), yp = yAt(h.parentPos, prow);
        const Colour gc = genColour(h.gen);
        const float born = birthOf(h.t);
        if (age < bar * 0.6 && xn >= xp - 1.0f && h.nodePos - h.parentPos < bar)
            G.strand(xp, yp, xn, yn, widthAt(prow), widthAt(row), gc, alpha * strandAlpha, hashOf(h.nodePos, row),
                     born - 0.16f);  // it reaches its node as the hit sounds
        if (std::fabs(x - xn) > 1.5f)  // its swing and jitter
            G.strand(xn, yn, x, yn, widthAt(row), widthAt(row) * 0.8f, gc, alpha * strandAlpha * 0.6f, 3u, born - 0.05f);
        // fusing: the last close node of the same voice
        const int slot = jlimit(0, frond::kSlots - 1, int(h.slot));
        if (const int j = lastOfSlot[slot]; j >= 0) {
            const auto& o = hits_[size_t(j)];
            const float xo = xOf(o.pos), yo = yAt(o.nodePos, std::max<int>(1, o.row ? o.row : o.level));
            if (std::fabs(xo - x) < 70.0f && std::fabs(yo - yn) < 45.0f && x > xo)
                G.strand(xo, yo, x, yn, 0.9f, 0.7f, gc, alpha * 0.3f, hashOf(h.pos, slot + 99), born);
        }
        lastOfSlot[slot] = i;
        const Colour c = fxColour(h.fx);
        const float r = 1.8f + 3.8f * h.velocity;
        G.glow(x, yn, r * 3.4f, c, alpha * 0.3f, born);
        G.node(x, yn, r, c, alpha, born);
        if (h.fx & frond::FX_THROW) G.ring(x, yn, r + 3.0f, kText, alpha * 0.8f);
    }

    // the grown bar: its cells under the kick / snare lanes, a tick per cell (taller = a bigger
    // cell), a mark where a cell plays (kick white, snare green, ghost dim)
    {
        const int nl = processor_.copyUiLeaves(leaves_.data());
        const float y = float(kBaseY + 31);
        for (int i = 0; i < nl; ++i) {
            const auto& l = leaves_[size_t(i)];
            const float x = float(kBarX + double(l.pos) / bar * kBarW);
            const float th = 10.0f - 2.5f * float(l.depth);
            G.rect(x, y + 10.0f - th, 1.0f, th, kDim, 0.9f);
            if (l.hits) {
                const Colour hc = (l.hits & 1) ? kText : (l.hits & 2) ? kColour : kDim.brighter(0.4f);
                G.rect(x + 1.0f, y + 5.0f, std::max(2.0f, float(double(l.len) / bar * kBarW) * 0.5f), 2.0f, hc, 0.45f);
            }
        }
    }

    // the phrase (Evolve): one box per bar, the current one lit by what it is
    if (u.evolving) {
        const int P = std::max(1, u.phraseBars);
        const float x0 = float(kBarX + kBarW + 30), w = 262.0f / float(P), y0 = float(kFy + 196);
        for (int k = 0; k < P; ++k) {
            const bool cur = k == u.phraseBar;
            const Colour col = !cur ? kDim : u.fill ? kAccent : u.breakdown ? Colour(0xffb07cff) : kColour;
            G.rect(x0 + float(k) * w, y0, std::max(1.0f, w - 2.0f), 14.0f, col, cur ? 0.95f : (k < u.phraseBar ? 0.55f : 0.25f));
        }
        // intensity, -1 .. 1, as a bar under the boxes
        const float iw = 131.0f * u.intensity;
        G.rect(x0 + 131.0f + std::min(0.0f, iw), y0 + 18.0f, std::fabs(iw), 4.0f, kAccent, 0.8f);
    }

    // playhead
    // (the shader carries it on between builds, at the speed measured over the last ones)
    G.sweep(xOf(u.pos) - 1.0f, float(kTopY), 2.0f, float(kBaseY + 30 - kTopY), u.running ? kAccent : kDim, 0.9f,
            buildNow_, stepsPerSecond_ * float(kBarW) / float(bar));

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
        const float px = cx + std::sin(a) * h.dist * half, py = cy - std::cos(a) * h.dist * half;
        // a hypha out from the middle to where it sounded, then the node
        const float born = birthOf(h.t);
        G.strand(cx, cy, px, py, 1.6f, 0.5f, genColour(h.gen), alpha * 0.45f, hashOf(h.t * 50.0, h.slot), born - 0.16f);
        const float r = 1.6f + 3.4f * h.velocity;
        G.glow(px, py, r * 3.0f, fxColour(h.fx), alpha * 0.3f, born);
        G.node(px, py, r, fxColour(h.fx), alpha, born);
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
    // the phrase, under its boxes (drawn in buildBar)
    g.setFont(mono(18.0f));
    if (u.evolving) {
        const String what = u.fill ? "FILL" : u.breakdown ? (u.kickOut ? "BREAK no kick" : "BREAK") : u.intensity > 0.9f ? "PEAK" : "";
        g.setColour(u.fill ? kAccent : u.breakdown ? Colour(0xffb07cff) : kDim.brighter(0.6f));
        g.drawText("phrase " + String(u.phraseBar + 1) + "/" + String(u.phraseBars) + "  " + what, x, kFy + 222,
                   int(kRoomCx - kRoomHalf) - 8 - x, 22, Justification::left, true);
    } else {
        g.setColour(kDim.brighter(0.3f));
        g.drawText("evolve off", x, kFy + 196, 200, 22, Justification::left);
    }
}

// ---- setup view ----

namespace {
const char* kSetupNames[] = { "CLOCK", "TRANSPORT", "KICK", "SNARE", "BASE FEEL", "GROW", "CLUSTERS", "SWING",
                              "BURST", "SHAPE", "TIME", "VOICES", "CASCADE", "GENES", "FX", "FX %", "FX MORE",
                              "ROOM", "ROOM MORE", "EVOLVE", "DYNAMICS", "NOTES", "NOTE MAP" };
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
    addParamPage(one(pr.kHits), one(pr.kRot), pct(pr.kChance), one(pr.kLen));
    addParamPage(one(pr.sHits), one(pr.sRot), pct(pr.sChance), one(pr.sLen));
    addParamPage(pct(pr.kVel), pct(pr.sVel), one(pr.kAnchor), one(pr.sAnchor));
    addParamPage(c(pr.growth, 0.5f, 0.1f), pct(pr.gravity), pct(pr.offGrid), pct(pr.gDensity));
    addParamPage(one(pr.form), c(pr.clRate, 1.0f, 0.5f), pct(pr.clump), pct(pr.kShare));
    addParamPage(pct(pr.bSwing), c(pr.kDrift, 1.0f, 0.5f), c(pr.sDrift, 1.0f, 0.5f), c(pr.flam, 1.0f, 0.5f));
    addParamPage(one(pr.spawnFrom), one(pr.span), one(pr.split), one(pr.depth));
    addParamPage(one(pr.shape), pct(pr.branch), pct(pr.bDecay), pct(pr.lean));
    addParamPage(c(pr.jitter, 1.0f, 0.1f), c(pr.lDrag, 0.5f, 0.1f), pct(pr.swing), pct(pr.snap));
    addParamPage(one(pr.vMap), one(pr.oneSlot), one(pr.leaves), one(pr.snapGrid));
    addParamPage(pct(pr.cascade), pct(pr.energy), pct(pr.refill), one(pr.gens));
    addParamPage(pct(pr.mutation), c(pr.ratio, 1.0f, 0.5f), c(pr.pSpread, 1.0f, 0.5f), pct(pr.depthLink));
    addParamPage(pct(pr.crush), pct(pr.decimate), pct(pr.drive), pct(pr.filter));
    addParamPage(pct(pr.cCrush), pct(pr.cDecim), pct(pr.cDrive), pct(pr.cFilter));
    addParamPage(pct(pr.throwPct), pct(pr.baseDrive), pct(pr.baseCrush), pct(pr.bLevel));
    addParamPage(pct(pr.spread), pct(pr.distance), one(pr.rotBars), c(pr.rotOffset, 0.025f, 0.005f));
    addParamPage(one(pr.rotMode), c(pr.rotHz, 0.05f, 0.01f), pct(pr.baseSpread), one(pr.rootAngle));
    addParamPage(pct(pr.evolve), c(pr.driftRate, 0.25f, 0.05f), one(pr.season), pct(pr.arc));
    addParamPage(pct(pr.accent), pct(pr.ghosts), pct(pr.contour), pct(pr.velTone));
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
        // CLOCK
        "Mode: sequencer (only Frond's own kick / snare), triggers (only notes, the\n"
        "Kick / Snare / Spawn inputs and fire buttons), or both. Bursts answer either.\n"
        "Clock: own bpm (free), midi, clock in, or auto (clock in if patched, else\n"
        "MIDI while it runs, else own). An outside clock leads pulse by pulse;\n"
        "RUN then starts on its next bar line. MIDI clk / Clock in: what one pulse\n"
        "is worth (24 ppqn, or 1/32 ... 1/4: Teletype's I2M.CLK sends one per call).",
        // TRANSPORT
        "Stop at: when RUN off takes effect (now, next beat, next bar).\n"
        "Choke: cut sounding bursts when they switch off.\n"
        "Speed acts on: both layers, or only the bursts.\nOutput: quad, or stereo (rear folded into front).",
        // KICK, SNARE
        "The kick's theme: Euclidean hits over Length steps, rotated; Chance thins them.\n"
        "Theme (GROUND) other than custom sets these for you. Wander grows the bar from it.",
        "The snare's theme, as the kick's.",
        // BASE FEEL
        "Vel range: how far a hit's velocity may fall below full.\n"
        "Anchor: the kick's first step and the snare's 2nd and 4th quarter always play.",
        // GROW
        "The grown rhythm: every bar is rewritten from the last by Growth rules (split,\n"
        "merge, swap, shift, echo, add, drop). Gravity pulls it back to the theme,\n"
        "Off-grid allows triplets, fives and pushed hits, Density: add against drop.\n"
        "Growth 0: the theme every bar (Frond 1). Wander on GROUND moves all three.",
        // CLUSTERS
        "Form clusters: no beat skeleton - clumps of hits and silences between them.\n"
        "Cluster hits: hits per bar on average. Clump: scattered single hits .. big\n"
        "tight clumps and long silences. Kick share: all snares .. all kicks.\n"
        "Only a clump's first hit grows a burst.",
        // SWING
        "Swing: every second 16th of kick and snare comes late. Drift: random push and\n"
        "pull per hit. Flam: every burst hit earlier / later than its root. Sway moves them.",
        // BURST
        "Spawn from: which hits grow a burst. Span: how long a burst is.\n"
        "Split: a tree part divides into 2, 3, 5 or mixed. Depth: tree levels.",
        // SHAPE
        "Shape: tree (the fractal tree), or a gesture - bounce (speeds up), stutter,\n"
        "scatter, rush, fall (slows down) - or mixed (each burst rolls one).\n"
        "Branch: chance a part is kept. Decay: velocity per level. Lean: drag .. rush.",
        // TIME
        "Jitter: random timing, scaled with depth. Level drag: deeper levels lay back (+)\n"
        "or push (-). Swing: delays every odd child. Snap: pull burst hits to the grid.",
        // VOICES
        "Voice map: which slot a burst level plays (by level: level 1 = slot 3 ...).\n"
        "Leaves only: just the deepest level sounds. Snap grid: what Snap pulls to.",
        // CASCADE
        "Cascade: chance (x the hit's velocity) a burst hit seeds a smaller burst.\n"
        "They are paid from a pool: Energy = its size, Refill = how much comes back per\n"
        "bar. So activity swells, saturates and dies down. Generations: bursts per\n"
        "lineage. A Fill (button, input, note) fills the pool and cascades for a bar.",
        // GENES
        "Mutation: each branch inherits its parent's voice, pitch and effect colour and\n"
        "changes one of them with this chance (1 = every hit rolls its own, as Frond 1).\n"
        "Ratio: semitones per level. Depth link: deeper levels get more of every effect.",
        // FX, FX %
        "Per hit effects on burst hits: how strong (a hit rolls half to full).",
        "Per hit effects: the chance a hit gets each. Rust (CANOPY) moves both pages.",
        // FX MORE
        "Throw %: hits that also go to Throw L / R. Base drive / crush: on kick and snare\n"
        "in the mix. Burst level: the bursts against kick and snare.",
        // ROOM, ROOM MORE
        "Spread: how far a burst fans out. Distance: deeper levels move to the walls.\n"
        "Rotate bars: one turn per that many bars. Room (WEATHER) moves them.",
        "Rotate: sync (one turn every Rotate bars) or free (Rotate Hz).\n"
        "Base spread: pushes the snare toward the back. Root angle: kick front, or random.",
        // EVOLVE
        "Evolve: Frond changes by itself - slow walks around the knobs (growth, bursts,\n"
        "cascade, effects, room) and phrases: build, peak, breakdown (the kick may go),\n"
        "a fill on the last bar. Drift rate: how fast the walks go. Season: phrase length.\n"
        "Arc: how deep the phrase goes. Lock freezes it; stopped, it runs on in time.",
        // DYNAMICS
        "Accent: kick and snare follow an accent motif (new every 2 bars) over the metre,\n"
        "crescendo into a fill, softer in a breakdown. Ghosts: soft snares on the off-16ths.\n"
        "Contour: each burst a velocity shape - swell, fade, peak, last hit, waves.\n"
        "Vel tone: louder hits brighter, longer, a touch higher. Dynamics (KIT) moves all.",
        // NOTES
        "Notes: drum map (each voice its own note, next page) or pitched (every\n"
        "note plays the Pitched voice, Root = its own pitch). Velocity counts.\n"
        "Ctl notes: from this note up: run/stop, reset, gate (held), mutate, undo,\n"
        "fill, lock (held) (default C1 = 24 .. 30; off = none).",
        // NOTE MAP
        "Kick / Snare / Burst note: the drum map (a burst note grows a burst).\n"
        "Fixed CC: 20 speed 21 fine 22 branch 23 depth 24 crush 25 drive 26 chance\n"
        "27 room angle 28 wander 29 bloom 30 contagion 31 weather - turn off if a\n"
        "MIDI-learned CC clashes.",
    };
    static_assert(sizeof(help) / sizeof(help[0]) == sizeof(kSetupNames) / sizeof(kSetupNames[0]), "a help text per page");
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

namespace {
// the columns on encoders 2-4: source pitch decay | ctrl level | cutoff reso filter
constexpr int kSetFirst[] = { 0, 3, 5 }, kSetCount[] = { 3, 2, 3 };
int setOf(int col) { return col < 3 ? 0 : col < 5 ? 1 : 2; }
}  // namespace

RangedAudioParameter* SoundView::column(int slot, int col) const {
    const auto& sp = processor_.params_.slots[size_t(jlimit(0, frond::kSlots - 1, slot))];
    switch (col) {
        case 0: return sp.src;
        case 1: return sp.pitch;
        case 2: return sp.decay;
        case 3: return sp.ctrl;
        case 4: return sp.level;
        case 5: return sp.cutoff;
        case 6: return sp.reso;
        case 7: return sp.ftype;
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
    if (int(enc) > kSetCount[set_]) return;
    const int col = kSetFirst[set_] + int(enc) - 1;
    RangedAudioParameter* p = column(slot_, col);
    if (!p) return;
    const bool fine = enc < 4 && held_[enc];
    static const float coarse[] = { 1.0f, 1.0f, 0.02f, 0.05f, 0.05f, 0.02f, 0.05f, 1.0f };
    static const float fineStep[] = { 1.0f, 0.5f, 0.005f, 0.01f, 0.01f, 0.005f, 0.01f, 1.0f };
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
    if (!v) set_ = std::max(0, set_ - 1);
}

void SoundView::onDownButton(bool v) {
    ssp::BaseEditor::onDownButton(v);
    if (!v) set_ = std::min(2, set_ + 1);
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
    static const char* heads[] = { "source", "pitch", "decay", "ctrl", "level", "cutoff", "reso", "filter" };
    static const int colX[] = { 170, 320, 430, 560, 660, 760, 870, 970 };
    constexpr int kCols = 8, kSampleX = 1080;
    const auto kit = processor_.kitInfo();

    g.setColour(kColour);
    g.setFont(mono(30.0f));
    g.drawText("SOUND", kFx, kFy + 4, 200, 40, Justification::left);
    g.setColour(kDim.brighter(0.4f));
    g.setFont(mono(20.0f));
    g.drawText("kit " + kit.name, 200, kFy + 2, 900, 24, Justification::left, true);

    // header: the three columns on the encoders are lit
    const int y0 = 96, rowH = 34;
    g.setFont(mono(20.0f));
    for (int c = 0; c < kCols; ++c) {
        const bool lit = setOf(c) == set_;
        g.setColour(lit ? kAccent : kDim.brighter(0.3f));
        g.drawText(heads[c] + (lit ? " e" + String(c - kSetFirst[set_] + 2) : String()), colX[c], y0 - 26, 130, 24,
                   Justification::left);
    }
    g.setColour(kDim.brighter(0.3f));
    g.drawText("sample", kSampleX, y0 - 26, 200, 24, Justification::left);

    g.setFont(mono(22.0f));
    for (int s = 0; s < frond::kSlots; ++s) {
        const int y = y0 + s * rowH;
        if (s == slot_) {
            g.setColour(kColour.withAlpha(0.25f));
            g.fillRect(kFx, y, kFw, rowH - 2);
        }
        g.setColour(s == slot_ ? kText : kDim.brighter(0.6f));
        g.drawText(String(s + 1) + " " + roles[s], 20, y, 170, rowH, Justification::centredLeft);
        for (int c = 0; c < kCols; ++c) {
            RangedAudioParameter* p = column(s, c);
            g.setColour(s == slot_ && setOf(c) == set_ ? kText : kDim.brighter(0.6f));
            g.drawText(p ? p->getCurrentValueAsText() : String(), colX[c], y, colX[std::min(c + 1, kCols - 1)] - colX[c] - 6
                       + (c == kCols - 1 ? 100 : 0), rowH, Justification::centredLeft, true);
        }
        g.setColour(kit.sampleNames[s] == "-" || kit.sampleNames[s].isEmpty() ? kDim : kColour);
        g.drawText(kit.sampleNames[s].isEmpty() ? String("-") : kit.sampleNames[s], kSampleX, y, kFx + kFw - kSampleX, rowH,
                   Justification::centredLeft, true);
    }

    g.setColour(kDim.brighter(0.3f));
    g.setFont(mono(18.0f));
    g.drawText("enc 1 slot   enc 2-4 edit (push: fine)   up / down: other columns (cutoff 1 = open)   "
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

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    switch (view_) {
        case V_MAIN: setView(V_KITS); break;
        case V_KITS: kits_->loadSelected(); break;
        case V_MAKE: make_->make(); break;
        default: break;
    }
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    switch (view_) {
        case V_MAIN: setView(V_SETUP); break;
        case V_MAKE: setView(V_KITS); break;
        default: setView(V_MAIN); break;
    }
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
