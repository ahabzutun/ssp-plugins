#include "PluginEditor.h"

#include <map>

#include <cmath>
#include <complex>
#include <cstdio>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "MORPH", "LOOPS", "ROOM", "FILTER", "DEGRADE", "MIDI" };  // DEGRADE: on with its button
constexpr int kPages = 6;
const char* kClockNames[] = { "no clock", "clock in", "MIDI clock" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;
// grid: 4 x 4 cells on the left
constexpr float kGx = 14.0f, kGy = 46.0f, kCellW = 170.0f, kCellH = 72.0f, kGap = 6.0f;
constexpr float kGridW = 4.0f * kCellW + 3.0f * kGap, kGridH = 4.0f * kCellH + 3.0f * kGap;
// room: a circle in the middle
constexpr float kRoomCx = 930.0f, kRoomCy = 198.0f, kRoomR = 128.0f;
// status column on the right
constexpr int kSx = 1110, kSw = kFx + kFw - kSx;

const Colour kColour(0xff6fc3c8);  // keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);
const Colour kQuiet(0xff9aa0a6);

Font mono(float size) {
    // kept per size: a font built fresh for every text costs a typeface lookup by name (~5 % of the
    // screen's time on the SSP, UiProfiler, Dec 2026)
    thread_local std::map<float, Font> fonts;
    auto it = fonts.find(size);
    if (it == fonts.end())
        it = fonts.emplace(size, Font(FontOptions(Font::getDefaultMonospacedFontName(), size, Font::plain))).first;
    return it->second;
}
Font sans(float size, bool bold = false) {
    thread_local std::map<std::pair<float, bool>, Font> fonts;  // kept, as mono()
    auto it = fonts.find({ size, bold });
    if (it == fonts.end()) it = fonts.emplace(std::make_pair(size, bold), Font(FontOptions(size, bold ? Font::bold : Font::plain))).first;
    return it->second;
}

float plain(RangedAudioParameter& p) { return p.convertFrom0to1(p.getValue()); }

}  // namespace

// ================================================================ main view

MainView::MainView(PluginProcessor& p) : ssp::LineParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // one page per row of four encoders; order must match kPageNames
    addParamPage(c(pr.x, 0.02f, 0.002f), c(pr.y, 0.02f, 0.002f), c(pr.spread, 0.02f, 0.005f),
                 c(pr.glide, 0.1f, 0.01f));
    addParamPage(c(pr.speed, 0.05f, 0.01f), c(pr.drift, 0.05f, 0.01f), c(pr.wander, 0.05f, 0.01f),
                 c(pr.level, 0.05f, 0.01f));
    addParamPage(c(pr.rotate, 0.01f, 0.001f), c(pr.width, 0.05f, 0.01f), c(pr.rear, 0.05f, 0.01f),
                 c(pr.sync, 1.0f, 1.0f));
    addParamPage(c(pr.mode, 0.05f, 0.01f), c(pr.cutoff, 0.01f, 0.002f), c(pr.res, 0.05f, 0.01f),
                 c(pr.drive, 0.05f, 0.01f));
    addParamPage(c(pr.codec, 0.05f, 0.01f), c(pr.loss, 0.05f, 0.01f), c(pr.rate, 1.0f, 1.0f),
                 c(pr.dmix, 0.05f, 0.01f));
    addParamPage(c(pr.gridNotes, 1.0f, 1.0f), c(pr.progChange, 1.0f, 1.0f), nullptr, nullptr);

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.hold, kColour, false), b(pr.jump, kAccent, true), b(pr.scatter, kAccent, true),
                  b(pr.filterOn, kColour, false), b(pr.degradeOn, kColour, false), b(pr.prevPack, kColour, true),
                  b(pr.nextPack, kColour, true), nullptr);
}

