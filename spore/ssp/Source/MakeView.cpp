#include "MakeView.h"

#include <algorithm>

namespace {
const Colour kColour(0xffd8c070);  // spore ochre (PluginEditor.cpp)
const Colour kAccent(0xffff9a1f);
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
    settings_.maxSeconds = 10.0f;  // keeps the analysis (and the map) quick on the module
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
    // the length from the RIFF header: fmt (rate, channels, bits) and the size of data
    double s = 0.0;
    FileInputStream in(f);
    char id[4];
    if (in.openedOk() && in.read(id, 4) == 4 && String(id, 4) == "RIFF") {
        in.readInt();
        in.read(id, 4);  // WAVE
        int rate = 0, frameBytes = 0;
        while (!in.isExhausted()) {
            if (in.read(id, 4) != 4) break;
            const int64 size = int64(uint32(in.readInt()));
            const String chunk(id, 4);
            if (chunk == "fmt ") {
                in.readShort();  // format
                const int channels = in.readShort();
                rate = in.readInt();
                in.readInt();
                in.readShort();
                const int bits = in.readShort();
                frameBytes = channels * bits / 8;
                in.skipNextBytes(size - 16);
            } else if (chunk == "data") {
                if (rate > 0 && frameBytes > 0) s = double(size) / double(frameBytes) / double(rate);
                break;
            } else {
                in.skipNextBytes(size + (size & 1));
            }
        }
    }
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

void MakeView::activate() {
    if (selected_ < 0 || selected_ >= int(entries_.size())) return;
    const Entry e = entries_[size_t(selected_)];
    if (e.kind == Entry::WAV) {
        const String path = e.file.getFullPathName();
        picked_ = picked_ == path ? String() : path;
        return;
    }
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
}

void MakeView::make() {
    if (picked_.isEmpty() || processor_.makeInfo().busy) return;
    if (processor_.makeMapAsync(picked_, settings_)) wasBusy_ = true;
}

void MakeView::onEncoder(unsigned enc, float v) {
    const int d = v > 0.01f ? 1 : (v < -0.01f ? -1 : 0);
    if (enc == 1) settings_.resolution = std::clamp(settings_.resolution + 5.0f * float(d), 10.0f, 200.0f);
    else if (enc == 2) settings_.floorDb = std::clamp(settings_.floorDb + 5.0f * float(d), -90.0f, -20.0f);
    else if (enc == 3) settings_.maxSeconds = std::clamp(settings_.maxSeconds + float(d), 1.0f, 30.0f);
    else move(d);
}

void MakeView::onEncoderSwitch(unsigned enc, bool v) {
    base_type::onEncoderSwitch(enc, v);
    if (!v && enc == 0) activate();  // on release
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

    // a finished make: back to the main view if it worked (the map loads by itself), else stay
    if (wasBusy_ && !info.busy) {
        wasBusy_ = false;
        if (info.status.startsWith("made")) {
            picked_.clear();
            if (onMade_) onMade_();
            return;
        }
    }

    g.setColour(kColour);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("NEW MAP", 20, 36, 200, 40, Justification::left);
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    String where = folder_.getFullPathName();
    if (!folder_.isDirectory()) where << "  (not found - copy WAVs to " << PluginProcessor::samplesRoot() << ")";
    g.drawText(where, 220, 36, 660, 40, Justification::left, true);

    // list
    const auto mono = Font(FontOptions(Font::getDefaultMonospacedFontName(), 24, Font::plain));
    const int rowH = 32, y0 = 80;
    for (int r = 0; r < kRows; ++r) {
        const int i = offset_ + r;
        if (i >= int(entries_.size())) break;
        const auto& e = entries_[size_t(i)];
        const int y = y0 + r * rowH;
        const bool picked = e.kind == Entry::WAV && picked_ == e.file.getFullPathName();
        if (i == selected_) {
            g.setColour(kColour);
            g.fillRect(16, y, 860, rowH - 2);
        }
        g.setFont(mono);
        g.setColour(i == selected_ ? Colours::black : (e.kind == Entry::WAV ? Colours::white : kFolder));
        const String text = e.kind == Entry::UP ? String("..") : e.file.getFileName() + (e.kind == Entry::FOLDER ? "/" : "");
        g.drawText((picked ? "* " : "  ") + text, 22, y, 700, rowH, Justification::centredLeft, true);
        if (e.kind == Entry::WAV) g.drawText(duration(seconds(e.file)), 730, y, 140, rowH, Justification::centredRight);
    }
    if (entries_.empty()) {
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(20, Font::plain)));
        g.drawText("no WAV files or folders here", 26, y0, 860, rowH, Justification::centredLeft);
    }

    // right: the chosen file and the settings
    const int x = 910;
    g.setFont(Font(FontOptions(22, Font::plain)));
    g.setColour(picked_.isEmpty() ? Colours::grey : Colours::white);
    g.drawText(picked_.isEmpty() ? String("push encoder 1 on a WAV to pick it") : File(picked_).getFileName(), x, 80,
               600, 30, Justification::centredLeft, true);
    const String rows[3] = { "resolution  " + String(int(settings_.resolution)) + " Hz   (enc 2)",
                             "floor       " + String(int(settings_.floorDb)) + " dB   (enc 3)",
                             "use first   " + String(int(settings_.maxSeconds)) + " s    (enc 4)" };
    g.setFont(mono);
    for (int k = 0; k < 3; ++k) {
        g.setColour(kColour);
        g.drawText(rows[k], x, 124 + k * 34, 600, 32, Justification::centredLeft);
    }
    g.setFont(Font(FontOptions(17, Font::plain)));
    g.setColour(Colours::grey);
    g.drawFittedText("lower resolution: more, closer partials (slower). Lower floor: quieter partials too.", x, 232, 600,
                     44, Justification::topLeft, 2);

    // status / progress (above the SSP's button grid at y 379)
    const int sy = 300;
    if (info.busy) {
        g.setColour(Colour(0xff2a2618));
        g.fillRect(x, sy, 600, 10);
        g.setColour(kColour);
        g.fillRect(float(x), float(sy), 600.0f * info.progress, 10.0f);
    }
    g.setFont(Font(FontOptions(17, Font::plain)));
    g.setColour(info.status.startsWith("failed") ? Colours::red : Colours::white);
    g.drawFittedText(info.busy ? info.status : (info.status.isEmpty() ? String("pick a WAV, then MAKE") : info.status), x,
                     sy + 14, 600, 44, Justification::topLeft, 2);

    g.setColour(Colours::darkgrey);
    g.setFont(Font(FontOptions(20, Font::plain)));
    g.drawText("push enc 1: open / pick    MAKE: analyse, save to " + PluginProcessor::mapsRoot() + ", load", 20, 440,
               860, 30, Justification::centredLeft, true);
}
