#include "KitBrowser.h"

#include <algorithm>

namespace {
const Colour kGreen(0xff9fd36a), kAccent(0xffff9a1f), kMake(0xff4fb3bf), kGrey(0xff8a8f94);
const char* kSlotNames[frond::kSlots] = { "kick", "snare", "frac 1", "frac 2", "frac 3", "frac 4", "frac 5", "frac 6" };

std::vector<std::string> fileNames(const File& dir) {
    std::vector<std::string> names;
    for (const auto& f : dir.findChildFiles(File::findFiles, false, "*")) names.push_back(f.getFileName().toStdString());
    return names;
}

Array<File> kitFolders(const String& root) {
    auto dirs = File(root).findChildFiles(File::findDirectories, false, "*");
    Array<File> out;
    for (const auto& d : dirs)
        if (!d.isHidden() && !d.getFileName().startsWithChar('.')) out.add(d);
    std::sort(out.begin(), out.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    return out;
}
}  // namespace

KitBrowser::KitBrowser(PluginProcessor& p, std::function<void()> onDone,
                       std::function<void(PluginProcessor::MakeMode)> onMake)
    : base_type(&p), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void KitBrowser::scan() {
    entries_.clear();
    entries_.push_back({ Entry::SYNTHS, "(built-in synths)", {} });
    entries_.push_back({ Entry::MAKE_DRUMS, "+ new kit from samples ...", {} });
    entries_.push_back({ Entry::MAKE_MICRO, "+ micro kit: grains from samples ...", {} });
    for (const auto& d : kitFolders(PluginProcessor::kitsRoot())) {
        Entry e{ Entry::KIT, d.getFileName(), d.getFullPathName() };
        e.slots = kette::assignKitFiles(fileNames(d));
        entries_.push_back(e);
    }
    const auto surge = kitFolders(PluginProcessor::surgeKitsRoot());
    if (!surge.isEmpty()) entries_.push_back({ Entry::HEADER, "Surge kits - push to import", {} });
    for (const auto& d : surge) {
        Entry e{ Entry::SURGE, d.getFileName(), d.getFullPathName() };
        for (const auto& p : frond::planSurgeImport(fileNames(d))) {
            const int slot = p.to[0] - '1';
            if (slot >= 0 && slot < frond::kSlots) e.slots[size_t(slot)] = p.from;
        }
        entries_.push_back(e);
    }
    // start on the kit that is loaded now
    const String current = processor_.kitInfo().path;
    selected_ = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].kind == Entry::KIT && entries_[size_t(i)].path == current) selected_ = i;
    offset_ = std::max(0, selected_ - kRows / 2);
}

void KitBrowser::editorShown() {
    base_type::editorShown();
    scan();
}