void MainView::drawGrid(Graphics& g) {
    const auto& e = processor_.engine();
    const auto info = processor_.packInfo();
    for (int k = 0; k < trip::kSlots; ++k) {
        const int col = k % 4, row = k / 4;
        const Rectangle<float> r(kGx + float(col) * (kCellW + kGap), kGy + float(row) * (kCellH + kGap), kCellW, kCellH);
        if (!e.slotFilled(k)) {
            g.setColour(kDim.withAlpha(0.45f));
            g.drawRect(r, 1.0f);
            g.setFont(mono(16.0f));
            g.drawText(String(k + 1), r.reduced(8.0f, 5.0f).toNearestInt(), Justification::topLeft);
            continue;
        }
        const float level = e.slotLevel(k);
        const bool heard = level > 0.02f;
        g.setColour(kColour.withAlpha(0.08f + 0.55f * level));
        g.fillRect(r);
        g.setColour(heard ? kColour : kColour.withAlpha(0.35f));
        g.drawRect(r, heard ? 2.0f : 1.0f);

        // where the loop is: a bar along the bottom with its head
        const float ph = e.slotPhase(k);
        const float bx = r.getX() + 6.0f, bw = r.getWidth() - 12.0f, by = r.getBottom() - 9.0f;
        g.setColour(kText.withAlpha(0.18f));
        g.fillRect(bx, by, bw, 2.0f);
        g.setColour(heard ? kText : kQuiet);
        g.fillRect(bx, by, bw * ph, 2.0f);
        g.fillRect(bx + bw * ph - 1.5f, by - 4.0f, 3.0f, 10.0f);

        g.setFont(mono(15.0f));
        g.setColour(level > 0.6f ? Colours::black.withAlpha(0.7f) : kQuiet);
        g.drawText(String(k + 1), Rectangle<float>(r.getX() + 8.0f, r.getY() + 5.0f, 30.0f, 18.0f).toNearestInt(),
                   Justification::topLeft);
        g.setFont(sans(19.0f));
        g.setColour(level > 0.6f ? Colours::black : kText);
        // as g.drawFittedText(name, area, topLeft, 2, 0.8), with the layout kept until the name changes
        const auto& name = info.slotNames[size_t(k)];
        if (!nameLaid_[size_t(k)] || name != nameText_[size_t(k)]) {
            const auto a = Rectangle<float>(r.getX() + 8.0f, r.getY() + 22.0f, r.getWidth() - 16.0f, 36.0f).toNearestInt();
            nameGlyphs_[size_t(k)].clear();
            if (name.isNotEmpty())
                nameGlyphs_[size_t(k)].addFittedText(sans(19.0f), name, float(a.getX()), float(a.getY()), float(a.getWidth()),
                                                     float(a.getHeight()), Justification::topLeft, 2, 0.8f);
            nameText_[size_t(k)] = name;
            nameLaid_[size_t(k)] = true;
        }
        nameGlyphs_[size_t(k)].draw(g);
    }

    // the cursor (cell centres at 0, 1/3, 2/3, 1) and the square SPREAD reaches: the morph's
    // weights are a tent in x times a tent in y, so they are above zero exactly inside it
    const float cx = kGx + kCellW * 0.5f + e.cursorX() * 3.0f * (kCellW + kGap);
    const float cy = kGy + kCellH * 0.5f + e.cursorY() * 3.0f * (kCellH + kGap);
    const float spread = plain(processor_.params_.spread);
    const float reach = 1.0f + 3.0f * spread;
    const float rx = reach * (kCellW + kGap), ry = reach * (kCellH + kGap);
    if (spread > 0.005f) {
        Graphics::ScopedSaveState s(g);
        g.reduceClipRegion(Rectangle<float>(kGx - 2.0f, kGy - 2.0f, kGridW + 4.0f, kGridH + 4.0f).toNearestInt());
        g.setColour(kAccent.withAlpha(0.07f));
        g.fillRoundedRectangle(cx - rx, cy - ry, 2.0f * rx, 2.0f * ry, 14.0f);
        g.setColour(kAccent.withAlpha(0.45f));
        g.drawRoundedRectangle(cx - rx, cy - ry, 2.0f * rx, 2.0f * ry, 14.0f, 1.5f);
    }
    g.setColour(kAccent);
    g.drawLine(cx - 18.0f, cy, cx + 18.0f, cy, 2.0f);
    g.drawLine(cx, cy - 18.0f, cx, cy + 18.0f, 2.0f);
    g.fillEllipse(cx - 7.0f, cy - 7.0f, 14.0f, 14.0f);
    // the cursor's target, when GLIDE is still taking it there
    const float tx = kGx + kCellW * 0.5f + plain(processor_.params_.x) * 3.0f * (kCellW + kGap);
    const float ty = kGy + kCellH * 0.5f + plain(processor_.params_.y) * 3.0f * (kCellH + kGap);
    if (std::abs(tx - cx) + std::abs(ty - cy) > 6.0f && processor_.params_.hold.getValue() > 0.5f == false) {
        g.setColour(kAccent.withAlpha(0.6f));
        g.drawEllipse(tx - 9.0f, ty - 9.0f, 18.0f, 18.0f, 1.5f);
    }
}

namespace {
Point<float> roomAt(float deg, float radius) {
    const float a = deg * MathConstants<float>::pi / 180.0f;
    return Point<float>(kRoomCx + std::sin(a) * radius, kRoomCy - std::cos(a) * radius);
}
// the room's area on screen: the circle, the speaker names around it
const Rectangle<int> kRoomArea(int(kRoomCx - kRoomR) - 50, kFy, int(2.0f * kRoomR) + 100, 330);
const Rectangle<int> kGridArea(int(kGx) - 2, int(kGy) - 2, int(kGridW) + 4, int(kGridH) + 4);
}  // namespace

