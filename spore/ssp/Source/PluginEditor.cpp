#include "PluginEditor.h"

#include <map>

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::LineParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {

const char* kPageNames[] = { "PLAY", "SPECTRUM", "SHAPE", "CHORD", "FILTER", "MAP", "GATE", "PULSE", "CLOCK", "SPACE", "ROOM", "MOD", "OUT", "LIMIT" };
constexpr int kPages = 14;
const char* kFilterShort[] = { "", "LP", "HP", "BP" };
const char* kClockNames[] = { "INT", "CLOCK IN", "MIDI" };
const char* kRateLabels[] = { "1/32", "1/16T", "1/16", "1/8T", "1/8", "1/4T", "1/8.", "1/4", "1/4.", "1/2", "1/1", "2/1" };
const char* kFieldNames[] = { "ROTATE", "ORBIT", "DRIFT", "WAVE", "GYRE" };

// drawing area: under the SSP's title line, above the parameter row (y 379), left of the
// SSP's menu column (x 1530). The screen is 1600 x 480.
constexpr int kFx = 14, kFy = 40, kFw = 1500, kFh = 334;
// the room (left) and the partial bars (right)
constexpr int kRoomW = 1000, kBarsX = kFx + kRoomW + 20, kBarsW = kFx + kFw - kBarsX;
constexpr float kRoomExtent = 1.6f;  // room units shown from the centre to each edge (at Scale <= 1)
constexpr float kBarsTop = float(kFy + 40), kBarsH = float(kFh - 90);
// the moving bars' layer: the bars, the bell, the playhead under them (kBarsTop + kBarsH + 6 .. + 16)
constexpr int kBarsLayerY = kFy + 40, kBarsLayerH = kFh - 90 + 17;

const Colour kColour(0xffd8c070);  // spore ochre; keep in step with the descriptor colour in SSPApi.cpp
const Colour kAccent(0xffff9a1f);
const Colour kText(0xfffafbfb);
const Colour kDim(0xff60656a);
const Colour kGrid(0xff26292c);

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
    auto& pr = processor_.params_;
    auto c = [](RangedAudioParameter& param, float coarse, float fine) {
        return std::make_shared<pcontrol_type>(param, coarse, fine, kColour);
    };
    // one page per row of four encoders; order must match kPageNames
    addParamPage(c(pr.pitch, 1.0f, 1.0f), c(pr.fine, 5.0f, 1.0f), c(pr.time, 0.05f, 0.01f), c(pr.position, 0.02f, 0.002f));
    addParamPage(c(pr.tilt, 0.5f, 0.1f), c(pr.oddEven, 0.05f, 0.01f), c(pr.count, 1.0f, 1.0f), c(pr.stretch, 0.05f, 0.01f));
    addParamPage(c(pr.formant, 0.1f, 0.01f), c(pr.shift, 0.05f, 0.01f), c(pr.contrast, 0.05f, 0.01f), c(pr.blur, 0.05f, 0.01f));
    addParamPage(c(pr.chord, 0.05f, 0.01f), c(pr.chordType, 1.0f, 1.0f), c(pr.chordMode, 1.0f, 1.0f), c(pr.chordRoot, 1.0f, 1.0f));
    addParamPage(c(pr.filtMode, 1.0f, 1.0f), c(pr.cutoff, 0.1f, 0.01f), c(pr.slope, 6.0f, 6.0f), c(pr.reso, 0.05f, 0.01f));
    addParamPage(c(pr.loop, 1.0f, 1.0f), c(pr.slew, 0.05f, 0.01f), c(pr.skew, 0.05f, 0.01f), c(pr.noise, 0.02f, 0.005f));
    addParamPage(c(pr.attack, 0.05f, 0.005f), c(pr.decay, 0.1f, 0.01f), c(pr.spread, 0.05f, 0.01f), c(pr.lpg, 1.0f, 1.0f));
    addParamPage(c(pr.pulseAmount, 0.05f, 0.01f), c(pr.center, 0.02f, 0.01f), c(pr.width, 0.02f, 0.01f), c(pr.rate, 1.0f, 1.0f));
    addParamPage(c(pr.bpm, 5.0f, 1.0f), c(pr.midiClk, 1.0f, 1.0f), c(pr.clockIn, 1.0f, 1.0f), c(pr.notes, 1.0f, 1.0f));
    addParamPage(c(pr.field, 1.0f, 1.0f), c(pr.speed, 0.02f, 0.002f), c(pr.theta, 5.0f, 1.0f), c(pr.scale, 0.05f, 0.01f));
    addParamPage(c(pr.home, 1.0f, 1.0f), c(pr.distance, 0.05f, 0.01f), c(pr.doppler, 0.05f, 0.01f), c(pr.air, 0.05f, 0.01f));
    addParamPage(c(pr.modMode, 1.0f, 1.0f), c(pr.ratio, 0.25f, 0.01f), c(pr.index, 0.02f, 0.01f), c(pr.shimmer, 0.05f, 0.01f));
    addParamPage(c(pr.level, 0.05f, 0.01f), c(pr.drive, 0.05f, 0.01f), c(pr.seed, 1.0f, 1.0f), c(pr.image, 0.05f, 0.01f));
    addParamPage(c(pr.limiter, 1.0f, 1.0f), c(pr.ceiling, 1.0f, 0.5f), nullptr, nullptr);

    auto b = [](RangedAudioParameter& param, Colour col, bool momentary) {
        return std::make_shared<bcontrol_type>(param, 24, col, Colours::black, momentary);
    };
    addButtonPage(b(pr.gateBtn, kColour, true), b(pr.hold, kAccent, false), b(pr.reset, kColour, true),
                  b(pr.freeze, kAccent, false), b(pr.quad, kAccent, false), b(pr.pulse, kAccent, false), b(pr.saveBtn, kColour, true), nullptr);
}

