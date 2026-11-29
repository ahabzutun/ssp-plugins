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

sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = kGreen;
    s.grey = kGrey;
    s.titleW = 120;
    s.pathX = 120, s.pathW = 760;
    s.rowFont = 24;
    return s;
}
}  // namespace

KitBrowser::KitBrowser(PluginProcessor& p, std::function<void()> onDone,
                       std::function<void(PluginProcessor::MakeMode)> onMake)
    : sspkit::ListBrowser(&p, "KITS", style()), processor_(p), onDone_(std::move(onDone)), onMake_(std::move(onMake)) {}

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
    int sel = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].kind == Entry::KIT && entries_[size_t(i)].path == current) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row KitBrowser::row(int i) const {
    const auto& e = entries_[size_t(i)];
    if (e.kind == Entry::HEADER) return { e.name, kGrey, true };
    const Colour c = e.kind == Entry::MAKE_DRUMS || e.kind == Entry::MAKE_MICRO ? kMake
                     : e.kind == Entry::SURGE                                  ? kAccent
                                                                               : Colours::white;
    return { (e.kind == Entry::SURGE ? "  surge/" : "") + e.name, c };
}

void KitBrowser::activate(int i) {
    const Entry& e = entries_[size_t(i)];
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

void KitBrowser::onSoftButton(unsigned btn, bool v) {
    if (v && btn < unsigned(frond::kSlots)) processor_.audition(int(btn));
}

bool KitBrowser::beforeDraw() {
    const auto make = processor_.makeInfo();
    if (wasBusy_ && !make.busy) {  // an import finished: back to the main view if it worked
        wasBusy_ = false;
        if (make.status.startsWith("imported")) {
            if (onDone_) onDone_();
            return false;
        }
        scan();
    }
    return true;
}

// which file goes to which slot
void KitBrowser::drawPreview(Graphics& g, int i) {
    const auto& e = entries_[size_t(i)];
    if (e.kind == Entry::KIT || e.kind == Entry::SURGE || e.kind == Entry::SYNTHS) {
        g.setFont(Font(FontOptions(21, Font::plain)));
        for (int s = 0; s < frond::kSlots; ++s) {
            const int y = 80 + s * 34;
            g.setColour(kGreen);
            g.drawText(String(s + 1) + " " + kSlotNames[s], 910, y, 130, 32, Justification::centredLeft);
            const bool has = !e.slots[size_t(s)].empty();
            g.setColour(has ? Colours::white : kGrey);
            g.drawText(has ? String(e.slots[size_t(s)]) : String("synth"), 1045, y, 470, 32, Justification::centredLeft,
                       true);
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

// soft buttons: audition the loaded kit's slots (on the framework's button grid: the old 150 px
// columns put PLAY 4 / PLAY 8 under the host's BACK / LOAD labels)
void KitBrowser::drawButtons(Graphics& g) {
    for (int b = 0; b < frond::kSlots; ++b) drawSoftLabel(g, b, "PLAY " + String(b + 1), kGrey, 18);
}

// what is loaded, or what the import is doing
sspkit::ListBrowser::Status KitBrowser::status() const {
    const auto make = processor_.makeInfo();
    const auto info = processor_.kitInfo();
    if (make.busy) return { make.status, kAccent };
    if (info.loading) return { info.status, kGrey };
    if (make.status.startsWith("failed")) return { make.status, Colours::red };
    String line = "loaded: " + info.name;
    if (info.status.isNotEmpty()) line += "  (" + info.status.replaceCharacters("\n", " ") + ")";
    return { line, kGrey };
}