void MainView::drawRoom(Graphics& g) {
    drawRoomStill(g);
    drawRoomMoving(g);
}

// what doesn't move: the circles, the speakers
void MainView::drawRoomStill(Graphics& g) {
    auto at = roomAt;
    g.setColour(kDim.withAlpha(0.8f));
    g.drawEllipse(kRoomCx - kRoomR, kRoomCy - kRoomR, 2.0f * kRoomR, 2.0f * kRoomR, 1.5f);
    g.setColour(kDim.withAlpha(0.35f));
    g.drawEllipse(kRoomCx - kRoomR * 0.5f, kRoomCy - kRoomR * 0.5f, kRoomR, kRoomR, 1.0f);

    // speakers at the corners
    g.setFont(mono(17.0f));
    const char* names[4] = { "FL", "FR", "RL", "RR" };
    const float sa[4] = { -45.0f, 45.0f, -135.0f, 135.0f };
    for (int i = 0; i < 4; ++i) {
        const auto p = at(sa[i], kRoomR + 22.0f);
        g.setColour(kQuiet);
        g.drawText(names[i], int(p.x) - 20, int(p.y) - 10, 40, 20, Justification::centred);
        const auto q = at(sa[i], kRoomR);
        g.fillRect(q.x - 4.0f, q.y - 4.0f, 8.0f, 8.0f);
    }
}

// the rotation mark, the sources, the listener
void MainView::drawRoomMoving(Graphics& g) {
    const auto& e = processor_.engine();
    auto at = roomAt;
    // the room's rotation: a mark where "front" has turned to
    const float rot = e.rotation();
    {
        const auto tip = at(rot, kRoomR - 4.0f), l = at(rot - 5.0f, kRoomR - 18.0f), r = at(rot + 5.0f, kRoomR - 18.0f);
        Path tri;
        tri.addTriangle(tip, l, r);
        g.setColour(kAccent.withAlpha(0.8f));
        g.fillPath(tri);
    }

    // sources: each loop's stereo pair (two dots WIDTH apart) at its angle, nearer the middle the more
    // DISTANCE spreads it over all four speakers; the REAR copy mirrored behind, fainter
    const float half = plain(processor_.params_.width) * 90.0f;
    const float rear = plain(processor_.params_.rear);
    for (int pass = 0; pass < 2; ++pass) {  // rear copies first, under the main ones
        for (int k = 0; k < trip::kSlots; ++k) {
            if (!e.slotFilled(k)) continue;
            const float level = e.slotLevel(k);
            const float radius = kRoomR * (0.9f - 0.65f * e.slotDistance(k));
            const float base = e.slotAngle(k) + rot + (pass == 0 ? 180.0f : 0.0f);
            const float alpha = pass == 0 ? 0.6f * rear * (0.25f + 0.75f * level) : 0.25f + 0.75f * level;
            if (alpha < 0.03f) continue;
            const float size = 3.0f + 10.0f * level;
            const auto pl = at(base - half, radius), pr = at(base + half, radius);
            g.setColour(kColour.withAlpha(alpha));
            g.fillEllipse(pl.x - size, pl.y - size, 2.0f * size, 2.0f * size);
            g.fillEllipse(pr.x - size, pr.y - size, 2.0f * size, 2.0f * size);
            if (pass == 1 && level > 0.25f) {  // the cell number of what you hear, just inside its pair
                g.setColour(kText.withAlpha(0.8f));
                g.setFont(mono(14.0f));
                const auto m = at(base, radius - 24.0f);
                g.drawText(String(k + 1), int(m.x) - 14, int(m.y) - 8, 28, 16, Justification::centred);
            }
        }
    }
    g.setColour(kText);
    g.fillEllipse(kRoomCx - 4.0f, kRoomCy - 4.0f, 8.0f, 8.0f);  // the listener, facing up
}