// The software paint: the room's frame and speakers, all text, the parameters. While overlay() runs
// (every frame, the main view shown on the SSP) the moving parts are left to it and this paint is
// gated to 100 ms; otherwise (just opened, the screen tool) it draws them too.
void MainView::drawView(Graphics& g) {
    ssp::LineParamEditor::drawView(g);
    processor_.uiSnapshot(snap_);
    const bool live = overlayActive();
    const auto map = processor_.mapInfo();

    // ---- room: listener in the middle, speakers at (+-1, +-1), front at the top ----
    // Scale above 1 spreads partials beyond the speakers: zoom out so they stay in view
    const Room room = roomGeometry();
    const float extent = room.extent, cx = room.cx, cy = room.cy, sx = room.sx, sy = room.sy;
    g.saveState();
    g.reduceClipRegion(kFx, kFy, kRoomW, kFh);  // trails and pulse rings stay inside the room
    g.setColour(kGrid);
    g.drawRect(float(kFx), float(kFy), float(kRoomW), float(kFh), 1.0f);
    g.drawLine(cx - 10, cy, cx + 10, cy, 1.5f);
    g.drawLine(cx, cy - 10, cx, cy + 10, 1.5f);
    for (int k = 0; k < 4; ++k) {
        if (!snap_.quad && k >= 2) continue;
        const float x = (k & 1) ? 1.0f : -1.0f, y = (k & 2) ? -1.0f : 1.0f;
        const float px = cx + x * sx, py = cy - y * sy;
        g.setColour(kDim);
        g.fillRect(px - 7, py - 7, 14.0f, 14.0f);
        g.setFont(mono(18.0f));
        g.drawText(String(k + 1), int(px) + (x < 0 ? -34 : 14), int(py) - 10, 20, 20, Justification::centred);
    }
    if (!live) drawRoomMoving(g, snap_, nullptr);
    g.restoreState();

    // ---- partial bars (lane 1 left .. 64 right), playhead along the bottom: moving ----
    g.setColour(kGrid);
    g.drawLine(float(kBarsX), kBarsTop + kBarsH + 1.0f, float(kBarsX + kBarsW), kBarsTop + kBarsH + 1.0f, 1.0f);
    if (!live) drawBarsMoving(g, snap_);

    // ---- text: page, map, field / outputs, CPU ----
    g.setFont(mono(24.0f));
    g.setColour(kText);
    const int page = jlimit(0, kPages - 1, int(paramPage_));
    g.drawText(String(kPageNames[page]) + " " + String(page + 1) + "/" + String(kPages), kFx + 10, kFy + 6, 300, 28,
               Justification::left);
    const int field = jlimit(0, 4, int(processor_.params_.field.convertFrom0to1(processor_.params_.field.getValue()) + 0.5f));
    g.drawText(String(kFieldNames[field]) + (snap_.quad ? "  QUAD" : "  STEREO"), kFx + kRoomW - 410, kFy + 6, 400, 28,
               Justification::right);
    // FREEZE (the sound stands still) and STILL (the partials stop moving), in the accent colour
    String held;
    if (snap_.frozen) held << "FREEZE  ";  // the button or the Freeze input
    if (processor_.params_.freeze.getValue() > 0.5f) held << "STILL";
    if (held.isNotEmpty()) {
        g.setColour(kAccent);
        g.drawText(held.trim(), kFx + 330, kFy + 6, 300, 28, Justification::left);
        g.setColour(kText);
    }
    if (snap_.chord > 0.005f) {  // the chord and how far into it
        g.setColour(kColour);
        g.setFont(mono(20.0f));
        g.drawText("CHORD " + String(spore::chordName(snap_.chordType)).toUpperCase() + (snap_.chordSplit ? " SPLIT " : " SNAP ") +
                       String(int(snap_.chord * 100.0f + 0.5f)) + "%",
                   kFx + 10, kFy + 34, 500, 26, Justification::left);
        g.setFont(mono(24.0f));
    }
    if (snap_.limiterDb < -0.5f) {  // the limiter is working: how much
        g.setColour(snap_.limiterDb < -6.0f ? kAccent : kColour);
        g.setFont(mono(20.0f));
        g.drawText("LIMIT " + String(snap_.limiterDb, 1) + " dB", kFx + kRoomW - 310, kFy + kFh - 32, 300, 26,
                   Justification::right);
        g.setFont(mono(24.0f));
    }
    if (snap_.filter > 0) {  // the filter and where its cutoff sits now
        const float hz = snap_.cutoffHz;
        g.setColour(kColour);
        g.drawText(String(kFilterShort[jlimit(0, 3, snap_.filter)]) + " " +
                       (hz >= 1000.0f ? String(hz / 1000.0f, 1) + " kHz" : String(int(hz)) + " Hz"),
                   kBarsX, kFy + 6, kBarsW, 28, Justification::right);
    }
    if (snap_.pulses) {
        auto& rp = processor_.params_.rate;
        const int rate = jlimit(0, 11, int(rp.convertFrom0to1(rp.getValue()) + 0.5f));
        g.setColour(kAccent);
        const bool stopped = processor_.activeClock() == PluginProcessor::CLK_MIDI && processor_.midiStopped();
        g.drawText("PULSE " + String(kRateLabels[rate]) + "  " + kClockNames[int(processor_.activeClock())] + (stopped ? " STOPPED" : ""), kBarsX,
                   kFy + 6, kBarsW, 28, Justification::left);
    }
    g.setColour(kColour);
    g.drawText(map.name.toUpperCase() + "  " + String(map.lanes) + " partials  " + String(map.seconds, 1) + " s",
               kBarsX, kFy + kFh - 34, kBarsW, 28, Justification::left);
    g.setColour(kDim.brighter(0.5f));
    g.setFont(mono(20.0f));
    const String saved = processor_.saveStatus();
    const String status = saved.isNotEmpty() ? saved : map.loading ? map.status : map.status.isNotEmpty() ? map.status : "cpu " + String(processor_.cpuLoad() * 100.0f, 0) + "%";
    g.drawText(status, kFx + 10, kFy + kFh - 32, kRoomW - 20, 26, Justification::left);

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
        g.drawText("not running - patch Out 1 / Out 2", kFx, kFy + 60, kRoomW, 40, Justification::centred);
    }
}

