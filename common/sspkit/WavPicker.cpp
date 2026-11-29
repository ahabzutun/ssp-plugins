#include "WavPicker.h"

#include <algorithm>

#include "ahz/Wav.h"

using namespace juce;

namespace sspkit {

const Colour WavPicker::kFolder(0xff4fb3bf);

String WavPicker::duration(double s) {
    if (s <= 0.0) return "?";
    const int t = int(s + 0.5);
    return t < 60 ? String(s, 1) + " s" : String(t / 60) + ":" + String(t % 60).paddedLeft('0', 2);
}

WavPicker::WavPicker(ssp::BaseProcessor* p, Style style, std::function<void()> onMade)
    : base_type(p), style_(std::move(style)), onMade_(std::move(onMade)), folder_(style.root) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void WavPicker::editorShown() {
    base_type::editorShown();
    if (!folder_.isDirectory()) folder_ = File(style_.root);
    scan();
}

void WavPicker::scan() {
    entries_.clear();
    const File root(style_.root);
    if (folder_ != root && folder_.isAChildOf(root)) entries_.push_back({ Entry::UP, folder_.getParentDirectory() });
    auto byName = [](const File& a, const File& b) { return a.getFileName().compareIgnoreCase(b.getFileName()) < 0; };
    auto dirs = folder_.findChildFiles(File::findDirectories, false, "*");
    std::sort(dirs.begin(), dirs.end(), byName);
    for (const auto& d : dirs)
        if (!d.isHidden() && !d.getFileName().startsWithChar('.')) entries_.push_back({ Entry::FOLDER, d });
    auto files = folder_.findChildFiles(File::findFiles, false, "*");
    std::sort(files.begin(), files.end(), byName);
    for (const auto& f : files)
        if (!f.getFileName().startsWithChar('.') && f.hasFileExtension("wav;WAV;wave"))
            entries_.push_back({ Entry::WAV, f });
    cursor_.clamp(int(entries_.size()));
}

double WavPicker::seconds(const File& f) {
    const String key = f.getFullPathName();
    auto it = lengths_.find(key);
    if (it != lengths_.end()) return it->second;
    const double s = ahz::wavSeconds(key.toStdString());
    lengths_[key] = s;
    return s;
}

void WavPicker::move(int delta) {
    if (entries_.empty()) cursor_.reset();
    else cursor_.move(delta, int(entries_.size()));
}

void WavPicker::activate(bool wholeFolder) {
    const int sel = cursor_.selected;
    if (sel < 0 || sel >= int(entries_.size())) return;
    const Entry e = entries_[size_t(sel)];
    if (e.kind != Entry::WAV) {
        const File from = folder_;
        folder_ = e.file;
        cursor_.reset();
        scan();
        if (e.kind == Entry::UP)  // land on the folder we came from
            for (int i = 0; i < int(entries_.size()); ++i)
                if (entries_[size_t(i)].file == from) {
                    cursor_.selected = i;
                    move(0);
                }
        return;
    }
    if (wholeFolder && !style_.single) {
        bool all = true;
        for (const auto& x : entries_)
            if (x.kind == Entry::WAV) all &= picked_.contains(x.file.getFullPathName());
        for (const auto& x : entries_) {
            if (x.kind != Entry::WAV) continue;
            const String path = x.file.getFullPathName();
            if (all) picked_.removeString(path);
            else if (!picked_.contains(path) && picked_.size() < style_.maxPicks) picked_.add(path);
        }
        return;
    }
    const String path = e.file.getFullPathName();
    if (picked_.contains(path)) picked_.removeString(path);
    else if (style_.single) picked_ = StringArray(path);
    else if (picked_.size() < style_.maxPicks) picked_.add(path);
}

void WavPicker::make() {
    if (picked_.isEmpty() || makeState().busy) return;
    if (startMake(picked_)) wasBusy_ = true;
}

void WavPicker::onEncoder(unsigned enc, float v) {
    const int d = v > 0.01f ? 1 : (v < -0.01f ? -1 : 0);
    if (isSetting(enc)) changeSetting(enc, d);
    else move(d);
}

void WavPicker::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v && pushes(enc)) activate(enc == 1);  // on release
}