void MainView::drawFilter(Graphics& g, Rectangle<float> r) {
    auto& pr = processor_.params_;
    const bool on = pr.filterOn.getValue() > 0.5f;
    g.setColour(kDim.withAlpha(0.5f));
    g.drawRect(r, 1.0f);
    // 0 dB line
    const float dbTop = 24.0f, dbBottom = -36.0f;
    auto yOf = [&](float db) {
        return r.getY() + (dbTop - jlimit(dbBottom, dbTop, db)) / (dbTop - dbBottom) * r.getHeight();
    };
    g.setColour(kDim.withAlpha(0.4f));
    g.drawHorizontalLine(int(yOf(0.0f)), r.getX(), r.getRight());

    // the analog prototype of the engine's SVF: (wl + wb k s + wh s^2) / (s^2 + k s + 1)
    float wl, wb, wh;
    trip::Svf::modeWeights(plain(pr.mode), wl, wb, wh);
    const float k = 2.0f - 1.96f * plain(pr.res);
    const float fc = 20.0f * std::pow(1000.0f, plain(pr.cutoff));
    Path curve;
    constexpr int kPoints = 96;
    for (int i = 0; i < kPoints; ++i) {
        const float f = 20.0f * std::pow(1000.0f, float(i) / float(kPoints - 1));
        const float w = f / fc;
        const std::complex<float> s(0.0f, w);
        const std::complex<float> h = (wl + wb * k * s + wh * s * s) / (s * s + k * s + 1.0f);
        const float db = 20.0f * std::log10(std::abs(h) + 1e-6f);
        const float x = r.getX() + r.getWidth() * float(i) / float(kPoints - 1);
        if (i == 0) curve.startNewSubPath(x, yOf(db));
        else curve.lineTo(x, yOf(db));
    }
    g.setColour(on ? kColour : kDim);
    g.strokePath(curve, PathStrokeType(on ? 2.0f : 1.0f));
    g.setFont(mono(16.0f));
    g.setColour(on ? kQuiet : kDim);
    g.drawText(on ? pr.mode.getCurrentValueAsText() + "  " + pr.cutoff.getCurrentValueAsText() : String("FILTER OFF"),
               r.reduced(6.0f, 3.0f).toNearestInt(), Justification::topRight);
}

void MainView::drawStatus(Graphics& g) {
    auto& pr = processor_.params_;
    const auto info = processor_.packInfo();
    int y = kFy + 6;
    g.setFont(sans(28.0f, true));
    g.setColour(kText);
    g.drawText(info.name.isEmpty() ? "no pack" : info.name, kSx, y, kSw, 34, Justification::left, true);
    y += 36;
    g.setFont(mono(18.0f));
    g.setColour(kQuiet);
    g.drawText(String(info.loops) + " loops   right shift: PACKS", kSx, y, kSw, 22, Justification::left);
    y += 26;
    if (info.status.isNotEmpty()) {
        g.setColour(info.loading ? kColour : kAccent);
        g.drawFittedText(info.status, kSx, y, kSw, 42, Justification::topLeft, 2);
    }
    y += 46;

    // the room's motion
    const int sync = int(plain(pr.sync) + 0.5f);
    const float rotHz = plain(pr.rotate);
    String motion;
    if (sync == 0) motion = std::abs(rotHz) < 1e-4f ? "room still" : "room turns " + pr.rotate.getCurrentValueAsText();
    else if (std::abs(rotHz) < 1e-4f) motion = "room still (Rotate 0)";
    else
        motion = String(rotHz > 0.0f ? "room turns right, 1 per " : "room turns left, 1 per ") + pr.sync.getCurrentValueAsText();
    g.setColour(kQuiet);
    g.drawText(motion, kSx, y, kSw, 22, Justification::left, true);
    y += 24;
    const int clock = jlimit(0, 2, processor_.activeClock());
    g.setColour(sync > 0 && clock == 0 ? kAccent : kQuiet);
    g.drawText(String(kClockNames[clock]) + (sync > 0 && clock == 0 ? " - turning freely" : ""), kSx, y, kSw, 22,
               Justification::left);
    y += 24;
    String flags;
    if (pr.hold.getValue() > 0.5f) flags << "HOLD  ";
    if (plain(pr.wander) > 0.0f) flags << "WANDER " << pr.wander.getCurrentValueAsText() << "  ";
    const bool degradeKnobs = plain(pr.codec) > 0.001f || plain(pr.loss) > 0.001f || plain(pr.rate) > 0.5f;
    if (degradeKnobs && pr.degradeOn.getValue() > 0.5f) flags << "DEGRADE  ";
    if (degradeKnobs && pr.degradeOn.getValue() <= 0.5f) flags << "DEGRADE BYPASSED (button)  ";
    const uint32_t under = processor_.engine().underruns();
    if (under > 0) flags << "underruns " << int(under);
    g.setColour(kAccent);
    g.drawText(flags, kSx, y, kSw, 22, Justification::left, true);

    drawFilter(g, Rectangle<float>(float(kSx), float(kFy + 212), float(kSw), 82.0f));

    // page
    const int page = std::min(int(paramPage_), kPages - 1);
    g.setFont(sans(24.0f, true));
    g.setColour(kText);
    g.drawText(kPageNames[page], kSx, kFy + kFh - 34, 220, 30, Justification::left);
    for (int i = 0; i < kPages; ++i) {
        g.setColour(i == page ? kColour : kDim);
        g.fillEllipse(float(kSx + 230 + i * 22), float(kFy + kFh - 24), 10.0f, 10.0f);
    }
}