MainView::Room MainView::roomGeometry() const {
    // Scale above 1 spreads partials beyond the speakers: zoom out so they stay in view
    auto& scaleP = processor_.params_.scale;
    Room r;
    r.extent = kRoomExtent * std::max(1.0f, scaleP.convertFrom0to1(scaleP.getValue()));
    r.cx = kFx + kRoomW * 0.5f, r.cy = kFy + kFh * 0.5f;
    r.sx = kRoomW * 0.5f / r.extent, r.sy = kFh * 0.5f / r.extent;
    return r;
}

// The partials in the room: fading trails, dots, pulse rings. Moves one trail step per call.
// dirty (if given): grows to everything drawn.
void MainView::drawRoomMoving(Graphics& g, const PluginProcessor::Snapshot& s, Rectangle<float>* dirty) {
    const Room room = roomGeometry();
    const float extent = room.extent, cx = room.cx, cy = room.cy, sx = room.sx, sy = room.sy;
    auto mark = [&](float x0, float y0, float x1, float y1, float pad) {
        if (dirty) *dirty = dirty->getUnion(Rectangle<float>::leftTopRightBottom(std::min(x0, x1) - pad, std::min(y0, y1) - pad,
                                                                                  std::max(x0, x1) + pad, std::max(y0, y1) + pad));
    };
    float maxAmp = 1e-4f;
    for (const auto& l : s.lanes) maxAmp = std::max(maxAmp, l.amp);
    trailHead_ = (trailHead_ + 1) % kTrail;
    for (int i = 0; i < spore::kLanes; ++i) {
        const auto& l = s.lanes[size_t(i)];
        const float px = cx + jlimit(-extent, extent, l.x) * sx;
        const float py = cy - jlimit(-extent, extent, l.y) * sy;
        auto& tr = trail_[size_t(i)];
        if (!trailOn_[size_t(i)]) tr.fill({ px, py });  // first sight: no streak from the corner
        tr[size_t(trailHead_)] = { px, py };
        const bool sounding = l.amp > 1e-5f;
        trailOn_[size_t(i)] = sounding;
        if (!sounding) continue;
        const float a = std::sqrt(l.amp / maxAmp);  // 0..1
        const Colour col = kColour.interpolatedWith(kText, jlimit(0.0f, 1.0f, l.noise));
        // trail: oldest faintest
        for (int k = 1; k < kTrail; ++k) {
            const auto& p0 = tr[size_t((trailHead_ + k) % kTrail)];
            const auto& p1 = tr[size_t((trailHead_ + k + 1) % kTrail)];
            g.setColour(col.withAlpha(0.25f * a * float(k) / kTrail));
            g.drawLine(p0.x, p0.y, p1.x, p1.y, 1.0f + 2.0f * a);
            mark(p0.x, p0.y, p1.x, p1.y, 3.0f);
        }
        const float r = 3.0f + 9.0f * a;
        g.setColour(col.withAlpha(0.35f + 0.65f * a));
        g.fillEllipse(px - r, py - r, 2 * r, 2 * r);
        mark(px, py, px, py, r + 1.0f);
        if (l.pulse > 0.05f) {  // a pulse: a ring that widens as it fades
            const float rr = r + 4.0f + 18.0f * (1.0f - l.pulse);
            g.setColour(kAccent.withAlpha(l.pulse));
            g.drawEllipse(px - rr, py - rr, 2 * rr, 2 * rr, 2.0f);
            mark(px, py, px, py, rr + 2.0f);
        }
    }

}

