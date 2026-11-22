#include "PackBrowser.h"

#include <algorithm>
#include <cstdio>

PackBrowser::PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void PackBrowser::scan() {
    entries_.clear();
    Entry make;
    make.name = "+ new pack from samples ...";
    make.valid = true;
    make.make = true;
    entries_.push_back(make);
    Entry none;
    none.name = "(no pack)";
    none.valid = true;
    entries_.push_back(none);

    const File root(PluginProcessor::packsRoot());
    auto dirs = root.findChildFiles(File::findDirectories, false, "*");
    std::sort(dirs.begin(), dirs.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& d : dirs) {
        if (d.isHidden() || d.getFileName().startsWithChar('.')) continue;
        Entry e;
        e.name = d.getFileName();
        e.path = d.getFullPathName();
        e.valid = d.getChildFile("audio.wav").existsAsFile() && d.getChildFile("fragments.txt").existsAsFile();
        const File info = d.getChildFile("pack.txt");
        if (info.existsAsFile()) e.summary.addLines(info.loadFileAsString());
        e.summary.removeEmptyStrings();
        entries_.push_back(e);
    }

    // start on the pack that is loaded now
    const String current = processor_.packInfo().path;
    selected_ = 1;
    for (int i = 1; i < int(entries_.size()); ++i)
        if (entries_[i].path == current) selected_ = i;
    offset_ = std::max(0, selected_ - kRows / 2);
}

void PackBrowser::editorShown() {
    base_type::editorShown();
    armed_ = -1;
    note_.clear();
    scan();
}

void PackBrowser::move(int delta) {
    if (delta != 0) {
        armed_ = -1;
        note_.clear();
    }
    if (entries_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

bool PackBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty() && !entries_[size_t(i)].make;
}

// Deletes the selected pack folder, but only one directly inside packsRoot().
void PackBrowser::deleteSelected() {
    armed_ = -1;
    if (!deletable(selected_)) return;
    const File dir(entries_[size_t(selected_)].path);
    const File root(PluginProcessor::packsRoot());
    const String name = dir.getFileName();
    if (!dir.isDirectory() || dir.getParentDirectory() != root) {
        note_ = "not deleted: " + name + " is not in " + root.getFullPathName();
        return;
    }
    const bool loaded = processor_.packInfo().path == dir.getFullPathName();
    if (dir.deleteRecursively()) {
        note_ = "deleted " + name + (loaded ? " (it stays loaded until you load another)" : "");
        fprintf(stderr, "hypha: deleted pack %s\n", dir.getFullPathName().toRawUTF8());
    } else {
        note_ = "could not delete " + name;
    }
    const int keep = selected_;
    scan();
    selected_ = std::clamp(keep, 0, int(entries_.size()) - 1);
    offset_ = std::clamp(offset_, 0, std::max(0, selected_));
    if (selected_ < offset_ || selected_ >= offset_ + kRows) offset_ = std::max(0, selected_ - kRows / 2);
}

void PackBrowser::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v) return;  // act on release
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

void PackBrowser::loadSelected() {
    armed_ = -1;
    if (selected_ >= 0 && selected_ < int(entries_.size()) && entries_[selected_].make) {
        if (onMake_) onMake_();
        return;
    }
    if (selected_ >= 0 && selected_ < int(entries_.size())) processor_.loadPackAsync(entries_[selected_].path);
    if (onDone_) onDone_();
}

void PackBrowser::onEncoder(unsigned, float v) {
    if (v > 0.01f) move(1);
    else if (v < -0.01f) move(-1);
}

void PackBrowser::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) loadSelected();  // on release
}

void PackBrowser::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void PackBrowser::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void PackBrowser::drawView(Graphics& g) {
    base_type::drawView(g);
    const Colour accent(0xffff9a1f);
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 26, Font::plain));

    g.setColour(accent);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("PACKS", 20, 36, 200, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(PluginProcessor::packsRoot(), 140, 36, 700, 40, Justification::left);

    // list
    g.setFont(mono);
    const int rowH = 32, y0 = 80;
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const int y = y0 + r * rowH;
        if (i == selected_) {
            g.setColour(accent);
            g.fillRect(16, y, 860, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(entries_[i].make ? Colour(0xff4fb3bf) : entries_[i].valid ? Colours::white : Colours::grey);
        }
        g.drawText(entries_[i].name, 26, y, 840, rowH, Justification::centredLeft, true);
    }
    if (entries_.size() == 2) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no packs yet - pick the first line to make one from WAVs in " + PluginProcessor::samplesRoot(), 26,
                   y0 + rowH * 2, 860, rowH, Justification::centredLeft, true);
    }

    // preview: pack.txt (name, sources, fragments, seconds)
    if (selected_ > 1 && selected_ < int(entries_.size())) {
        const auto& e = entries_[selected_];
        g.setFont(Font(FontOptions(22, Font::plain)));
        int y = 80;
        if (!e.valid) {
            g.setColour(Colours::red);
            g.drawText("not a pack: needs audio.wav and fragments.txt", 910, y, 600, 32, Justification::centredLeft);
            y += 34;
        }
        // the SSP's button grid starts at y 379 below this column: stop above it
        const int yMax = 372, rowH2 = 34;
        const int rows = (yMax - y) / rowH2;
        const int n = e.summary.size();
        for (int k = 0; k < n; ++k) {
            if (k == rows - 1 && n > rows) {
                g.setColour(Colours::grey);
                g.drawText("+ " + String(n - k) + " more", 1030, y, 480, 32, Justification::centredLeft);
                break;
            }
            const String& line = e.summary[k];
            const String key = line.upToFirstOccurrenceOf(" ", false, false);
            g.setColour(accent);
            g.drawText(key, 910, y, 120, 32, Justification::centredLeft);
            g.setColour(Colours::white);
            g.drawText(line.fromFirstOccurrenceOf(" ", false, false), 1030, y, 480, 32, Justification::centredLeft, true);
            y += rowH2;
        }
    }

    // soft button 8 (bottom right of the SSP's button grid): DELETE, then SURE? once armed
    if (deletable(selected_)) {
        const bool armed = armed_ == selected_;
        g.setColour(armed ? Colours::red : Colours::grey);
        g.setFont(Font(FontOptions(22, Font::bold)));
        g.drawText(armed ? "SURE?" : "DELETE", 1200, 429, 100, 50, Justification::centred);
    }

    // what is loaded now, or what DELETE is about to do / did
    const auto info = processor_.packInfo();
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
