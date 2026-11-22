#include "KitBrowser.h"

#include <algorithm>
#include <cstdio>

KitBrowser::KitBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake,
                       std::function<void()> onPatterns)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)), onPatterns_(std::move(onPatterns)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void KitBrowser::scan() {
    entries_.clear();
    Entry none;
    none.name = "(test sounds)";
    entries_.push_back(none);
    Entry make;
    make.name = "+ new kit from samples ...";
    make.make = true;
    entries_.push_back(make);

    const File root(PluginProcessor::kitsRoot());
    auto dirs = root.findChildFiles(File::findDirectories, false, "*");
    std::sort(dirs.begin(), dirs.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& d : dirs) {
        if (d.isHidden() || d.getFileName().startsWithChar('.')) continue;
        Entry e;
        e.name = d.getFileName();
        e.path = d.getFullPathName();
        std::vector<std::string> names;
        for (const auto& f : d.findChildFiles(File::findFiles, false, "*")) names.push_back(f.getFileName().toStdString());
        e.boxes = kette::assignKitFiles(names);
        entries_.push_back(e);
    }

    // start on the kit that is loaded now
    const String current = processor_.kitInfo().path;
    selected_ = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[i].path == current) selected_ = i;
    offset_ = std::max(0, selected_ - kRows / 2);
}

void KitBrowser::editorShown() {
    base_type::editorShown();
    armed_ = -1;
    note_.clear();
    scan();
}

void KitBrowser::move(int delta) {
    if (delta != 0) {
        armed_ = -1;
        note_.clear();
    }
    if (entries_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

bool KitBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty() && !entries_[size_t(i)].make;
}

// Deletes the selected kit folder, but only one directly inside kitsRoot().
void KitBrowser::deleteSelected() {
    armed_ = -1;
    if (!deletable(selected_)) return;
    const File dir(entries_[size_t(selected_)].path);
    const File root(PluginProcessor::kitsRoot());
    const String name = dir.getFileName();
    if (!dir.isDirectory() || dir.getParentDirectory() != root) {
        note_ = "not deleted: " + name + " is not in " + root.getFullPathName();
        return;
    }
    const bool loaded = processor_.kitInfo().path == dir.getFullPathName();
    if (dir.deleteRecursively()) {
        note_ = "deleted " + name + (loaded ? " (it stays loaded until you load another)" : "");
        fprintf(stderr, "surge: deleted kit %s\n", dir.getFullPathName().toRawUTF8());
    } else {
        note_ = "could not delete " + name;
    }
    const int keep = selected_;
    scan();
    selected_ = std::clamp(keep, 0, int(entries_.size()) - 1);
    offset_ = std::clamp(offset_, 0, std::max(0, selected_));
    if (selected_ < offset_ || selected_ >= offset_ + kRows) offset_ = std::max(0, selected_ - kRows / 2);
}

void KitBrowser::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v) return;  // act on release
    if (btn == 0) {
        if (onPatterns_) onPatterns_();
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

void KitBrowser::loadSelected() {
    armed_ = -1;
    if (selected_ >= 0 && selected_ < int(entries_.size()) && entries_[selected_].make) {
        if (onMake_) onMake_();
        return;
    }
    if (selected_ >= 0 && selected_ < int(entries_.size())) processor_.loadKitAsync(entries_[selected_].path);
    if (onDone_) onDone_();
}

void KitBrowser::onEncoder(unsigned, float v) {
    if (v > 0.01f) move(1);
    else if (v < -0.01f) move(-1);
}

void KitBrowser::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) loadSelected();  // on release
}

void KitBrowser::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void KitBrowser::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void KitBrowser::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 26, Font::plain));

    g.setColour(Colours::orange);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("KITS", 20, 36, 200, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(PluginProcessor::kitsRoot(), 140, 36, 740, 40, Justification::left, true);

    // list
    g.setFont(mono);
    const int rowH = 32, y0 = 80;  // 9 rows end at 368, above the SSP's button grid
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const int y = y0 + r * rowH;
        if (i == selected_) {
            g.setColour(Colours::orange);
            g.fillRect(16, y, 860, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(entries_[i].make ? Colour(0xff4fb3bf) : Colours::white);
        }
        g.drawText(entries_[i].name, 26, y, 840, rowH, Justification::centredLeft, true);
    }
    if (entries_.size() == 2) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no kits yet - pick the line above to make one from WAVs in " + PluginProcessor::samplesRoot(), 26, y0 + rowH * 2,
                   860, rowH, Justification::centredLeft, true);
    }

    // preview: which file would go to which box
    if (selected_ >= 0 && selected_ < int(entries_.size()) && !entries_[selected_].make) {
        const auto& e = entries_[selected_];
        g.setFont(Font(FontOptions(22, Font::plain)));
        for (int b = 0; b < kette::kBoxes; ++b) {
            const int y = 80 + b * 34;  // 8 rows end at 350
            g.setColour(Colours::orange);
            g.drawText(String(b + 1), 910, y, 40, 32, Justification::centredLeft);
            const bool has = !e.boxes[b].empty();
            g.setColour(has ? Colours::white : Colours::grey);
            g.drawText(has ? String(e.boxes[b]) : String("test sound"), 950, y, 560, 32, Justification::centredLeft, true);
        }
    }

    // soft button 1: PATTERNS; soft button 8 (bottom right of the SSP's button grid): DELETE, then SURE?
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(20, Font::bold)));
    g.drawText("PATTERNS", 900, 379, 100, 50, Justification::centred);
    if (deletable(selected_)) {
        const bool armed = armed_ == selected_;
        g.setColour(armed ? Colours::red : Colours::grey);
        g.setFont(Font(FontOptions(22, Font::bold)));
        g.drawText(armed ? "SURE?" : "DELETE", 1200, 429, 100, 50, Justification::centred);
    }

    // what is loaded now, or what DELETE is about to do / did
    const auto info = processor_.kitInfo();
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.setColour(Colours::grey);
    String line = "loaded: " + info.name;
    if (info.loading) line = info.status;
    else if (info.status.isNotEmpty()) line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    if (armed_ >= 0 && armed_ == selected_) {
        g.setColour(Colours::red);
        line = "push DELETE again to delete " + entries_[size_t(armed_)].name + " for good - any other button keeps it";
    } else if (note_.isNotEmpty()) {
        g.setColour(Colours::white);
        line = note_;
    }
    g.drawText(line, 20, 440, 860, 30, Justification::centredLeft, true);
}