// The partial bars, the frozen outlines, the pulse bell, the playhead.
void MainView::drawBarsMoving(Graphics& g, const PluginProcessor::Snapshot& s) {
    const float bw = float(kBarsW) / spore::kLanes;
    const float barsTop = kBarsTop, barsH = kBarsH;
    float maxAmp = 1e-4f;
    for (const auto& l : s.lanes) maxAmp = std::max(maxAmp, l.amp);
    for (int i = 0; i < spore::kLanes; ++i) {
        const auto& l = s.lanes[size_t(i)];
        const float a = jlimit(0.0f, 1.0f, std::sqrt(l.amp / maxAmp));
        const float h = a * barsH;
        g.setColour(l.pulse > 0.05f ? kColour.interpolatedWith(kAccent, l.pulse)
                                    : kColour.interpolatedWith(kText, jlimit(0.0f, 1.0f, l.noise)));
        if (h > 0.5f) g.fillRect(kBarsX + i * bw + 1.0f, barsTop + barsH - h, std::max(1.0f, bw - 2.0f), h);
    }
    if (s.frozen) {  // the frozen spectrum: still outlines; the filled bars show how it sounds now
        float fzMax = 1e-6f;
        for (float a : s.fzA) fzMax = std::max(fzMax, a);
        g.setColour(kText.withAlpha(0.5f));
        for (int i = 0; i < spore::kLanes; ++i) {
            const float h = std::sqrt(s.fzA[size_t(i)] / fzMax) * barsH;
            if (h > 0.5f) g.drawRect(kBarsX + i * bw + 1.0f, barsTop + barsH - h, std::max(1.0f, bw - 2.0f), h, 1.0f);
        }
    }
    if (s.pulses) {  // the pulse probability bell over the bars
        Path bell;
        for (int i = 0; i < spore::kLanes; ++i) {
            const float x = kBarsX + (i + 0.5f) * bw, y = barsTop + barsH - s.chance[size_t(i)] * barsH;
            if (i == 0) bell.startNewSubPath(x, y);
            else bell.lineTo(x, y);
        }
        g.setColour(kAccent.withAlpha(0.8f));
        g.strokePath(bell, PathStrokeType(2.0f));
    }
    if (s.duration > 0.0f && !s.frozen) {  // frozen: no playhead
        const float u = std::fmod(std::max(0.0f, s.playhead), s.duration) / s.duration;
        g.setColour(s.gate ? kAccent : kDim);
        g.fillRect(kBarsX + u * (kBarsW - 4), barsTop + barsH + 6.0f, 4.0f, 10.0f);
    }

}