void KitBrowser::move(int delta) {
    if (entries_.empty()) return;
    int s = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (entries_[size_t(s)].kind == Entry::HEADER) s = std::clamp(s + (delta < 0 ? -1 : 1), 0, int(entries_.size()) - 1);
    selected_ = s;
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

void KitBrowser::loadSelected() {
    if (selected_ < 0 || selected_ >= int(entries_.size())) return;
    const Entry& e = entries_[size_t(selected_)];
    switch (e.kind) {
        case Entry::SYNTHS: processor_.loadKitAsync({}, true); break;
        case Entry::KIT: processor_.loadKitAsync(e.path, true); break;
        case Entry::MAKE_DRUMS:
            if (onMake_) onMake_(PluginProcessor::MAKE_DRUMS);
            return;
        case Entry::MAKE_MICRO:
            if (onMake_) onMake_(PluginProcessor::MAKE_MICRO);
            return;
        case Entry::SURGE:
            if (processor_.importSurgeKitAsync(e.path)) wasBusy_ = true;
            return;  // stay here: the import shows its progress, then goes back
        case Entry::HEADER: return;
    }
    if (onDone_) onDone_();
}

void KitBrowser::onButton(unsigned btn, bool v) {
    base_type::onButton(btn, v);
    if (v && btn < unsigned(frond::kSlots)) processor_.audition(int(btn));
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
    const auto make = processor_.makeInfo();
    if (wasBusy_ && !make.busy) {  // an import finished: back to the main view if it worked
        wasBusy_ = false;
        if (make.status.startsWith("imported")) {
            if (onDone_) onDone_();
            return;
        }
        scan();
    }

    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 24, Font::plain));
    g.setColour(kGreen);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("KITS", 20, 36, 120, 40, Justification::left);
    g.setColour(kGrey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText(PluginProcessor::kitsRoot(), 120, 36, 760, 40, Justification::left, true);

    // list
    const int rowH = 32, y0 = 80;  // 9 rows end at 368, above the SSP's button grid
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const auto& e = entries_[size_t(i)];
        const int y = y0 + r * rowH;
        if (e.kind == Entry::HEADER) {
            g.setColour(kGrey);
            g.setFont(Font(FontOptions(18, Font::plain)));
            g.drawText(e.name, 26, y, 840, rowH, Justification::centredLeft, true);
            continue;
        }
        g.setFont(mono);
        if (i == selected_) {
            g.setColour(kGreen);
            g.fillRect(16, y, 860, rowH - 2);
            g.setColour(Colours::black);
        } else {
            g.setColour(e.kind == Entry::MAKE_DRUMS || e.kind == Entry::MAKE_MICRO ? kMake
                        : e.kind == Entry::SURGE                                  ? kAccent
                                                                                  : Colours::white);
        }
        g.drawText((e.kind == Entry::SURGE ? "  surge/" : "") + e.name, 26, y, 840, rowH, Justification::centredLeft,
                   true);
    }

    // preview: which file goes to which slot
    if (selected_ >= 0 && selected_ < int(entries_.size())) {
        const auto& e = entries_[size_t(selected_)];
        if (e.kind == Entry::KIT || e.kind == Entry::SURGE || e.kind == Entry::SYNTHS) {
            g.setFont(Font(FontOptions(21, Font::plain)));
            for (int s = 0; s < frond::kSlots; ++s) {
                const int y = 80 + s * 34;
                g.setColour(kGreen);
                g.drawText(String(s + 1) + " " + kSlotNames[s], 910, y, 130, 32, Justification::centredLeft);
                const bool has = !e.slots[size_t(s)].empty();
                g.setColour(has ? Colours::white : kGrey);
                g.drawText(has ? String(e.slots[size_t(s)]) : String("synth"), 1045, y, 470, 32,
                           Justification::centredLeft, true);
            }
        } else {
            g.setColour(kGrey);
            g.setFont(Font(FontOptions(20, Font::plain)));
            g.drawMultiLineText(e.kind == Entry::MAKE_MICRO
                                    ? "6 very short grains (60 down to 5 ms) cut at the attacks of\n"
                                      "the WAVs you pick, for slots 3-8. Kick and snare come\n"
                                      "from the kit loaded now."
                                    : "Surge's kit maker: short files are hits as they are,\n"
                                      "long ones are chopped at their attacks; each hit goes\n"
                                      "to the slot it sounds most like (1 kick, 2 snare, ...).",
                                910, 110, 600);
        }
    }

    // soft buttons: audition the loaded kit's slots
    g.setFont(Font(FontOptions(18, Font::bold)));
    for (int b = 0; b < frond::kSlots; ++b) {
        g.setColour(kGrey);
        g.drawText("PLAY " + String(b + 1), 900 + (b % 4) * 150, 379 + (b / 4) * 50, 150, 50, Justification::centred);
    }

    // status: what is loaded, or what the import is doing
    const auto info = processor_.kitInfo();
    g.setFont(Font(FontOptions(20, Font::plain)));
    String line = "loaded: " + info.name;
    g.setColour(kGrey);
    if (make.busy) {
        line = make.status;
        g.setColour(kAccent);
    } else if (info.loading) {
        line = info.status;
    } else if (make.status.startsWith("failed")) {
        line = make.status;
        g.setColour(Colours::red);
    } else if (info.status.isNotEmpty()) {
        line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    }
    g.drawText(line, 20, 440, 860, 30, Justification::centredLeft, true);
}
