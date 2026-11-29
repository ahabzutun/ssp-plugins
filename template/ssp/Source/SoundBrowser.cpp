#include "SoundBrowser.h"

#include <algorithm>
#include <cstdio>

#include "ahz/Wav.h"

namespace {
const Colour kColour(0xff7fd17f);  // as in PluginEditor.cpp
const Colour kMake(0xff4fb3bf);

sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = kColour;
    s.titleW = 200;
    s.pathX = 160, s.pathW = 700;
    return s;
}
}  // namespace

SoundBrowser::SoundBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : sspkit::ListBrowser(&p, "SOUNDS", style()), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {}

// on open and after a delete: the first two lines, then the WAVs by name
void SoundBrowser::scan() {
    entries_.clear();
    entries_.push_back({ "+ make a sound from WAVs", {}, 0 });
    entries_.push_back({ "(no sound)", {}, 0 });
    auto files = File(PluginProcessor::soundsRoot()).findChildFiles(File::findFiles, false, "*.wav");
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& f : files) {
        if (f.getFileName().startsWithChar('.')) continue;
        entries_.push_back({ f.getFileNameWithoutExtension(), f.getFullPathName(),
                             ahz::wavSeconds(f.getFullPathName().toStdString()) });
    }
    // start on the sound that is loaded now
    const String current = processor_.soundInfo().path;
    int sel = 1;
    for (int i = 2; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == current) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row SoundBrowser::row(int i) const {
    const auto& e = entries_[size_t(i)];
    const bool loaded = i >= 1 && e.path == processor_.soundInfo().path;
    return { (loaded ? "> " : "  ") + e.name, i == 0 ? kMake : i == 1 ? Colours::grey : Colours::white };
}

void SoundBrowser::activate(int i) {
    if (i == 0) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadSoundAsync(entries_[size_t(i)].path);
    if (onDone_) onDone_();
}

sspkit::ListBrowser::Status SoundBrowser::status() const {
    const auto info = processor_.soundInfo();
    if (info.loading || info.status.isNotEmpty()) return { info.status, Colours::orange };
    return { "loaded: " + info.name + "    push an encoder or LOAD to load, BACK to return", Colours::grey };
}

String SoundBrowser::emptyHint() const {
    return "no sounds yet - pick the first line to make one from WAVs in " + PluginProcessor::samplesRoot();
}

// Deletes the WAV, but only one directly inside soundsRoot(). A loaded sound is in memory: it
// keeps playing until another is loaded.
String SoundBrowser::deleteEntry(int i) {
    const File f(entries_[size_t(i)].path);
    const File root(PluginProcessor::soundsRoot());
    const String name = f.getFileNameWithoutExtension();
    if (!f.existsAsFile() || f.getParentDirectory() != root)
        return "not deleted: " + name + " is not in " + root.getFullPathName();
    const bool loaded = processor_.soundInfo().path == f.getFullPathName();
    if (!f.deleteFile()) return "could not delete " + name;
    fprintf(stderr, "tmpl: deleted sound %s\n", f.getFullPathName().toRawUTF8());
    return "deleted " + name + (loaded ? " (it stays loaded until you load another)" : "");
}

// right of the list, above the soft buttons (y 379)
void SoundBrowser::drawPreview(Graphics& g, int i) {
    if (i < 2) return;
    const auto& e = entries_[size_t(i)];
    g.setFont(Font(FontOptions(24, Font::plain)));
    g.setColour(Colours::white);
    g.drawText(e.name, 910, 80, 600, 32, Justification::centredLeft, true);
    g.setColour(e.seconds > 0 ? kColour : Colours::red);
    g.drawText(e.seconds > 0 ? String(e.seconds, 1) + " s" : String("not a readable WAV"), 910, 116, 600, 32,
               Justification::centredLeft);
}