bool MainView::overlayActive() const {
    return Time::getMillisecondCounterHiRes() - lastOverlay_ < 500.0;
}

namespace {
// layer (premultiplied ARGB: B G R A in memory, as the host's buffer) over buffer at (x0, y0)
void blendLayer(const Image& layer, Rectangle<int> area, int x0, int y0, unsigned char* buffer, int width) {
    if (area.isEmpty()) return;
    const Image::BitmapData bd(layer, Image::BitmapData::readOnly);
    for (int y = area.getY(); y < area.getBottom(); ++y) {
        const uint8_t* src = bd.getPixelPointer(area.getX(), y);
        uint8_t* d = buffer + (size_t(y0 + y) * size_t(width) + size_t(x0 + area.getX())) * 4;
        for (int x = area.getWidth(); x > 0; --x, src += 4, d += 4) {
            const unsigned a = src[3];
            if (a == 0) continue;
            const unsigned k = 255 - a;
            d[0] = uint8_t(src[0] + (d[0] * k + 127) / 255);
            d[1] = uint8_t(src[1] + (d[1] * k + 127) / 255);
            d[2] = uint8_t(src[2] + (d[2] * k + 127) / 255);
        }
    }
}
}  // namespace

// Every frame the host asks for (~17 a second), after the editor image is in the host's buffer
// (painted or the gate's copy of the last paint, which holds no moving parts while this runs): the
// moving parts drawn into two transparent layers and blended in. The room's layer is cleared and
// blended only where the last and this frame drew.
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!buffer || width != 1600 || height != 480) return;
    // not running: nothing moves, and the software paint says so across the room
    if (processor_.cpuMeter().idle()) {
        lastOverlay_ = -1e9;
        return;
    }
    if (!overlayActive()) {  // first frame: the paint under this still holds the moving parts
        lastOverlay_ = Time::getMillisecondCounterHiRes();
        repaintNow_ = true;
        return;
    }
    const double t0 = Time::getMillisecondCounterHiRes();
    lastOverlay_ = t0;
    processor_.uiSnapshot(live_);
    if (room_.isNull()) {
        room_ = Image(Image::ARGB, kRoomW, kFh, true, SoftwareImageType());
        bars_ = Image(Image::ARGB, kBarsW, kBarsLayerH, true, SoftwareImageType());
    }
    room_.clear(roomDirty_);
    Rectangle<float> drawn;
    {
        Graphics g(room_);
        g.setOrigin(-kFx, -kFy);
        drawRoomMoving(g, live_, &drawn);
    }
    const auto now = drawn.translated(-float(kFx), -float(kFy)).getSmallestIntegerContainer().expanded(2)
                         .getIntersection(room_.getBounds());
    blendLayer(room_, now.getUnion(roomDirty_).getIntersection(room_.getBounds()), kFx, kFy, buffer, width);
    roomDirty_ = now;
    bars_.clear(bars_.getBounds());
    {
        Graphics g(bars_);
        g.setOrigin(-kBarsX, -kBarsLayerY);
        drawBarsMoving(g, live_);
    }
    blendLayer(bars_, bars_.getBounds(), kBarsX, kBarsLayerY, buffer, width);
    processor_.reportOverlay(float(Time::getMillisecondCounterHiRes() - t0));
    sspkit::frameStats().overlays.fetch_add(1, std::memory_order_relaxed);
}

