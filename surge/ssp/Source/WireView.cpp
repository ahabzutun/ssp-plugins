#include "WireView.h"

#include <algorithm>
#include <cmath>

using kette::kBoxes;

namespace {

// the top label stays under the SSP's title line (y 0..36)
constexpr float kRingX = 330.0f, kRingY = 250.0f, kRingR = 155.0f, kNodeR = 38.0f;
const Colour kOrange = Colours::orange;
const Colour kDim(0xff5a5a5a);
const Colour kCell(0xff202020);

Point<float> nodePos(int b) {
    const float a = -MathConstants<float>::halfPi + float(b) * MathConstants<float>::twoPi / float(kBoxes);
    return { kRingX + kRingR * std::cos(a), kRingY + kRingR * std::sin(a) };
}

String shortName(const PluginProcessor::KitInfo& info, int b) {
    String s = info.sampleNames[b];
    if (s == "-" || s.isEmpty()) return "test";
    s = s.upToLastOccurrenceOf(".", false, true);
    // drop a leading "3-" / "3_" box prefix, it is shown as the number anyway
    if (s.length() > 2 && s[0] == '1' + b && (s[1] == '-' || s[1] == '_' || s[1] == ' ')) s = s.substring(2);
    return s;
}

int stepOf(float v) {
    return v > 0.01f ? 1 : (v < -0.01f ? -1 : 0);
}

}  // namespace

WireView::WireView(PluginProcessor& p) : base_type(&p), processor_(p) {
    setSize(1600, 480);
    upBtn_.label("TO-");
    downBtn_.label("TO+");
}

// ---- controls ----

void WireView::onEncoder(unsigned enc, float v) {
    const int d = stepOf(v);
    if (!d) return;
    switch (enc) {
        case 0: src_ = (src_ + d + kBoxes) % kBoxes; break;
        case 1: dst_ = (dst_ + d + kBoxes) % kBoxes; break;
        case 2:
            editWire([d](kette::Wire& w) {
                if (!w.on) {  // turning the chance of an off wire starts it from 0 %
                    w.on = true;
                    w.prob = 0.0f;
                }
                w.prob = std::clamp(std::round((w.prob + 0.05f * d) * 20.0f) / 20.0f, 0.0f, 1.0f);
            });
            break;
        case 3:
            if (velocityMode_)
                editWire([d](kette::Wire& w) {
                    w.velocity = std::clamp(std::round((w.velocity + 0.05f * d) * 20.0f) / 20.0f, 0.25f, 1.0f);
                });
            else
                editWire([d](kette::Wire& w) { w.delay = std::clamp(w.delay + d, 0, kette::kMaxDelay); });
            break;
        default:;
    }
}

void WireView::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (v) return;  // act on release
    if (enc == 2)
        editWire([](kette::Wire& w) {
            w.on = !w.on;
            if (w.on && w.prob <= 0.0f) w.prob = 0.5f;
        });
    else if (enc == 3)
        velocityMode_ = !velocityMode_;
}

void WireView::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v && btn < unsigned(kBoxes)) src_ = int(btn);
}

void WireView::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) dst_ = (dst_ + kBoxes - 1) % kBoxes;
}

void WireView::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) dst_ = (dst_ + 1) % kBoxes;
}

// ---- drawing ----

void WireView::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto graph = processor_.graph();
    const auto info = processor_.kitInfo();
    drawRing(g, graph, info);
    drawPanel(g, graph, info);
}

