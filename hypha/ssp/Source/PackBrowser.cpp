#include "PackBrowser.h"

#include <algorithm>
#include <cstdio>

namespace {
const Colour kAccent(0xffff9a1f);

sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = kAccent;
    s.titleW = 200;
    s.pathX = 140, s.pathW = 700;
    s.rowFont = 26;
    return s;
}
}  // namespace

PackBrowser::PackBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : sspkit::ListBrowser(&p, "PACKS", style()), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {}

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
    int sel = 1;
    for (int i = 1; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == current) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row PackBrowser::row(int i) const {
    const auto& e = entries_[size_t(i)];
    return { e.name, e.make ? Colour(0xff4fb3bf) : e.valid ? Colours::white : Colours::grey };
}

void PackBrowser::activate(int i) {
    if (entries_[size_t(i)].make) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadPackAsync(entries_[size_t(i)].path);
    if (onDone_) onDone_();
}

String PackBrowser::emptyHint() const {
    return "no packs yet - pick the first line to make one from WAVs in " + PluginProcessor::samplesRoot();
}

bool PackBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty() && !entries_[size_t(i)].make;
}

// Deletes the pack folder, but only one directly inside packsRoot().
String PackBrowser::deleteEntry(int i) {
    const File dir(entries_[size_t(i)].path);
    const File root(PluginProcessor::packsRoot());
    const String name = dir.getFileName();
    if (!dir.isDirectory() || dir.getParentDirectory() != root)
        return "not deleted: " + name + " is not in " + root.getFullPathName();
    const bool loaded = processor_.packInfo().path == dir.getFullPathName();
    if (!dir.deleteRecursively()) return "could not delete " + name;
    fprintf(stderr, "hypha: deleted pack %s\n", dir.getFullPathName().toRawUTF8());
    return "deleted " + name + (loaded ? " (it stays loaded until you load another)" : "");
}

// pack.txt (name, sources, fragments, seconds)
void PackBrowser::drawPreview(Graphics& g, int i) {
    if (i <= 1) return;
    const auto& e = entries_[size_t(i)];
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
        g.setColour(kAccent);
        g.drawText(line.upToFirstOccurrenceOf(" ", false, false), 910, y, 120, 32, Justification::centredLeft);
        g.setColour(Colours::white);
        g.drawText(line.fromFirstOccurrenceOf(" ", false, false), 1030, y, 480, 32, Justification::centredLeft, true);
        y += rowH2;
    }
}

sspkit::ListBrowser::Status PackBrowser::status() const {
    const auto info = processor_.packInfo();
    String line = "loaded: " + info.name;
    if (info.loading) line = info.status;
    else if (info.status.isNotEmpty()) line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    return { line, Colours::grey };
}
