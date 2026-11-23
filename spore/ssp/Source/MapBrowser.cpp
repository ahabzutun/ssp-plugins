#include "MapBrowser.h"

#include <algorithm>
#include <cstdio>

namespace {
const Colour kColour(0xffd8c070);  // spore ochre (PluginEditor.cpp)
const Colour kAccent(0xffff9a1f);
const Colour kMake(0xff4fb3bf);
}  // namespace

MapBrowser::MapBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onMake)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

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
    selected_ = 1;
    for (int i = 2; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].path == current) selected_ = i;
    offset_ = std::max(0, selected_ - kRows / 2);
}

void MapBrowser::editorShown() {
    base_type::editorShown();
    armed_ = -1;
    note_.clear();
    scan();
}

void MapBrowser::move(int delta) {
    if (delta != 0) {
        armed_ = -1;
        note_.clear();
    }
    if (entries_.empty()) return;
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

bool MapBrowser::deletable(int i) const {
    return i >= 0 && i < int(entries_.size()) && entries_[size_t(i)].path.isNotEmpty();
}

// Deletes the selected .utu, but only one inside mapsRoot().
void MapBrowser::deleteSelected() {
    armed_ = -1;
    if (!deletable(selected_)) return;
    const File f(entries_[size_t(selected_)].path);
    const File root(PluginProcessor::mapsRoot());
    if (!f.existsAsFile() || !f.isAChildOf(root) || !f.hasFileExtension("utu")) {
        note_ = "not deleted: " + f.getFileName() + " is not a map in " + root.getFullPathName();
        return;
    }
    const bool loaded = processor_.mapInfo().path == f.getFullPathName();
    if (f.deleteFile()) {
        note_ = "deleted " + f.getFileName() + (loaded ? " (it keeps playing until you load another)" : "");
        fprintf(stderr, "spore: deleted map %s\n", f.getFullPathName().toRawUTF8());
    } else {
        note_ = "could not delete " + f.getFileName();
    }
    const int keep = selected_;
    scan();
    selected_ = std::clamp(keep, 0, int(entries_.size()) - 1);
    if (selected_ < offset_ || selected_ >= offset_ + kRows) offset_ = std::max(0, selected_ - kRows / 2);
}

void MapBrowser::onButton(unsigned btn, bool v) {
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

void MapBrowser::loadSelected() {
    armed_ = -1;
    if (selected_ < 0 || selected_ >= int(entries_.size())) return;
    if (entries_[size_t(selected_)].make) {
        if (onMake_) onMake_();
        return;
    }
    processor_.loadMapAsync(entries_[size_t(selected_)].path);
    if (onDone_) onDone_();
}

void MapBrowser::onEncoder(unsigned, float v) {
    if (v > 0.01f) move(1);
    else if (v < -0.01f) move(-1);
}

void MapBrowser::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) loadSelected();  // on release
}

void MapBrowser::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void MapBrowser::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void MapBrowser::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 26, Font::plain));

    g.setColour(kColour);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("MAPS", 20, 36, 120, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(PluginProcessor::mapsRoot(), 130, 36, 750, 40, Justification::left);

    // list
    g.setFont(mono);
    const int rowH = 32, y0 = 80;
    const String loaded = processor_.mapInfo().path;
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const auto& e = entries_[size_t(i)];
        const int y = y0 + r * rowH;
        if (i == selected_) {
            g.setColour(kColour);
            g.fillRect(16, y, 860, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(e.make ? kMake : Colours::white);
        }
        const bool isLoaded = !e.make && e.path == loaded;
        g.drawText((isLoaded ? "> " : "  ") + e.name, 22, y, 840, rowH, Justification::centredLeft, true);
    }
    if (entries_.size() == 2) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no maps yet - make one from a WAV (first line), or copy .utu files (e.g. from Vutu) here", 26,
                   y0 + rowH * 2, 860, rowH, Justification::centredLeft, true);
    }

    // right: the selected file, and what is loaded now
    const int x = 910;
    g.setFont(Font(FontOptions(22, Font::plain)));
    if (selected_ >= 0 && selected_ < int(entries_.size())) {
        const auto& e = entries_[size_t(selected_)];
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

    // soft button 8: DELETE, then SURE? once armed
    if (deletable(selected_)) {
        const bool armed = armed_ == selected_;
        g.setColour(armed ? Colours::red : Colours::grey);
        g.setFont(Font(FontOptions(22, Font::bold)));
        g.drawText(armed ? "SURE?" : "DELETE", 1200, 429, 100, 50, Justification::centred);
    }
    g.setFont(Font(FontOptions(20, Font::plain)));
    String line = "push an encoder or LOAD to load, BACK to return";
    g.setColour(Colours::darkgrey);
    if (armed_ >= 0 && armed_ == selected_) {
        g.setColour(Colours::red);
        line = "push DELETE again to delete " + entries_[size_t(armed_)].name + ".utu for good - any other button keeps it";
    } else if (note_.isNotEmpty()) {
        g.setColour(Colours::white);
        line = note_;
    }
    g.drawText(line, 20, 440, 860, 30, Justification::centredLeft, true);
}
