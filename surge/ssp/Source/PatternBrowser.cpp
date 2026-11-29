#include "PatternBrowser.h"

#include <algorithm>
#include <cstdio>

namespace {
sspkit::ListBrowser::Style style() {
    sspkit::ListBrowser::Style s;
    s.accent = Colours::orange;
    s.titleW = 200;
    s.pathX = 220, s.pathW = 660;
    s.rowFont = 26;
    return s;
}
}  // namespace

PatternBrowser::PatternBrowser(PluginProcessor& p, std::function<void()> onDone, std::function<void()> onKits)
    : sspkit::ListBrowser(&p, "PATTERNS", style()), processor_(p), onDone_(std::move(onDone)), onKits_(std::move(onKits)) {}

void PatternBrowser::scan() {
    entries_.clear();
    Entry save;
    save.name = "+ save what is playing as a new pattern";
    entries_.push_back(save);

    const File root(PluginProcessor::patternsRoot());
    auto files = root.findChildFiles(File::findFiles, false, "*.kette");
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; });
    for (const auto& f : files) {
        if (f.isHidden() || f.getFileName().startsWithChar('.')) continue;
        Entry e;
        e.name = f.getFileNameWithoutExtension();
        e.path = f.getFullPathName();
        e.lines.addLines(f.loadFileAsString());
        e.lines.removeEmptyStrings();
        entries_.push_back(e);
    }

    const String current = select_.isNotEmpty() ? select_ : processor_.patternName();
    select_.clear();
    int sel = 0;
    for (int i = 0; i < int(entries_.size()); ++i)
        if (entries_[size_t(i)].name == current && entries_[size_t(i)].path.isNotEmpty()) sel = i;
    cursor_.centre(sel);
}

sspkit::ListBrowser::Row PatternBrowser::row(int i) const {
    return { entries_[size_t(i)].name, i == 0 ? Colour(0xff4fb3bf) : Colours::white };
}

void PatternBrowser::activate(int i) {
    if (i == 0) {  // save: stay here, the new file selected
        const String name = processor_.savePattern();
        select_ = name;
        scan();
        setNote(name.isNotEmpty() ? "saved as " + name : "could not save to " + PluginProcessor::patternsRoot());
        return;
    }
    const String err = processor_.loadPattern(entries_[size_t(i)].path);
    if (err.isNotEmpty()) {
        setNote(err);
        return;
    }
    if (onDone_) onDone_();
}

String PatternBrowser::emptyHint() const {
    return "no patterns yet - save one with the line above, or copy .kette files here";
}

String PatternBrowser::deleteEntry(int i) {
    const File f(entries_[size_t(i)].path);
    if (f.getParentDirectory() != File(PluginProcessor::patternsRoot()) || !f.deleteFile())
        return "could not delete " + f.getFileName();
    fprintf(stderr, "surge: deleted pattern %s\n", f.getFullPathName().toRawUTF8());
    return "deleted " + f.getFileNameWithoutExtension();
}

void PatternBrowser::onSoftButton(unsigned btn, bool v) {
    if (!v && btn == 0 && onKits_) onKits_();
}

// the file's lines (9 rows from y 80 end at 368, above the button grid)
void PatternBrowser::drawPreview(Graphics& g, int i) {
    if (i == 0) return;
    const auto& lines = entries_[size_t(i)].lines;
    g.setFont(Font(FontOptions(Font::getDefaultMonospacedFontName(), 18, Font::plain)));
    int row = 0;
    for (int k = 0; k < lines.size() && row < 12; ++k, ++row) {
        const bool comment = lines[k].startsWithChar('#');
        g.setColour(comment ? Colours::grey : Colours::white);
        g.drawText(lines[k], 910, 80 + row * 22, 600, 22, Justification::centredLeft, true);
    }
    if (lines.size() > 12) {
        g.setColour(Colours::grey);
        g.drawText("+ " + String(lines.size() - 12) + " more lines", 910, 80 + 12 * 22, 600, 22,
                   Justification::centredLeft);
    }
}

void PatternBrowser::drawButtons(Graphics& g) {
    drawSoftLabel(g, 0, "KITS", Colours::white);
}

sspkit::ListBrowser::Status PatternBrowser::status() const {
    const String current = processor_.patternName();
    return { current.isNotEmpty() ? "playing: " + current : String("playing: not a saved pattern"), Colours::grey };
}