void WavPicker::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void WavPicker::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void WavPicker::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto info = makeState();

    // a finished make: go to the main view if it went cleanly, else stay and show what happened
    if (wasBusy_ && !info.busy) {
        wasBusy_ = false;
        if (madeCleanly(info.status)) {
            picked_.clear();
            if (onMade_) onMade_();
            return;
        }
        if (!style_.keepPicksOnFailure) picked_.clear();
    }

    g.setColour(style_.accent);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText(title(), 20, 36, style_.titleW, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    String where = folder_.getFullPathName();
    if (!folder_.isDirectory()) where << "  (not found - copy WAVs to " << style_.root << ")";
    g.drawText(where, style_.pathX, 36, style_.pathW, 40, Justification::left, true);

    // list
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 24, Font::plain));
    const int rowH = 32, y0 = 80;
    for (int r = 0; r < ListCursor::kRows; ++r) {
        const int i = cursor_.offset + r;
        if (i >= int(entries_.size())) break;
        const auto& e = entries_[size_t(i)];
        const int y = y0 + r * rowH;
        const bool picked = e.kind == Entry::WAV && picked_.contains(e.file.getFullPathName());
        if (i == cursor_.selected) {
            g.setColour(style_.accent);
            g.fillRect(16, y, 860, rowH - 2);
        }
        g.setFont(mono);
        g.setColour(i == cursor_.selected ? Colours::black : (e.kind == Entry::WAV ? Colours::white : kFolder));
        String text = e.kind == Entry::UP ? String("..") : e.file.getFileName() + (e.kind == Entry::FOLDER ? "/" : "");
        g.drawText((picked ? "* " : "  ") + text, 22, y, 700, rowH, Justification::centredLeft, true);
        if (e.kind == Entry::WAV) g.drawText(duration(seconds(e.file)), 730, y, 140, rowH, Justification::centredRight);
    }
    if (entries_.empty()) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no WAV files or folders here", 26, y0, 860, rowH, Justification::centredLeft);
    }

    drawPanel(g, info);

    g.setColour(Colours::darkgrey);
    g.setFont(Font(FontOptions(style_.helpFont, Font::plain)));
    g.drawText(help(), 20, 440, 860, 30, Justification::centredLeft, true);
}

// right: what will go in (the column ends left of the SSP's menu buttons, x 1529)
void WavPicker::drawPanel(Graphics& g, const MakeState& info) {
    const int x = 910, w = 600;
    double total = 0;
    for (const auto& p : picked_) {
        const double s = seconds(File(p));
        total += style_.maxSecondsPerFile > 0 ? std::min(style_.maxSecondsPerFile, s) : s;
    }
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.setColour(Colours::white);
    g.drawText(String(picked_.size()) + (picked_.size() == 1 ? " file, " : " files, ") + duration(total), x, 80,
               style_.countW, 30, Justification::centredLeft);
    drawSettings(g, x);
    g.setFont(Font(FontOptions(18, Font::plain)));
    const int shown = style_.shownPicks;
    for (int k = 0; k < std::min(picked_.size(), shown); ++k) {
        g.setColour(Colours::grey);
        g.drawText(File(picked_[k]).getFileName(), x, 116 + k * 26, w, 26, Justification::centredLeft, true);
    }
    if (picked_.size() > shown)
        g.drawText("+ " + String(picked_.size() - shown) + " more", x, 116 + shown * 26, w, 26,
                   Justification::centredLeft);
    const String p = plan();
    if (p.isNotEmpty()) {
        g.setColour(style_.accent);
        g.setFont(Font(FontOptions(16, Font::plain)));
        g.drawFittedText(p, x, 300, w, 24, Justification::centredLeft, 1);
    }

    // status / progress
    const int sy = 328;  // status stays above the SSP's button grid (y 379)
    if (info.busy) {
        g.setColour(Colour(0xff1c2a2e));
        g.fillRect(x, sy, w, 10);
        g.setColour(kFolder);
        g.fillRect(float(x), float(sy), float(w) * info.progress, 10.0f);
    }
    g.setFont(Font(FontOptions(16, Font::plain)));
    g.setColour(info.status.startsWith("failed") ? Colours::red : Colours::white);
    g.drawFittedText(info.busy ? info.status
                               : (info.status.isEmpty() ? String("push an encoder to pick files, MAKE when ready")
                                                        : info.status),
                     x, sy + 12, w, 36, Justification::centredLeft, 2);
}

}  // namespace sspkit