void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    if (!overlay_.active()) {  // otherwise overlay() draws them
        drawGrid(g);
        drawRoom(g);
    }
    drawStatus(g);

    // the SSP only runs modules that are patched: say so instead of looking broken
    const uint32_t blocks = processor_.audioBlocks();
    const double now = Time::getMillisecondCounterHiRes();
    if (blocks != lastBlocks_) {
        lastBlocks_ = blocks;
        lastBlocksChange_ = now;
    }
    if (now - lastBlocksChange_ > 500.0) {
        g.setColour(Colours::black.withAlpha(0.75f));
        g.fillRect(kFx, kFy + 120, kFw, 70);
        g.setColour(kAccent);
        g.setFont(mono(34.0f));
        g.drawText("not running - patch an output", kFx, kFy + 135, kFw, 40, Justification::centred);
    }
}

// Every frame the host asks for, after the gate's image (the last paint, which leaves the grid and
// the room out while this runs) is in its buffer. Both move at about the pace they had (the gate
// painted ~7.4 times a second): drawn on every 2nd frame of the host's ~16, in between the last
// result is shown again. The room's circles and speakers are kept.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    gridPatch_.drawCached(buffer, width, height, kGridArea, 0.0, [](Graphics&) {},
                          [&](Graphics& g) { drawGrid(g); }, 110.0);
    roomPatch_.drawCached(buffer, width, height, kRoomArea, 0.0, [&](Graphics& g) { drawRoomStill(g); },
                          [&](Graphics& g) { drawRoomMoving(g); }, 110.0);
}

// ================================================================ pack browser

namespace {
sspkit::ListBrowser::Style packStyle() {
    sspkit::ListBrowser::Style s;
    s.accent = kColour;
    s.grey = kQuiet;
    s.titleW = 200;
    s.pathX = 150, s.pathW = 900;
    s.rowFont = 24;
    s.y0 = 84;
    s.listW = 620;
    return s;
}
}  // namespace

PackBrowser::PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : sspkit::ListBrowser(&p, "PACKS", packStyle()), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {}

void PackBrowser::scan() {
    paths_.clear();
    paths_.add("#make");
    paths_.add({});  // (no pack)
    paths_.addArray(processor_.packFolders());
    cache_.clear();  // packs may have changed on the card
    cursor_.centre(std::max(1, paths_.indexOf(processor_.packInfo().path)));
}

String PackBrowser::subtitle() const {
    return PluginProcessor::packsRoot() + "    encoder: choose   push / LOAD: load   BACK";
}

sspkit::ListBrowser::Row PackBrowser::row(int i) const {
    const bool isLoaded = paths_[i] == processor_.packInfo().path;
    const String name = i == 0   ? String("+ make a pack from a samples folder")
                        : i == 1 ? String("(no pack)")
                                 : File(paths_[i]).getFileName();
    return { (isLoaded ? "> " : "  ") + name, i == 0 ? kColour : i == 1 ? kQuiet : kText };
}

void PackBrowser::activate(int i) {
    if (i == 0) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadPackAsync(paths_[i]);
    if (onDone_) onDone_();
}

// Deletes the pack folder, but only one directly inside packsRoot(), and not the loaded pack: its
// loops stream from the card while it plays.
String PackBrowser::deleteEntry(int i) {
    const File dir(paths_[i]);
    const File root(PluginProcessor::packsRoot());
    const String name = dir.getFileName();
    if (!dir.isDirectory() || dir.getParentDirectory() != root)
        return "not deleted: " + name + " is not in " + root.getFullPathName();
    if (dir.getFullPathName() == processor_.packInfo().path)
        return "not deleted: " + name + " is loaded - load (no pack) or another pack first";
    if (!dir.deleteRecursively()) return "could not delete " + name;
    fprintf(stderr, "trip: deleted pack %s\n", dir.getFullPathName().toRawUTF8());
    return "deleted " + name;
}

void PackBrowser::drawEmptyHint(Graphics& g, int y) {
    g.setColour(kQuiet);
    g.setFont(sans(20.0f));
    g.drawFittedText("no packs yet: make one from the first line, or on the Mac with trip-pack", 26, y, 600, 60,
                     Justification::topLeft, 2);
}

const PackBrowser::Preview& PackBrowser::preview(const String& path) {
    auto it = cache_.find(path);
    if (it != cache_.end()) return it->second;
    Preview pv;
    trip::Pack pack;
    std::string err;
    if (!trip::readPack(path.toStdString(), pack, err)) {
        pv.error = String(err);
    } else {
        pv.ok = true;
        for (int k = 0; k < trip::kSlots; ++k) {
            const auto& s = pack.slots[size_t(k)];
            if (s.empty()) continue;
            pv.names[size_t(k)] = File(String(s.source.empty() ? s.loop : s.source)).getFileNameWithoutExtension();
            // how long: the WAV header is enough
            if (std::FILE* f = std::fopen((path.toStdString() + "/" + s.loop).c_str(), "rb")) {
                trip::WavInfo w;
                std::string e2;
                if (trip::readWavInfo(f, w, e2) && w.sampleRate > 0) {
                    pv.minutes[size_t(k)] = float(double(w.frames) / w.sampleRate / 60.0);
                    pv.total += pv.minutes[size_t(k)];
                    ++pv.loops;
                } else {
                    pv.names[size_t(k)] = "! " + pv.names[size_t(k)];
                }
                std::fclose(f);
            } else {
                pv.names[size_t(k)] = "! missing " + String(s.loop);
            }
        }
    }
    return cache_[path] = pv;
}

