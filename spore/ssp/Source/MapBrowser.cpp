#include "MapBrowser.h"

#include <algorithm>
#include <cstdio>

namespace {
const Colour kColour(0xffd8c070);  // spore ochre (PluginEditor.cpp)
const Colour kAccent(0xffff9a1f);
const Colour kMake(0xff4fb3bf);

sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = kColour;
    s.titleW = 120;
    s.pathX = 130, s.pathW = 750;
    s.rowFont = 26;
    s.textX = 22;
    return s;
}
}  // namespace

MapBrowser::MapBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : sspkit::ListBrowser(&p, "MAPS", style()), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {}

void MapBrowser::scan() {
    entries_.clear();
    Entry make;
    make.name = "+ new map from a sample ...";
    make.make = true;
    entries_.push_back(make);
    Entry builtIn;
    builtIn.name = "harmonic (built in)";
    entries_.push_back(builtIn);

    const File root(PluginProcessor::mapsRoot());
    for (const auto& path : processor_.mapFiles()) {
        const File f(path);
        Entry e;
        e.path = path;
        e.name = f.getRelativePathFrom(root).upToLastOccurrenceOf(".", false, false);
        e.bytes = f.getSize();
        e.modified = f.getLastModificationTime();
        entries_.push_back(e);
    }

    // start on the map that is loaded now
    const String current = processor_.mapInfo().path;
    int sel = 1;
    for (int i = 2; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == current) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row MapBrowser::row(int i) const {
    const auto& e = entries_[size_t(i)];
    const bool isLoaded = !e.make && e.path == processor_.mapInfo().path;
    return { (isLoaded ? "> " : "  ") + e.name, e.make ? kMake : Colours::white };
}

void MapBrowser::activate(int i) {
    if (entries_[size_t(i)].make) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadMapAsync(entries_[size_t(i)].path);
    if (onDone_) onDone_();
}

String MapBrowser::emptyHint() const {
    return "no maps yet - make one from a WAV (first line), or copy .utu files (e.g. from Vutu) here";
}

bool MapBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty();
}

// Deletes the .utu, but only one inside mapsRoot().
String MapBrowser::deleteEntry(int i) {
    const File f(entries_[size_t(i)].path);
    const File root(PluginProcessor::mapsRoot());
    if (!f.existsAsFile() || !f.isAChildOf(root) || !f.hasFileExtension("utu"))
        return "not deleted: " + f.getFileName() + " is not a map in " + root.getFullPathName();
    const bool loaded = processor_.mapInfo().path == f.getFullPathName();
    if (!f.deleteFile()) return "could not delete " + f.getFileName();
    fprintf(stderr, "spore: deleted map %s\n", f.getFullPathName().toRawUTF8());
    return "deleted " + f.getFileName() + (loaded ? " (it keeps playing until you load another)" : "");
}

// right: the selected file, and what is loaded now
void MapBrowser::drawPreview(Graphics& g, int i) {
    const int x = 910;
    g.setFont(Font(FontOptions(22, Font::plain)));
    const auto& e = entries_[size_t(i)];
    g.setColour(Colours::white);
    if (e.make) {
        g.drawFittedText("analyse a WAV from " + PluginProcessor::samplesRoot() + " into a new map", x, 80, 600, 60,
                         Justification::topLeft, 2);
    } else if (e.path.isEmpty()) {
        g.drawFittedText("48 harmonics of 110 Hz, breathing - plays without a card", x, 80, 600, 60,
                         Justification::topLeft, 2);
    } else {
        g.drawText(String(e.bytes / 1024) + " KB", x, 80, 600, 30, Justification::centredLeft);
        g.setColour(Colours::grey);
        g.drawText(e.modified.formatted("%Y-%m-%d %H:%M"), x, 112, 600, 30, Justification::centredLeft);
    }
    const auto info = processor_.mapInfo();
    g.setColour(kColour);
    g.drawText("loaded: " + info.name, x, 220, 600, 30, Justification::centredLeft, true);
    g.setColour(Colours::grey);
    g.drawText(String(info.lanes) + " partials, " + String(info.seconds, 1) + " s, fundamental " +
                   String(info.fundamental, 1) + " Hz",
               x, 252, 600, 30, Justification::centredLeft, true);
    if (info.loading || info.status.isNotEmpty()) {
        g.setColour(info.loading ? Colours::white : kAccent);
        g.drawFittedText(info.status, x, 286, 600, 60, Justification::topLeft, 2);
    }
}