void WireView::drawRing(Graphics& g, const kette::Graph& graph, const PluginProcessor::KitInfo& info) {
    // wires: everything else first (dim), then the from box's wires, then the selected one on top
    auto drawWire = [&](int a, int b, Colour c, bool dashed) {
        const auto& w = graph.wires[a][b];
        const float t = 1.5f + w.prob * 5.0f;
        g.setColour(c);
        if (a == b) {  // self wire: a small loop on the outside of the node
            const auto p = nodePos(a);
            const auto out = (p - Point<float>(kRingX, kRingY)) / kRingR;
            const auto c0 = p + out * (kNodeR + 16.0f);
            g.drawEllipse(c0.x - 16.0f, c0.y - 16.0f, 32.0f, 32.0f, t);
            return;
        }
        const auto pa = nodePos(a), pb = nodePos(b);
        const auto dir = (pb - pa) / pa.getDistanceFrom(pb);
        const Point<float> perp(-dir.y * 7.0f, dir.x * 7.0f);  // A->B and B->A sit side by side
        const Line<float> line(pa + dir * kNodeR + perp, pb - dir * (kNodeR + 2.0f) + perp);
        if (dashed) {
            const float dashes[] = { 8.0f, 6.0f };
            g.drawDashedLine(line, dashes, 2, 2.0f);
        } else {
            g.drawArrow(line, t, 10.0f + t * 2.0f, 14.0f + t);
        }
    };

    for (int a = 0; a < kBoxes; ++a)
        for (int b = 0; b < kBoxes; ++b)
            if (graph.wires[a][b].on && a != src_) drawWire(a, b, kDim, false);
    for (int b = 0; b < kBoxes; ++b)
        if (graph.wires[src_][b].on && b != dst_) drawWire(src_, b, Colours::lightgrey, false);
    drawWire(src_, dst_, kOrange, !graph.wires[src_][dst_].on);

    // delay labels on the from box's wires
    g.setFont(Font(FontOptions(18, Font::plain)));
    for (int b = 0; b < kBoxes; ++b) {
        const auto& w = graph.wires[src_][b];
        if (!w.on || b == src_) continue;
        const auto pa = nodePos(src_), pb = nodePos(b);
        const auto dir = (pb - pa) / pa.getDistanceFrom(pb);
        const auto mid = (pa + pb) * 0.5f + Point<float>(-dir.y, dir.x) * 22.0f;
        g.setColour(b == dst_ ? kOrange : Colours::lightgrey);
        g.drawText("+" + String(w.delay), int(mid.x) - 20, int(mid.y) - 11, 40, 22, Justification::centred);
    }

    // nodes
    const double now = Time::getMillisecondCounterHiRes();
    for (int b = 0; b < kBoxes; ++b) {
        const uint32_t n = processor_.hitCount(b);
        if (n != lastHits_[b]) {
            lastHits_[b] = n;
            flashUntil_[b] = now + 90.0;
        }
        const bool lit = now < flashUntil_[b];
        const auto p = nodePos(b);
        const Rectangle<float> r(p.x - kNodeR, p.y - kNodeR, kNodeR * 2.0f, kNodeR * 2.0f);
        g.setColour(lit ? kOrange : kCell);
        g.fillEllipse(r);
        g.setColour(b == src_ ? kOrange : (b == dst_ ? Colours::white : kDim));
        g.drawEllipse(r, b == src_ || b == dst_ ? 3.0f : 1.5f);
        g.setColour(lit ? Colours::black : Colours::white);
        g.setFont(Font(FontOptions(30, Font::bold)));
        g.drawText(String(b + 1), r.toNearestInt(), Justification::centred);
        if (graph.seeds[b]) {  // has seed steps: it starts chains by itself
            g.setColour(kOrange);
            g.fillEllipse(p.x + kNodeR * 0.55f, p.y - kNodeR * 0.95f, 12.0f, 12.0f);
        }
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(16, Font::plain)));
        const bool below = p.y >= kRingY - 1.0f;
        g.drawText(shortName(info, b), int(p.x) - 60, below ? int(p.y + kNodeR) + 2 : int(p.y - kNodeR) - 22, 120, 20,
                   Justification::centred, true);
    }
}

