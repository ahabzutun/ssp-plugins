#include "BoxView.h"

#include <cmath>

using kette::kBoxes;

namespace {

const Colour kOrange = Colours::orange;
const Colour kCell(0xff202020);
const Colour kDim(0xff5a5a5a);

String shortSample(const PluginProcessor::KitInfo& info, int b) {
    String s = info.sampleNames[b];
    if (s == "-" || s.isEmpty()) return "test sound";
    s = s.upToLastOccurrenceOf(".", false, true);
    if (s.length() > 2 && s[0] == '1' + b && (s[1] == '-' || s[1] == '_' || s[1] == ' ')) s = s.substring(2);
    return s;
}

int pct(float v) {
    return int(std::round(v * 100.0f));
}

String noteName(int n) {
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return String(names[n % 12]) + String(n / 12 - 1);
}

}  // namespace

BoxView::BoxView(PluginProcessor& p) : base_type(&p), processor_(p) {
    setSize(1600, 480);
    upBtn_.label("ROW-");
    downBtn_.label("ROW+");
}

RangedAudioParameter* BoxView::param(int enc) const {
    auto& pr = processor_.params_;
    if (row_ == 0) {
        switch (enc) {
            case 0: return pr.tune[box_];
            case 1: return pr.decay[box_];
            case 2: return pr.level_[box_];
            default: return pr.send[box_];
        }
    }
    if (row_ == 2) return enc == 0 ? pr.io.note[size_t(box_)] : nullptr;
    switch (enc) {
        case 0: return pr.start[box_];
        case 1: return pr.mode[box_];
        case 2: return pr.roll[box_];
        default: return pr.rollType[box_];
    }
}

float BoxView::stepOf(int enc) const {
    if (row_ == 0) return enc == 0 ? 1.0f : 0.05f;
    if (row_ == 2) return 1.0f;
    return enc == 2 ? 0.05f : 1.0f;
}

void BoxView::onEncoder(unsigned enc, float v) {
    const int d = v > 0.01f ? 1 : (v < -0.01f ? -1 : 0);
    auto* p = param(int(enc));
    if (!d || !p) return;
    const auto range = p->getNormalisableRange();
    const float step = stepOf(int(enc));
    float x = PluginProcessor::value(*p) + float(d) * step;
    if (step < 1.0f) x = std::round(x / step) * step;
    PluginProcessor::setValue(*p, std::clamp(x, range.start, range.end));
}

void BoxView::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (v) return;
    if (auto* p = param(int(enc))) p->setValueNotifyingHost(p->getDefaultValue());
}

void BoxView::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v && btn < unsigned(kBoxes)) box_ = int(btn);
}

void BoxView::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) row_ = (row_ + kRows - 1) % kRows;
}

void BoxView::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) row_ = (row_ + 1) % kRows;
}

