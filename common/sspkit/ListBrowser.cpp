#include "ListBrowser.h"

using namespace juce;

namespace sspkit {

ListBrowser::ListBrowser(ssp::BaseProcessor* p, String title, Style style)
    : base_type(p), style_(style), title_(std::move(title)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void ListBrowser::editorShown() {
    base_type::editorShown();
    armed_ = -1;
    note_.clear();
    scan();
}

void ListBrowser::drawSoftLabel(Graphics& g, int idx, const String& text, Colour colour, float fontSize) {
    g.setColour(colour);
    g.setFont(Font(FontOptions(fontSize, Font::bold)));
    g.drawText(text, 900 + (idx % 4) * 100, 379 + (idx / 4) * 50, 100, 50, Justification::centred);
}

void ListBrowser::drawEmptyHint(Graphics& g, int y) {
    const String hint = emptyHint();
    if (hint.isEmpty()) return;
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(hint, 26, y, 860, 32, Justification::centredLeft, true);
}

void ListBrowser::move(int delta) {
    if (delta != 0) {
        armed_ = -1;
        note_.clear();
    }
    cursor_.move(delta, count(), [this](int i) { return row(i).header; });
}

void ListBrowser::loadSelected() {
    armed_ = -1;
    if (valid(cursor_.selected)) activate(cursor_.selected);
}

void ListBrowser::deleteSelected() {
    armed_ = -1;
    if (!deletable(cursor_.selected)) return;
    note_ = deleteEntry(cursor_.selected);
    const int keep = cursor_.selected;
    scan();
    cursor_.keep(keep, count());
}

void ListBrowser::onEncoder(unsigned, float v) {
    if (v > 0.01f) move(1);
    else if (v < -0.01f) move(-1);
}

void ListBrowser::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) loadSelected();  // on release
}

void ListBrowser::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void ListBrowser::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void ListBrowser::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (!v && btn == 7 && deletable(cursor_.selected)) {  // DELETE, then SURE?
        if (armed_ == cursor_.selected) deleteSelected();
        else {
            armed_ = cursor_.selected;
            note_.clear();
        }
        return;
    }
    if (!v) armed_ = -1;
    onSoftButton(btn, v);
}

void ListBrowser::drawView(Graphics& g) {
    base_type::drawView(g);
    if (!beforeDraw()) return;

    g.setColour(style_.accent);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText(title_, 20, 36, style_.titleW, 40, Justification::left);
    g.setColour(style_.grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(subtitle(), style_.pathX, 36, style_.pathW, 40, Justification::left, true);

    // list: 9 rows of 32 from y 80 end at 368, above the SSP's button grid
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), style_.rowFont, Font::plain));
    const int rowH = 32, y0 = style_.y0, n = count();
    for (int r = 0; r < ListCursor::kRows; ++r) {
        const int i = cursor_.offset + r;
        if (i >= n) break;
        const Row e = row(i);
        const int y = y0 + r * rowH;
        if (e.header) {
            g.setColour(style_.grey);
            g.setFont(Font(FontOptions(18, Font::plain)));
            g.drawText(e.text, style_.textX, y, style_.listW - 20, rowH, Justification::centredLeft, true);
            continue;
        }
        g.setFont(mono);
        if (i == cursor_.selected) {
            g.setColour(style_.accent);
            g.fillRect(16, y, style_.listW, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(e.colour);
        }
        g.drawText(e.text, style_.textX, y, style_.listW - 20, rowH, Justification::centredLeft, true);
    }
    if (n == fixedEntries()) drawEmptyHint(g, y0 + rowH * n);

    if (valid(cursor_.selected)) drawPreview(g, cursor_.selected);

    drawButtons(g);
    if (deletable(cursor_.selected)) {  // soft button 8, bottom right of the SSP's button grid
        const bool armed = armed_ == cursor_.selected;
        drawSoftLabel(g, 7, armed ? "SURE?" : "DELETE", armed ? Colours::red : Colours::grey);
    }

    // what is loaded / happening, or what DELETE is about to do / did
    Status s = status();
    g.setFont(Font(FontOptions(20, Font::plain)));
    if (armed_ >= 0 && armed_ == cursor_.selected) {
        s = { "push DELETE again to delete " + entryName(armed_) + " for good - any other button keeps it",
              Colours::red };
    } else if (note_.isNotEmpty()) {
        s = { note_, Colours::white };
    }
    g.setColour(s.colour);
    g.drawText(s.text, 20, 440, 860, 30, Justification::centredLeft, true);
}

}  // namespace sspkit
