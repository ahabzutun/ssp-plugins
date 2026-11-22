#include "KitBrowser.h"

#include <algorithm>

KitBrowser::KitBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {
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
    scan();
}

void KitBrowser::move(int delta) {
    if (entries_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

void KitBrowser::loadSelected() {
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

    // what is loaded now
    const auto info = processor_.kitInfo();
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.setColour(Colours::grey);
    String line = "loaded: " + info.name;
    if (info.loading) line = info.status;
    else if (info.status.isNotEmpty()) line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    g.drawText(line, 20, 440, 860, 30, Justification::centredLeft, true);
}
