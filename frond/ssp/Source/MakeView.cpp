#include "MakeView.h"

#include "ahz/Wav.h"

#include <algorithm>

#include "kette/KitMaker.h"

namespace {
const Colour kAccent(0xff9fd36a);
const Colour kFolder(0xff4fb3bf);

String duration(double s) {
    if (s <= 0.0) return "?";
    const int t = int(s + 0.5);
    return t < 60 ? String(s, 1) + " s" : String(t / 60) + ":" + String(t % 60).paddedLeft('0', 2);
}
}  // namespace

MakeView::MakeView(PluginProcessor& p, std::function<void()> onMade)
    : base_type(&p), processor_(p), onMade_(std::move(onMade)), folder_(PluginProcessor::samplesRoot()) {
    setSize(1600, 480);
    upBtn_.label("^");
    downBtn_.label("v");
}

void MakeView::editorShown() {
    base_type::editorShown();
    if (!folder_.isDirectory()) folder_ = File(PluginProcessor::samplesRoot());
    scan();
}

void MakeView::scan() {
    entries_.clear();
    const File root(PluginProcessor::samplesRoot());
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
    selected_ = std::clamp(selected_, 0, std::max(0, int(entries_.size()) - 1));
    offset_ = std::clamp(offset_, 0, std::max(0, selected_));
    move(0);
}

double MakeView::seconds(const File& f) {
    const String key = f.getFullPathName();
    auto it = lengths_.find(key);
    if (it != lengths_.end()) return it->second;
    const double s = ahz::wavSeconds(key.toStdString());
    lengths_[key] = s;
    return s;
}

void MakeView::move(int delta) {
    if (entries_.empty()) {
        selected_ = offset_ = 0;
        return;
    }
    selected_ = std::clamp(selected_ + delta, 0, int(entries_.size()) - 1);
    if (selected_ < offset_) offset_ = selected_;
    if (selected_ >= offset_ + kRows) offset_ = selected_ - kRows + 1;
}

void MakeView::activate(bool wholeFolder) {
    if (selected_ < 0 || selected_ >= int(entries_.size())) return;
    const Entry e = entries_[size_t(selected_)];
    if (e.kind != Entry::WAV) {
        const File from = folder_;
        folder_ = e.file;
        selected_ = offset_ = 0;
        scan();
        if (e.kind == Entry::UP)  // land on the folder we came from
            for (int i = 0; i < int(entries_.size()); ++i)
                if (entries_[size_t(i)].file == from) {
                    selected_ = i;
                    move(0);
                }
        return;
    }
    if (wholeFolder) {
        bool all = true;
        for (const auto& x : entries_)
            if (x.kind == Entry::WAV) all &= picked_.contains(x.file.getFullPathName());
        for (const auto& x : entries_) {
            if (x.kind != Entry::WAV) continue;
            const String path = x.file.getFullPathName();
            if (all) picked_.removeString(path);
            else if (!picked_.contains(path) && picked_.size() < kette::kKitMakerMaxFiles) picked_.add(path);
        }
        return;
    }
    const String path = e.file.getFullPathName();
    if (picked_.contains(path)) picked_.removeString(path);
    else if (picked_.size() < kette::kKitMakerMaxFiles) picked_.add(path);
}

void MakeView::make() {
    if (picked_.isEmpty() || processor_.makeInfo().busy) return;
    if (processor_.makeKitAsync(picked_, mode_)) wasBusy_ = true;
}

void MakeView::onEncoder(unsigned, float v) {
    move(v > 0.01f ? 1 : (v < -0.01f ? -1 : 0));
}

void MakeView::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v) activate(enc == 1);  // on release
}

void MakeView::onUpButton(bool v) {
    base_type::onUpButton(v);
    if (!v) move(-1);
}

void MakeView::onDownButton(bool v) {
    base_type::onDownButton(v);
    if (!v) move(1);
}