// ---- about view ----

AboutView::AboutView(PluginProcessor& p) : ssp::BaseEditor(&p) {
}

void AboutView::drawView(Graphics& g) {
    ssp::BaseEditor::drawView(g);
    g.setColour(kText);
    g.setFont(mono(30.0f));
    g.drawText("spore", kFx, kFy + 20, kFw, 40, Justification::left);
    g.setFont(mono(22.0f));
    g.setColour(kDim.brighter(0.6f));
    g.drawMultiLineText(
        "spectral-spatial voice: 64 partials moving through a quad room\n\n"
        "inspired by Sumu by Madrona Labs (madronalabs.com) - an original design, no Sumu code\n"
        "maps: .utu files (e.g. from Vutu) in " + PluginProcessor::mapsRoot() + "\n\n"
        "ahabzutun/ssp-plugins - AGPL-3.0\nbuilt on TheTechnobear's SSP framework",
        kFx, kFy + 100, kFw);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    maps_ = std::make_shared<MapBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_MAKE); });
    make_ = std::make_shared<MakeView>(p, [this] { setView(V_MAIN); });
    about_ = std::make_shared<AboutView>(p);
    addView(main_);  // order = V_MAIN, V_MAPS, V_MAKE, V_ABOUT
    addView(maps_);
    addView(make_);
    addView(about_);

    leftBtn_.setVisible(false);
    rightBtn_.setVisible(false);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    switch (newView) {
        case V_MAIN:
            rightShiftBtn_.label("MAPS");
            leftShiftBtn_.label("ABOUT");
            break;
        case V_MAPS:
            rightShiftBtn_.label("LOAD");
            leftShiftBtn_.label("BACK");
            break;
        case V_MAKE:
            rightShiftBtn_.label("MAKE");
            leftShiftBtn_.label("BACK");
            break;
        default:
            rightShiftBtn_.label("BACK");
            leftShiftBtn_.label("");
            break;
    }
    leftShiftBtn_.setVisible(newView != V_ABOUT);
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);  // button highlight only
    if (!shift_.right(v)) return;  // act on a lone release
    switch (view_) {
        case V_MAIN: setView(V_MAPS); break;
        case V_MAPS: maps_->loadSelected(); break;  // goes back to main (or on to the maker)
        case V_MAKE: make_->make(); break;          // goes back to main once the map is made
        default: setView(V_MAIN); break;
    }
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    switch (view_) {
        case V_MAIN: setView(V_ABOUT); break;
        case V_MAPS: setView(V_MAIN); break;
        case V_MAKE: setView(V_MAPS); break;
        default: break;
    }
}
