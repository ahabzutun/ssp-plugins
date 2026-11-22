#include "PatternBrowser.h"

#include <algorithm>
#include <cstdio>

PatternBrowser::PatternBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onKits)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onKits_(std::move(onKits)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void PatternBrowser::scan(const String& select) {
    entries_.clear();
    Entry save;
    save.name = "+ save what is playing as a new pattern";
    entries_.push_back(save);

    const File root(PluginProcessor::patternsRoot());
    auto files = root.findChildFiles(File::findFiles, false, "*.kette");
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& f : files) {
        if (f.isHidden() || f.getFileName().startsWithChar('.')) continue;
        Entry e;
        e.name = f.getFileNameWithoutExtension();
        e.path = f.getFullPathName();
        e.lines.addLines(f.loadFileAsString());
        e.lines.removeEmptyStrings();
        entries_.push_back(e);
    }

    const String current = select.isNotEmpty() ? select : processor_.patternName();
    selected_ = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].name == current && entries_[size_t(i)].path.isNotEmpty()) selected_ = i;
    offset_ = std::max(0, selected_ - kRows / 2);
}

void PatternBrowser::editorShown() {
    base_type::editorShown();
    armed_ = -1;
    note_.clear();
    scan();
}

void PatternBrowser::move(int delta) {
    if (delta != 0) {
        armed_ = -1;
        note_.clear();
    }
    if (entries_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

bool PatternBrowser::deletable(int i) const {
    return i > 0 && i < int(entries_.size());
}

void PatternBrowser::deleteSelected() {
    armed_ = -1;
    if (!deletable(selected_)) return;
    const File f(entries_[size_t(selected_)].path);
    if (f.getParentDirectory() != File(PluginProcessor::patternsRoot()) || !f.deleteFile()) {
        note_ = "could not delete " + f.getFileName();
        return;
    }
    note_ = "deleted " + f.getFileNameWithoutExtension();
    fprintf(stderr, "surge: deleted pattern %s\n", f.getFullPathName().toRawUTF8());
    const int keep = selected_;
    scan();
    selected_ = std::clamp(keep, 0, int(entries_.size()) - 1);
    if (selected_ < offset_ || selected_ >= offset_ + kRows) offset_ = std::max(0, selected_ - kRows / 2);
}

void PatternBrowser::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v) return;
    if (btn == 0) {
        if (onKits_) onKits_();
        return;
    }
    if (btn != 7) {
        armed_ = -1;
        return;
    }
    if (!deletable(selected_)) return;
    if (armed_ == selected_) deleteSelected();
    else {
        armed_ = selected_;
        note_.clear();
    }
}

void PatternBrowser::loadSelected() {
    armed_ = -1;
    if (selected_ < 0 || selected_ >= int(entries_.size())) return;
    if (selected_ == 0) {  // save: stay here, the new file selected
        const String name = processor_.savePattern();
        note_ = name.isNotEmpty() ? "saved as " + name : "could not save to " + PluginProcessor::patternsRoot();
        scan(name);
        return;
    }
    const String err = processor_.loadPattern(entries_[size_t(selected_)].path);
    if (err.isNotEmpty()) {
        note_ = err;
        return;
    }
    if (onDone_) onDone_();
}

void PatternBrowser::onEncoder(unsigned, float v) {
    if (v > 0.01f) move(1);
    else if (v < -0.01f) move(-1);
}

void PatternBrowser::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) loadSelected();
}

void PatternBrowser::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void PatternBrowser::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void PatternBrowser::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 26, Font::plain));

    g.setColour(Colours::orange);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("PATTERNS", 20, 36, 200, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(PluginProcessor::patternsRoot(), 220, 36, 660, 40, Justification::left, true);

    g.setFont(mono);
    const int rowH = 32, y0 = 80;
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const int y = y0 + r * rowH;
        if (i == selected_) {
            g.setColour(Colours::orange);
            g.fillRect(16, y, 860, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(i == 0 ? Colour(0xff4fb3bf) : Colours::white);
        }
        g.drawText(entries_[size_t(i)].name, 26, y, 840, rowH, Justification::centredLeft, true);
    }
    if (entries_.size() == 1) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no patterns yet - save one with the line above, or copy .kette files here", 26, y0 + rowH, 860, rowH,
                   Justification::centredLeft, true);
    }

    // preview: the file's lines (9 rows from y 80 end at 368, above the button grid)
    if (selected_ > 0 && selected_ < int(entries_.size())) {
        const auto& lines = entries_[size_t(selected_)].lines;
        g.setFont(Font(FontOptions(Font::getDefaultMonospacedFontName(), 18, Font::plain)));
        int row = 0;
        for (int i = 0; i < lines.size() && row < 12; ++i, ++row) {
            const bool comment = lines[i].startsWithChar('#');
            g.setColour(comment ? Colours::grey : Colours::white);
            g.drawText(lines[i], 910, 80 + row * 22, 600, 22, Justification::centredLeft, true);
        }
        if (lines.size() > 12) {
            g.setColour(Colours::grey);
            g.drawText("+ " + String(lines.size() - 12) + " more lines", 910, 80 + 12 * 22, 600, 22, Justification::centredLeft);
        }
    }

    // soft buttons: 1 = KITS, 8 = DELETE / SURE?
    g.setFont(Font(FontOptions(22, Font::bold)));
    g.setColour(Colours::white);
    g.drawText("KITS", 900, 379, 100, 50, Justification::centred);
    if (deletable(selected_)) {
        const bool armed = armed_ == selected_;
        g.setColour(armed ? Colours::red : Colours::grey);
        g.drawText(armed ? "SURE?" : "DELETE", 1200, 429, 100, 50, Justification::centred);
    }

    g.setFont(Font(FontOptions(20, Font::plain)));
    g.setColour(Colours::grey);
    const String current = processor_.patternName();
    String line = current.isNotEmpty() ? "playing: " + current : String("playing: not a saved pattern");
    if (armed_ >= 0 && armed_ == selected_) {
        g.setColour(Colours::red);
        line = "push DELETE again to delete " + entries_[size_t(armed_)].name + " for good - any other button keeps it";
    } else if (note_.isNotEmpty()) {
        g.setColour(Colours::white);
        line = note_;
    }
    g.drawText(line, 20, 440, 860, 30, Justification::centredLeft, true);
}