void WireView::drawPanel(Graphics& g, const kette::Graph& graph, const PluginProcessor::KitInfo& info) {
    // the panel ends at 1520, left of the SSP's menu buttons (x 1529); the title starts right
    // of the SSP's own title line and stops before its version number (x 1505)
    const int x0 = 640, colW = 220, boxW = 110;
    const auto& w = graph.wires[src_][dst_];

    g.setColour(kOrange);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("WIRES", 730, 8, 130, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.drawText(info.name, 860, 8, 370, 40, Justification::left, true);  // ends before the CPU meter (x 1240+)

    // the selected wire in words
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(30, Font::plain)));
    String head = String(src_ + 1) + " " + shortName(info, src_) + "  ->  " + String(dst_ + 1) + " " + shortName(info, dst_);
    g.drawText(head, x0, 56, 880, 40, Justification::left, true);

    // one column per encoder
    struct Col {
        String label, value, hint;
        bool hot;
    } cols[4] = {
        { "E1  FROM", String(src_ + 1), "buttons 1-8", false },
        { "E2  TO", String(dst_ + 1), "up / down", false },
        { "E3  CHANCE", w.on ? String(int(std::round(w.prob * 100.0f))) + " %" : String("off"), "push: on / off", w.on },
        { velocityMode_ ? "E4  VELOCITY" : "E4  DELAY",
          velocityMode_ ? String(int(std::round(w.velocity * 100.0f))) + " %"
                        : (w.delay == 0 ? String("same step") : "+" + String(w.delay) + (w.delay == 1 ? " step" : " steps")),
          velocityMode_ ? "push: delay" : "push: velocity", w.on },
    };
    for (int i = 0; i < 4; ++i) {
        const int x = x0 + i * colW;
        g.setColour(kCell);
        g.fillRect(x, 108, colW - 8, 120);
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(18, Font::plain)));
        g.drawText(cols[i].label, x + 10, 112, colW - 28, 24, Justification::left);
        g.setColour(i >= 2 && !w.on ? Colours::grey : (i >= 2 ? kOrange : Colours::white));
        g.setFont(Font(FontOptions(40, Font::plain)));
        g.drawText(cols[i].value, x + 10, 140, colW - 28, 50, Justification::left, true);
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(16, Font::plain)));
        g.drawText(cols[i].hint, x + 10, 196, colW - 28, 24, Justification::left);
    }

    // everything the from box is wired to
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(18, Font::plain)));
    g.drawText("box " + String(src_ + 1) + " sets off:", x0, 238, 400, 24, Justification::left);
    for (int b = 0; b < kBoxes; ++b) {
        const auto& o = graph.wires[src_][b];
        const int x = x0 + b * boxW, y = 266;
        g.setColour(b == dst_ ? kOrange.withAlpha(0.25f) : kCell);
        g.fillRect(x, y, boxW - 6, 96);
        g.setColour(b == dst_ ? kOrange : Colours::white);
        g.setFont(Font(FontOptions(24, Font::bold)));
        g.drawText(String(b + 1), x + 8, y + 4, 40, 28, Justification::left);
        g.setFont(Font(FontOptions(18, Font::plain)));
        if (o.on) {
            g.drawText(String(int(std::round(o.prob * 100.0f))) + " %", x + 8, y + 34, boxW - 20, 24, Justification::left);
            g.setColour(Colours::grey);
            g.drawText("+" + String(o.delay) + "  v" + String(int(std::round(o.velocity * 100.0f))), x + 8, y + 62, boxW - 16, 24,
                       Justification::left);
        } else {
            g.setColour(kDim);
            g.drawText("-", x + 8, y + 34, boxW - 20, 24, Justification::left);
        }
    }

    // soft-button labels: they pick the from box
    for (int b = 0; b < kBoxes; ++b) {
        const int x = 900 + (b % 4) * 100, y = 379 + (b / 4) * 50;
        g.setColour(b == src_ ? kOrange : kCell);
        g.fillRect(x + 1, y + 1, 98, 48);
        g.setColour(b == src_ ? Colours::black : Colours::white);
        g.setFont(Font(FontOptions(22, Font::plain)));
        g.drawText("FROM " + String(b + 1), x, y, 100, 50, Justification::centred);
    }
}