// the selected pack's grid
void PackBrowser::drawPreview(Graphics& g, int i) {
    if (i <= 1) return;
    const Preview& pv = preview(paths_[i]);
    const float px = 680.0f, py = 84.0f, cw = 200.0f, ch = 60.0f, gap = 6.0f;  // ends above the buttons (y 379)
    if (!pv.ok) {
        g.setColour(kAccent);
        g.setFont(sans(22.0f));
        g.drawFittedText(pv.error, int(px), int(py), 800, 60, Justification::topLeft, 2);
        return;
    }
    for (int k = 0; k < trip::kSlots; ++k) {
        const Rectangle<float> r(px + float(k % 4) * (cw + gap), py + float(k / 4) * (ch + gap), cw, ch);
        const bool filled = pv.names[size_t(k)].isNotEmpty();
        g.setColour(filled ? kColour.withAlpha(0.15f) : Colours::transparentBlack);
        g.fillRect(r);
        g.setColour(filled ? kColour.withAlpha(0.6f) : kDim.withAlpha(0.4f));
        g.drawRect(r, 1.0f);
        g.setFont(mono(14.0f));
        g.setColour(kQuiet);
        g.drawText(String(k + 1), r.reduced(6.0f, 4.0f).toNearestInt(), Justification::topLeft);
        if (!filled) continue;
        const float m = pv.minutes[size_t(k)];
        g.drawText(m < 1.0f ? String(int(std::lround(m * 60.0f))) + " s" : String(m, 1) + " min",
                   r.reduced(6.0f, 4.0f).toNearestInt(), Justification::topRight);
        g.setFont(sans(18.0f));
        g.setColour(kText);
        g.drawFittedText(pv.names[size_t(k)], r.reduced(6.0f, 4.0f).withTrimmedTop(16.0f).toNearestInt(),
                         Justification::topLeft, 2, 0.8f);
    }
    g.setFont(mono(18.0f));
    g.setColour(kQuiet);
    g.drawText(String(pv.loops) + " loops, " + String(pv.total, 1) + " min in all", int(px), int(py + 4 * (ch + gap)) - 2,
               820, 22, Justification::left);
}

// ================================================================ make view

namespace {
const String kTop = "/media/BOOT";  // the browser goes no higher
}

MakeView::MakeView(PluginProcessor& p) : ssp::BaseEditor(&p), processor_(p) {
    setSize(1600, 480);
    dir_ = PluginProcessor::samplesRoot();
}

void MakeView::editorShown() {
    ssp::BaseEditor::editorShown();
    if (!File(dir_).isDirectory()) dir_ = PluginProcessor::samplesRoot();
    const String keep = selected_ < entries_.size() ? entries_[selected_] : String();
    scan();
    if (entries_.indexOf(keep) >= 0) move(entries_.indexOf(keep) - selected_);
}

void MakeView::scan() {
    entries_.clear();
    wavsHere_ = PluginProcessor::wavsIn(dir_);
    if (!wavsHere_.isEmpty()) entries_.add("#all");
    if (!picks_.isEmpty()) entries_.add("#clear");
    if (dir_ != kTop && dir_.startsWith(kTop)) entries_.add("..");
    StringArray dirs;
    for (const auto& d : File(dir_).findChildFiles(File::findDirectories, false))
        if (!d.getFileName().startsWithChar('.')) dirs.add(d.getFullPathName());
    dirs.sortNatural();
    entries_.addArray(dirs);
    entries_.addArray(wavsHere_);
    selected_ = 0;
    offset_ = 0;
}