void BoxView::drawView(Graphics& g) {
    base_type::drawView(g);
    auto& pr = processor_.params_;
    const auto info = processor_.kitInfo();
    const double now = Time::getMillisecondCounterHiRes();
    auto val = [](RangedAudioParameter* p) { return PluginProcessor::value(*p); };
    auto idx = [&](RangedAudioParameter* p) { return int(val(p) + 0.5f); };

    g.setColour(kOrange);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("BOX " + String(box_ + 1), 730, 8, 150, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.drawText(shortSample(info, box_), 880, 8, 350, 40, Justification::left, true);  // ends before the CPU meter (x 1240+)

    // all eight boxes, the chosen one outlined (4 x 150 px from x 16 end at 616)
    for (int b = 0; b < kBoxes; ++b) {
        const uint32_t n = processor_.hitCount(b);
        if (n != lastHits_[b]) {
            lastHits_[b] = n;
            flashUntil_[b] = now + 90.0;
        }
        const bool lit = now < flashUntil_[b];
        const int x = 16 + (b % 4) * 150, y = 60 + (b / 4) * 156;
        g.setColour(lit ? kOrange : kCell);
        g.fillRect(x, y, 144, 150);
        if (b == box_) {
            g.setColour(kOrange);
            g.drawRect(x, y, 144, 150, 3);
        }
        g.setColour(lit ? Colours::black : (b == box_ ? kOrange : Colours::white));
        g.setFont(Font(FontOptions(26, Font::bold)));
        g.drawText(String(b + 1), x + 8, y + 4, 40, 30, Justification::left);
        g.setColour(lit ? Colours::black : Colours::lightgrey);
        g.setFont(Font(FontOptions(16, Font::plain)));
        g.drawText(shortSample(info, b), x + 8, y + 34, 128, 20, Justification::left, true);
        g.setColour(lit ? Colours::black : Colours::grey);
        const int tune = idx(pr.tune[b]);
        const String l1 = (tune ? (tune > 0 ? "+" : "") + String(tune) + " st  " : String()) + "lvl " + String(pct(val(pr.level_[b])));
        const String l2 = kette::startName(idx(pr.start[b])) + String(idx(pr.mode[b]) ? "  pick" : "  split");
        const float roll = val(pr.roll[b]);
        const String l3 = roll > 0.0f ? String(pct(roll)) + "% " + kette::rollName(kette::ROLL_ROLL + idx(pr.rollType[b]))
                                      : String("no rolls");
        const float decay = val(pr.decay[b]);
        const float send = val(pr.send[b]);
        const String l4 = (decay < 0.999f ? "dec " + String(pct(decay)) + "%  " : String())
                          + (send > 0.0f ? "rev " + String(pct(send)) + "%" : String());
        g.drawText(l1, x + 8, y + 58, 130, 20, Justification::left, true);
        g.drawText(l2, x + 8, y + 80, 130, 20, Justification::left, true);
        g.drawText(l3, x + 8, y + 102, 130, 20, Justification::left, true);
        g.drawText(l4, x + 8, y + 124, 130, 20, Justification::left, true);
    }

    // the chosen box: one column per encoder (ends at 1520, left of the SSP's menu at 1529)
    const int x0 = 640, colW = 220;
    struct Col {
        String label, value;
    } cols[4];
    const int b = box_;
    if (row_ == 0) {
        const int tune = idx(pr.tune[b]);
        const float decay = val(pr.decay[b]);
        cols[0] = { "E1  TUNE", tune == 0 ? String("0") : (tune > 0 ? "+" : "") + String(tune) + " st" };
        cols[1] = { "E2  DECAY", decay >= 0.999f ? String("full") : String(pct(decay)) + " %" };
        cols[2] = { "E3  LEVEL", String(pct(val(pr.level_[b]))) + " %" };
        const float send = val(pr.send[b]);
        cols[3] = { "E4  SEND", send > 0.0f ? String(pct(send)) + " %" : String("off") };
    } else if (row_ == 2) {
        cols[0] = { "E1  NOTE", noteName(idx(pr.io.note[size_t(b)])) + "  " + String(idx(pr.io.note[size_t(b)])) };
    } else {
        cols[0] = { "E1  START", kette::startName(idx(pr.start[b])) };
        cols[1] = { "E2  WIRES", idx(pr.mode[b]) ? String("pick one") : String("split") };
        cols[2] = { "E3  ROLLS", String(pct(val(pr.roll[b]))) + " %" };
        cols[3] = { "E4  ROLLS AS", kette::rollName(kette::ROLL_ROLL + idx(pr.rollType[b])) };
    }
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(26, Font::plain)));
    static const char* rowNames[kRows] = { "sound", "behaviour", "midi" };
    g.drawText(rowNames[row_], x0, 60, 300, 36, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(18, Font::plain)));
    g.drawText("up / down: " + String(rowNames[(row_ + kRows - 1) % kRows]) + " / " + rowNames[(row_ + 1) % kRows],
               x0 + 300, 64, 580, 30, Justification::right);
    for (int i = 0; i < 4; ++i) {
        if (cols[i].label.isEmpty()) continue;
        const int x = x0 + i * colW;
        g.setColour(kCell);
        g.fillRect(x, 108, colW - 8, 110);
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(18, Font::plain)));
        g.drawText(cols[i].label, x + 10, 112, colW - 28, 24, Justification::left);
        g.setColour(kOrange);
        g.setFont(Font(FontOptions(36, Font::plain)));
        g.drawText(cols[i].value, x + 10, 142, colW - 28, 50, Justification::left, true);
    }

    // what the settings of this row do
    String help;
    if (row_ == 0) {
        help = "decay below full fades the sound out sooner. send: how much of this box goes to the reverb "
               "all the time (throws send everything). push an encoder: back to the default.";
    } else if (row_ == 2) {
        help = "this note fires the box from MIDI in, and is what notes out sends for it.";
    } else {
        const int start = idx(pr.start[b]);
        help = start == kette::START_PATTERN ? "start: the pattern's own steps for this box. "
               : start == kette::START_OFF   ? "start: only wires, inputs and restarts fire it. "
                                             : String("start: fires by itself on ") + kette::startName(start) + ". ";
        help += idx(pr.mode[b]) ? "pick: one wire each time; what is left over ends the chain here."
                                : "split: every wire rolls, one hit can become several chains.";
    }
    g.setColour(Colours::lightgrey);
    g.setFont(Font(FontOptions(18, Font::plain)));
    g.drawFittedText(help, x0, 228, 870, 50, Justification::topLeft, 2);

    // soft-button labels: they pick the box
    for (int k = 0; k < kBoxes; ++k) {
        const int x = 900 + (k % 4) * 100, y = 379 + (k / 4) * 50;
        g.setColour(k == box_ ? kOrange : kCell);
        g.fillRect(x + 1, y + 1, 98, 48);
        g.setColour(k == box_ ? Colours::black : Colours::white);
        g.setFont(Font(FontOptions(22, Font::plain)));
        g.drawText("BOX " + String(k + 1), x, y, 100, 50, Justification::centred);
    }
}