void MakeView::drawView(Graphics& g) {
    base_type::drawView(g);
    const auto info = processor_.makeInfo();

    // a finished make: go to the main view if it went cleanly, else stay and show what happened
    if (wasBusy_ && !info.busy) {
        wasBusy_ = false;
        if (info.status.startsWith("made") && !info.status.contains("(")) {
            picked_.clear();
            if (onMade_) onMade_();
            return;
        }
        picked_.clear();
    }

    g.setColour(kAccent);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText(mode_ == PluginProcessor::MAKE_MICRO ? "MICRO KIT" : "NEW KIT", 20, 36, 220, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    String where = folder_.getFullPathName();
    if (!folder_.isDirectory()) where << "  (not found - copy WAVs to " << PluginProcessor::samplesRoot() << ")";
    g.drawText(where, 240, 36, 640, 40, Justification::left, true);

    // list
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 24, Font::plain));
    const int rowH = 32, y0 = 80;
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const auto& e = entries_[size_t(i)];
        const int y = y0 + r * rowH;
        const bool picked = e.kind == Entry::WAV && picked_.contains(e.file.getFullPathName());
        if (i == selected_) {
            g.setColour(kAccent);
            g.fillRect(16, y, 860, rowH - 2);
        }
        g.setFont(mono);
        g.setColour(i == selected_ ? Colours::black : (e.kind == Entry::WAV ? Colours::white : kFolder));
        String text = e.kind == Entry::UP ? String("..") : e.file.getFileName() + (e.kind == Entry::FOLDER ? "/" : "");
        g.drawText((picked ? "* " : "  ") + text, 22, y, 700, rowH, Justification::centredLeft, true);
        if (e.kind == Entry::WAV)
            g.drawText(duration(seconds(e.file)), 730, y, 140, rowH, Justification::centredRight);
    }
    if (entries_.empty()) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no WAV files or folders here", 26, y0, 860, rowH, Justification::centredLeft);
    }

    // right: what will go in (the column ends left of the SSP's menu buttons, x 1529)
    const int x = 910, w = 600;
    double total = 0;
    for (const auto& p : picked_) {
        const double s = seconds(File(p));
        total += std::min(double(kette::kKitMakerMaxFileSeconds), s);
    }
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.setColour(Colours::white);
    g.drawText(String(picked_.size()) + (picked_.size() == 1 ? " file, " : " files, ") + duration(total), x, 80, w,
               30, Justification::centredLeft);
    g.setFont(Font(FontOptions(18, Font::plain)));
    for (int k = 0; k < std::min(picked_.size(), 6); ++k) {
        g.setColour(Colours::grey);
        g.drawText(File(picked_[k]).getFileName(), x, 116 + k * 26, w, 26, Justification::centredLeft, true);
    }
    if (picked_.size() > 6) g.drawText("+ " + String(picked_.size() - 6) + " more", x, 116 + 6 * 26, w, 26,
                                       Justification::centredLeft);
    g.setColour(kAccent);
    String plan;
    if (mode_ == PluginProcessor::MAKE_MICRO)
        plan = "6 grains, 60 to 5 ms, cut at the loudest attacks -> slots 3-8";
    else if (picked_.isEmpty())
        plan = "short files are hits as they are, long ones are chopped at their attacks";
    else
        plan = "sorted by sound: 1 kick 2 snare 3 rim 4 clap 5 perc 6 tom 7 hat 8 open hat";
    g.setFont(Font(FontOptions(16, Font::plain)));
    g.drawFittedText(plan, x, 300, w, 24, Justification::centredLeft, 1);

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
    g.drawFittedText(info.busy ? info.status : (info.status.isEmpty() ? String("push an encoder to pick files, MAKE when ready")
                                                                       : info.status),
                     x, sy + 12, w, 36, Justification::centredLeft, 2);

    g.setColour(Colours::darkgrey);
    g.drawText("push: open / pick    push enc 2: pick whole folder", 20, 440, 860, 30,
               Justification::centredLeft);
}