void MakeView::move(int delta) {
    if (entries_.isEmpty()) return;
    selected_ = jlimit(0, entries_.size() - 1, selected_ + delta);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

void MakeView::push() {
    if (selected_ < 0 || selected_ >= entries_.size() || processor_.makeInfo().running) return;
    const String e = entries_[selected_];
    note_.clear();
    auto keepSelection = [&](const String& entry) {  // rescan (the special rows change), stay put
        scan();
        const int i = entries_.indexOf(entry);
        if (i >= 0) {
            selected_ = i;
            offset_ = std::max(0, selected_ - kRows / 2);
        }
    };
    if (e == "#all") {
        int added = 0;
        for (const auto& w : wavsHere_)
            if (!picks_.contains(w) && picks_.size() < trip::kSlots) picks_.add(w), ++added;
        note_ = added < wavsHere_.size() ? "16 cells: not all of them fit" : String();
        keepSelection(e);
    } else if (e == "#clear") {
        picks_.clear();
        keepSelection("..");
    } else if (e == ".." || File(e).isDirectory()) {
        const String came = dir_;
        dir_ = e == ".." ? File(dir_).getParentDirectory().getFullPathName() : e;
        scan();
        if (entries_.indexOf(came) >= 0) {  // going up: land on the folder we came from
            selected_ = entries_.indexOf(came);
            offset_ = std::max(0, selected_ - kRows / 2);
        }
    } else {  // a WAV: pick / unpick
        if (picks_.contains(e)) picks_.removeString(e);
        else if (picks_.size() < trip::kSlots) picks_.add(e);
        else note_ = "16 cells are full: unpick one first";
        keepSelection(e);
    }
}

void MakeView::onEncoder(unsigned enc, float v) {
    const int d = v > 0.01f ? 1 : v < -0.01f ? -1 : 0;
    if (d == 0 || processor_.makeInfo().running) return;
    if (enc == 1) maxMinutes_ = jlimit(0, 20, maxMinutes_ + d);
    else if (enc == 2) xfadeSeconds_ = jlimit(1, 12, xfadeSeconds_ + d);
    else move(d);  // encoders 1 and 4 browse
}

void MakeView::onEncoderSwitch(unsigned enc, bool v) {
    ssp::BaseEditor::onEncoderSwitch(enc, v);
    if (!v) push();  // on release
}

void MakeView::onUpButton(bool v) {
    ssp::BaseEditor::onUpButton(v);
    if (!v && !processor_.makeInfo().running) move(-1);
}

void MakeView::onDownButton(bool v) {
    ssp::BaseEditor::onDownButton(v);
    if (!v && !processor_.makeInfo().running) move(1);
}

// all picks from one folder: that folder's name; else picks-<date>-<time>
String MakeView::packName() const {
    const String folder = File(picks_[0]).getParentDirectory().getFullPathName();
    for (const auto& p : picks_)
        if (File(p).getParentDirectory().getFullPathName() != folder)
            return "picks-" + Time::getCurrentTime().formatted("%y%m%d-%H%M");
    return File(folder).getFileName();
}

void MakeView::makeOrCancel() {
    if (processor_.makeInfo().running) {
        processor_.cancelMake();
        return;
    }
    if (picks_.isEmpty()) {
        note_ = "pick WAVs first: push on a WAV, or on + all WAVs here";
        return;
    }
    processor_.startMake(picks_, packName(), float(maxMinutes_), float(xfadeSeconds_));
    picks_.clear();
    scan();
}

void MakeView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    const auto info = processor_.makeInfo();
    g.setColour(kColour);
    g.setFont(sans(30.0f, true));
    g.drawText("MAKE A PACK", 20, 36, 260, 40, Justification::left);
    g.setColour(kQuiet);
    g.setFont(sans(20.0f));
    g.drawText("turn: choose   push: open folder / pick WAV   enc 2: longest loop   enc 3: crossfade   MAKE: from the picks",
               290, 36, 1220, 40, Justification::left, true);

    // where we are: special rows, folders, WAVs
    const int rowH = 30, y0 = 84, listW = 580;
    g.setFont(mono(18.0f));
    g.setColour(kText);
    g.drawText(dir_, 20, y0 - 6, listW + 20, 24, Justification::left, true);
    g.setFont(mono(21.0f));
    if (entries_.isEmpty()) {
        g.setColour(kQuiet);
        g.drawText("(empty)", 26, y0 + 22, listW, rowH, Justification::centredLeft);
    }
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= entries_.size()) break;
        const int y = y0 + 22 + r * rowH;
        const String e = entries_[i];
        const int pick = picks_.indexOf(e);
        String name;
        Colour col = kText;
        if (e == "#all") name = "+ all WAVs here (" + String(wavsHere_.size()) + ")", col = kColour;
        else if (e == "#clear") name = "x clear picks (" + String(picks_.size()) + ")", col = kAccent;
        else if (e == "..") name = ".. (up)", col = kQuiet;
        else if (File(e).isDirectory()) name = File(e).getFileName() + "/";
        else name = (pick >= 0 ? "[" + String(pick + 1).paddedLeft(' ', 2) + "] " : "     ") + File(e).getFileName(),
             col = pick >= 0 ? kColour : kQuiet.brighter(0.3f);
        if (i == selected_) {
            g.setColour(kColour);
            g.fillRect(16, y, listW, rowH - 2);
            col = Colours::black;
        }
        g.setColour(col);
        g.drawText(name, 26, y, listW - 20, rowH, Justification::centredLeft, true);
    }

    // settings and picks
    const int sx = 640;
    g.setFont(mono(19.0f));
    g.setColour(kText);
    g.drawText("longest loop  " + (maxMinutes_ == 0 ? String("whole recording (8 min read at most)") : String(maxMinutes_) + " min"),
               sx, y0 - 6, 870, 24, Justification::left);
    g.drawText("crossfade     " + String(xfadeSeconds_) + " s", sx, y0 + 18, 870, 24, Justification::left);
    if (note_.isNotEmpty()) {
        g.setColour(kAccent);
        g.drawText(note_, sx, y0 + 42, 870, 24, Justification::left, true);
    }

    const int py = y0 + 70;
    if (info.running || (picks_.isEmpty() && (info.lines.size() > 0 || info.status.isNotEmpty()))) {
        g.setColour(info.running ? kColour : info.status.startsWith("made") ? kColour : kAccent);
        g.drawText(info.status, sx, py, 870, 24, Justification::left, true);
        if (info.running) {
            g.setColour(kDim);
            g.drawRect(sx, py + 30, 850, 16, 1);
            g.setColour(kColour);
            g.fillRect(sx + 2, py + 32, int(846.0f * info.progress), 12);
        } else {
            g.setFont(mono(16.0f));
            g.setColour(kQuiet);
            for (int i = 0; i < std::min(info.lines.size(), 9); ++i)
                g.drawText(info.lines[i], sx, py + 28 + i * 20, 870, 20, Justification::left, true);
        }
        return;
    }
    // the grid the picks make
    g.setColour(picks_.isEmpty() ? kQuiet : kColour);
    g.drawText(picks_.isEmpty() ? String("no picks yet") : String(picks_.size()) + " picked -> pack \"" + packName() + "\"", sx,
               py, 870, 24, Justification::left, true);
    g.setFont(sans(16.0f));
    const float cw = 212.0f, ch = 40.0f, gap = 4.0f, gy = float(py + 30);
    for (int k = 0; k < trip::kSlots; ++k) {
        const Rectangle<float> r(float(sx) + float(k % 4) * (cw + gap), gy + float(k / 4) * (ch + gap), cw, ch);
        g.setColour(k < picks_.size() ? kColour.withAlpha(0.5f) : kDim.withAlpha(0.4f));
        g.drawRect(r, 1.0f);
        if (k < picks_.size()) {
            g.setColour(kText);
            g.drawText(String(k + 1) + " " + File(picks_[k]).getFileNameWithoutExtension(), r.reduced(6.0f, 2.0f).toNearestInt(),
                       Justification::centredLeft, true);
        }
    }
}

