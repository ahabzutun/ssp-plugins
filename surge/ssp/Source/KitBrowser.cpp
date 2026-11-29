#include "KitBrowser.h"

#include <algorithm>
#include <cstdio>

namespace {
sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = Colours::orange;
    s.titleW = 200;
    s.pathX = 140, s.pathW = 740;
    s.rowFont = 26;
    return s;
}
}  // namespace

KitBrowser::KitBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake,
                       std::function<void()> onPatterns)
    : sspkit::ListBrowser(&p, "KITS", style()),
      processor_(p),
      onDone_(std::move(onDone)),
      onMake_(std::move(onMake)),
      onPatterns_(std::move(onPatterns)) {}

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
    int sel = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == current) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row KitBrowser::row(int i) const {
    const auto& e = entries_[size_t(i)];
    return { e.name, e.make ? Colour(0xff4fb3bf) : Colours::white };
}

void KitBrowser::activate(int i) {
    if (entries_[size_t(i)].make) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadKitAsync(entries_[size_t(i)].path);
    if (onDone_) onDone_();
}

String KitBrowser::emptyHint() const {
    return "no kits yet - pick the line above to make one from WAVs in " + PluginProcessor::samplesRoot();
}

bool KitBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty() && !entries_[size_t(i)].make;
}

// Deletes the kit folder, but only one directly inside kitsRoot().
String KitBrowser::deleteEntry(int i) {
    const File dir(entries_[size_t(i)].path);
    const File root(PluginProcessor::kitsRoot());
    const String name = dir.getFileName();
    if (!dir.isDirectory() || dir.getParentDirectory() != root)
        return "not deleted: " + name + " is not in " + root.getFullPathName();
    const bool loaded = processor_.kitInfo().path == dir.getFullPathName();
    if (!dir.deleteRecursively()) return "could not delete " + name;
    fprintf(stderr, "surge: deleted kit %s\n", dir.getFullPathName().toRawUTF8());
    return "deleted " + name + (loaded ? " (it stays loaded until you load another)" : "");
}

void KitBrowser::onSoftButton(unsigned btn, bool v) {
    if (!v && btn == 0 && onPatterns_) onPatterns_();
}

// which file would go to which box
void KitBrowser::drawPreview(Graphics& g, int i) {
    const auto& e = entries_[size_t(i)];
    if (e.make) return;
    g.setFont(Font(FontOptions(22, Font::plain)));
    for (int b = 0; b < kette::kBoxes; ++b) {
        const int y = 80 + b * 34;  // 8 rows end at 350
        g.setColour(Colours::orange);
        g.drawText(String(b + 1), 910, y, 40, 32, Justification::centredLeft);
        const bool has = !e.boxes[size_t(b)].empty();
        g.setColour(has ? Colours::white : Colours::grey);
        g.drawText(has ? String(e.boxes[size_t(b)]) : String("test sound"), 950, y, 560, 32, Justification::centredLeft,
                   true);
    }
}

void KitBrowser::drawButtons(Graphics& g) {
    drawSoftLabel(g, 0, "PATTERNS", Colours::white, 20);
}

sspkit::ListBrowser::Status KitBrowser::status() const {
    const auto info = processor_.kitInfo();
    String line = "loaded: " + info.name;
    if (info.loading) line = info.status;
    else if (info.status.isNotEmpty()) line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    return { line, Colours::grey };
}
