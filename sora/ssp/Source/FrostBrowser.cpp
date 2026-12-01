#include "FrostBrowser.h"

#include <algorithm>
#include <cstdio>

#include "ahz/Wav.h"

namespace {
const Colour kColour(0xff9fc8ff);  // as in PluginEditor.cpp
const Colour kFrost(0xffdfefff);
const Colour kAccent(0xffff9a1f);
const char* kChannelNames[4] = { "FL", "FR", "RL", "RR" };

sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = kColour;
    s.titleW = 200;
    s.pathX = 160, s.pathW = 700;
    return s;
}
}  // namespace

FrostBrowser::FrostBrowser(PluginProcessor& p, std::function<void()> onDone)
    : sspkit::ListBrowser(&p, "FROSTS", style()), processor_(p), onDone_(std::move(onDone)) {}

String FrostBrowser::target() const { return String(kChannelNames[ch_]) + " " + String::charToString(juce_wchar('A' + layer_)); }

// on open, after a delete and after a save: the save line, then the WAVs by name
void FrostBrowser::scan() {
    const String keep = valid(selected()) && selected() > 0 ? entries_[size_t(selected())].path : String();
    entries_.clear();
    entries_.push_back({ "+ save", {}, 0 });
    auto files = File(PluginProcessor::frostsRoot()).findChildFiles(File::findFiles, false, "*.wav");
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& f : files) {
        if (f.getFileName().startsWithChar('.')) continue;
        entries_.push_back({ f.getFileNameWithoutExtension(), f.getFullPathName(),
                             ahz::wavSeconds(f.getFullPathName().toStdString()) });
    }
    serial_ = processor_.frostInfo().serial;
    // stay on the same file; else on the frost the target layer came from
    const String want = keep.isNotEmpty() ? keep : processor_.layerFrost(ch_, layer_);
    int sel = 0;
    for (int i = 1; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == want) sel = i;
    cursor_.centre(sel);
}

// a finished save made a new file: list it
bool FrostBrowser::beforeDraw() {
    if (processor_.frostInfo().serial != serial_) scan();
    return true;
}

sspkit::ListBrowser::Row FrostBrowser::row(int i) const {
    if (i == 0) return { "+ save " + target() + " as a frost", kAccent };
    const auto& e = entries_[size_t(i)];
    bool playing = false;  // loaded into some layer and still there
    for (int c = 0; c < 4 && !playing; ++c)
        for (int l = 0; l < sora::kLayers && !playing; ++l) playing = processor_.layerFrost(c, l) == e.path;
    return { (playing ? "> " : "  ") + e.name, Colours::white };
}

void FrostBrowser::activate(int i) {
    if (processor_.frostInfo().busy) return;
    if (i == 0)
        processor_.saveFrostAsync(ch_, layer_);
    else
        processor_.loadFrostAsync(entries_[size_t(i)].path, ch_, layer_);
}

sspkit::ListBrowser::Status FrostBrowser::status() const {
    const auto info = processor_.frostInfo();
    if (info.busy) return { info.status, kAccent };
    if (info.status.isNotEmpty()) return { info.status, kFrost };
    return { "LOAD puts the frost into " + target() + "   buttons 1-5 choose where   BACK to return", Colours::grey };
}

String FrostBrowser::emptyHint() const {
    return "no frosts yet - save a layer (first line), or put WAVs into " + PluginProcessor::frostsRoot();
}

// Deletes the WAV, but only one directly inside frostsRoot(). A layer loaded from it keeps playing.
String FrostBrowser::deleteEntry(int i) {
    const File f(entries_[size_t(i)].path);
    const File root(PluginProcessor::frostsRoot());
    const String name = f.getFileNameWithoutExtension();
    if (!f.existsAsFile() || f.getParentDirectory() != root)
        return "not deleted: " + name + " is not in " + root.getFullPathName();
    if (!f.deleteFile()) return "could not delete " + name;
    fprintf(stderr, "sora: deleted frost %s\n", f.getFullPathName().toRawUTF8());
    return "deleted " + name;
}

// right of the list: the selected frost, and what the target layer holds now
void FrostBrowser::drawPreview(Graphics& g, int i) {
    g.setFont(Font(FontOptions(24, Font::plain)));
    const auto v = processor_.channelView(ch_);
    const int np = v.partials[size_t(layer_)];
    const String from = processor_.layerFrost(ch_, layer_);
    if (i > 0) {
        const auto& e = entries_[size_t(i)];
        g.setColour(Colours::white);
        g.drawText(e.name, 910, 80, 600, 32, Justification::centredLeft, true);
        g.setColour(e.seconds > 0 ? kColour : Colours::red);
        g.drawText(e.seconds > 0 ? String(e.seconds, 1) + " s" : String("not a readable WAV"), 910, 116, 600, 32,
                   Justification::centredLeft);
    } else {
        g.setColour(Colours::white);
        g.drawText("save " + target(), 910, 80, 600, 32, Justification::centredLeft);
        g.setColour(kColour);
        g.drawText("6 s of the frozen layer, as a WAV", 910, 116, 600, 32, Justification::centredLeft);
    }
    g.setColour(Colours::grey);
    g.drawText("target " + target() + ":", 910, 180, 600, 32, Justification::centredLeft);
    g.setColour(np > 0 ? kFrost : Colours::grey);
    g.drawText(np > 0 ? String(np) + " partials" + (from.isNotEmpty() ? ", from " + File(from).getFileNameWithoutExtension()
                                                                         : String(", captured"))
                      : String("empty"),
               910, 214, 600, 32, Justification::centredLeft, true);
}

void FrostBrowser::drawButtons(Graphics& g) {
    for (int c = 0; c < 4; ++c) drawSoftLabel(g, c, kChannelNames[c], c == ch_ ? kFrost : Colours::grey);
    drawSoftLabel(g, 4, "LAYER " + String::charToString(juce_wchar('A' + layer_)), kColour);
}

void FrostBrowser::onSoftButton(unsigned btn, bool v) {
    if (v) return;  // on release
    if (btn < 4) ch_ = int(btn);
    else if (btn == 4) layer_ = (layer_ + 1) % sora::kLayers;
}