// ================================================================ about view

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(sans(34.0f, true));
    g.drawText("trip", kFx + 6, kFy + 10, kFw, 40, Justification::left);
    g.setFont(sans(21.0f));
    g.setColour(kQuiet);
    g.drawMultiLineText(
        "4-channel field recording morpher: 16 endless loops on a 4x4 grid, an X/Y morph through them,\n"
        "a quad room, a filter and a digital degrade (codec, packet loss, sample rate).\n\n"
        "packs: " + PluginProcessor::packsRoot() + "/<name>/pack.trip   (make them on the Mac with trip-pack)\n"
        "MIDI: notes C3 - D#4 jump to the 16 cells, program change n loads pack n\n"
        "outputs: Front L/R, Rear L/R (the room), Mix L/R (a stereo fold-down)\n"
        "diagnostics: touch /tmp/trip-debug -> /tmp/trip-state.txt; crashes -> /media/BOOT/trip/crash.log\n\n"
        "ahabzutun/ssp-plugins - AGPL-3.0 - built on TheTechnobear's SSP framework",
        kFx + 6, kFy + 80, kFw - 12);
}

// ================================================================ editor

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    packs_ = std::make_shared<PackBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_MAKE); });
    about_ = std::make_shared<AboutView>(p);
    make_ = std::make_shared<MakeView>(p);
    addView(main_);
    addView(packs_);
    addView(about_);
    addView(make_);

    leftBtn_.setVisible(false);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    rightShiftBtn_.label(newView == V_MAIN ? "PACKS" : newView == V_PACKS ? "LOAD" : newView == V_MAKE ? "MAKE" : "");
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
    if (view_ == V_MAIN) setView(V_PACKS);
    else if (view_ == V_PACKS) packs_->loadSelected();  // goes back to the main view (or on to MAKE)
    else if (view_ == V_MAKE) make_->makeOrCancel();
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    setView(view_ == V_MAIN ? V_ABOUT : view_ == V_MAKE ? V_PACKS : V_MAIN);
}
