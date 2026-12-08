#include "PluginEditor.h"

#include "ssp/controls/ParamButton.h"
#include "ssp/controls/ParamControl.h"

using pcontrol_type = ssp::BarParamControl;
using bcontrol_type = ssp::ParamButton;

namespace {


String noteName(int n) {
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return String(names[n % 12]) + String(n / 12 - 1);
}

}  // namespace

// ---- main view ----

MainView::MainView(PluginProcessor& p) : ssp::BarParamEditor(&p), processor_(p) {
    auto& pr = processor_.params_;
    addParamPage(std::make_shared<pcontrol_type>(pr.density, 0.05f, 0.01f),
                 std::make_shared<pcontrol_type>(pr.chaos, 0.05f, 0.01f),
                 std::make_shared<pcontrol_type>(pr.lock, 1.0f, 1.0f),
                 std::make_shared<pcontrol_type>(pr.seed, 1.0f, 1.0f));
    auto c = [](RangedAudioParameter& p, float coarse = 1.0f, float fine = 1.0f) {
        return std::make_shared<pcontrol_type>(p, coarse, fine);
    };
    addParamPage(c(pr.io.mode), c(pr.io.clock), c(pr.io.bpm, 1.0f, 0.1f), c(pr.swing, 0.02f, 0.005f));
    addParamPage(c(pr.io.midiUnit), c(pr.io.inputUnit), c(pr.io.notes), c(pr.io.pitchedVoice));
    addParamPage(c(pr.io.root), c(pr.io.controlBase), nullptr, nullptr);
    addParamPage(c(pr.damage, 0.05f, 0.01f), c(pr.flood), c(pr.restart), c(pr.startBox));
    addParamPage(c(pr.pauses, 0.05f, 0.01f), c(pr.pauseGap), c(pr.pauseMax), c(pr.ret, 0.05f, 0.01f));
    addParamPage(c(*pr.pauseMix[0], 0.05f, 0.01f), c(*pr.pauseMix[1], 0.05f, 0.01f), c(*pr.pauseMix[2], 0.05f, 0.01f),
                 c(*pr.pauseMix[3], 0.05f, 0.01f));
    addParamPage(c(*pr.pauseMix[4], 0.05f, 0.01f), c(*pr.pauseMix[5], 0.05f, 0.01f), c(pr.pauseNow), c(pr.notesOut));
    addParamPage(c(pr.verbMode), c(pr.verbSize, 0.05f, 0.01f), c(pr.verbLevel, 0.05f, 0.01f), c(pr.throwHeld));
    addParamPage(c(pr.level, 0.05f, 0.01f), c(pr.takeLen), c(pr.saveTake), nullptr);
    layoutPages();

    std::shared_ptr<bcontrol_type> hit[kette::kBoxes];
    for (int b = 0; b < kette::kBoxes; ++b)
        hit[b] = std::make_shared<bcontrol_type>(*pr.hit[b], 24, Colours::orange, Colours::black, true);
    addButtonPage(hit[0], hit[1], hit[2], hit[3], hit[4], hit[5], hit[6], hit[7]);
}

void MainView::chgParamPage(int delta, bool changeVis) {
    ssp::BarParamEditor::chgParamPage(delta, changeVis);
    layoutPages();
    repaint();
}

void MainView::layoutPages() {
    const int pages = int(controlPages_.size()), page = int(paramPage_);
    if (page < firstPage_) firstPage_ = page;
    if (page >= firstPage_ + kVisiblePages) firstPage_ = page - kVisiblePages + 1;
    firstPage_ = std::clamp(firstPage_, 0, std::max(0, pages - kVisiblePages));
    constexpr int rowH = 68, w = 900 / 4, sp = 2;  // as BarParamEditor lays them out
    for (int p = 0; p < pages; ++p) {
        const bool shown = p >= firstPage_ && p < firstPage_ + kVisiblePages;
        for (int i = 0; i < 4; ++i) {
            auto& c = controlPages_[size_t(p)].control_[i];
            if (!c) continue;
            c->setVisible(shown);
            if (shown) c->setBounds(i * w + sp, (p - firstPage_) * rowH + rowH, w - sp * 2, rowH);
        }
    }
}

void MainView::drawView(Graphics& g) {
    ssp::BarParamEditor::drawView(g);

    // more pages above / below, and which page this is
    {
        const int pages = int(controlPages_.size());
        g.setColour(Colours::grey);
        g.setFont(Font(FontOptions(18, Font::plain)));
        g.drawText("page " + String(int(paramPage_) + 1) + " / " + String(pages), 700, 40, 190, 24, Justification::right);
        auto arrow = [&](float y, bool up) {
            Path p;
            p.addTriangle(440.0f, up ? y : y + 12.0f, 428.0f, up ? y + 12.0f : y, 452.0f, up ? y + 12.0f : y);
            g.fillPath(p);
        };
        if (firstPage_ > 0) arrow(48.0f, true);
        if (firstPage_ + kVisiblePages < pages) arrow(410.0f, false);
    }

    const int x0 = 910;
    const auto info = processor_.kitInfo();

    // kit
    g.setColour(Colours::orange);
    g.setFont(Font(FontOptions(30, Font::bold)));
    g.drawText("SURGE", x0, 8, 140, 40, Justification::left);
    g.setColour(Colours::white);
    g.setFont(Font(FontOptions(24, Font::plain)));
    // ends before the SSP's version number at x 1505
    g.drawText(info.loading ? info.status : info.name, x0 + 140, 8, 440, 40, Justification::left, true);

    if (!overlay_.active()) drawLive(g);  // otherwise overlay() draws it on every frame
}

namespace {
const Rectangle<int> kLiveArea(910, 48, 596, 330);  // clock line down to the pattern line (y 376)
}

// Every frame the host asks for, after the gate's image (the last paint, which leaves the live
// panel out while this runs) is in its buffer.
// The panel is drawn again only when what it shows changed (step, hits, play state, pause, bar, the
// clock's tempo), while a hit flash is lit, and at least every 250 ms (take and pattern text); on the
// other frames the last drawing is shown again (it cost ~10 ms, mostly text, on every frame).
void MainView::overlay(unsigned char* buffer, int width, int height) {
    if (!overlay_.frame(processor_.cpuMeter().idle())) return;
    const double now = Time::getMillisecondCounterHiRes();
    uint64_t sig = uint64_t(processor_.uiStep()) * 7919u + uint64_t(processor_.uiPlay() + 3) * 104729u +
                   uint64_t(processor_.uiPause() + 7) * 1299709u + uint64_t(processor_.uiBar()) * 15485863u +
                   uint64_t(processor_.startSeq()) * 179424673u + uint64_t(processor_.uiMidiBpm() * 10.0f) * 2038074743u;
    for (int b = 0; b < kette::kBoxes; ++b) sig += uint64_t(processor_.hitCount(b)) * uint64_t(b * 2 + 3) * 2654435761u;
    double flashEnd = 0.0;
    for (int b = 0; b < kette::kBoxes; ++b) flashEnd = std::max(flashEnd, flashUntil_[b]);
    const bool flashing = now < flashEnd + 40.0;  // lit, and the frame that turns it off
    if (sig == liveSig_ && !flashing && now - liveAt_ < 250.0 &&
        livePatch_.showLast(buffer, width, height, kLiveArea, 0.0))
        return;
    liveSig_ = sig;
    liveAt_ = now;
    livePatch_.drawCached(buffer, width, height, kLiveArea, 0.0, [](Graphics&) {}, [&](Graphics& g) { drawLive(g); });
}

// clock line, steps, one cell per box, pattern line
void MainView::drawLive(Graphics& g) {
    const int x0 = 910;
    const auto info = processor_.kitInfo();
    const double now = Time::getMillisecondCounterHiRes();

    // clock
    const auto clock = processor_.activeClock();
    const auto& bpm = processor_.params_.io.bpm;
    String clockText = String(drumio::kModeNames[std::clamp(drumio::Params::ival(processor_.params_.io.mode), 0, 2)])
                       + "  clock: " + drumio::kClockNames[int(clock)];
    if (clock == drumio::Clock::Own) {
        clockText << "  " << String(int(bpm.convertFrom0to1(bpm.getValue()) + 0.5f)) << " bpm";
    } else {
        const float outBpm = processor_.uiMidiBpm();
        clockText << (outBpm > 0.0f ? "  " + String(outBpm, 1) + " bpm" : String("  - no pulses"));
    }
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(22, Font::plain)));
    const int play = processor_.uiPlay();
    if (play != 1) {
        g.setColour(play == 2 ? Colours::yellow : Colours::red);
        clockText = String(play == 2 ? "STARTS NEXT BAR  " : "STOPPED  ") + clockText;
    }
    const uint32_t seq = processor_.startSeq();
    if (seq != startSeq_) {  // (the first look only takes the count: an old start is not news)
        startShownAt_ = startSeq_ == UINT32_MAX ? 0 : Time::getMillisecondCounter();
        startSeq_ = seq;
    }
    if (play != 0 && startShownAt_ != 0 && Time::getMillisecondCounter() - startShownAt_ < 10000) {
        g.setColour(Colours::lightgreen);  // for 10 s after a start: what started it
        clockText = "STARTED BY " + processor_.startCauseText().toUpperCase() + "  " + clockText;
    }
    if (playLabel_ != play) {
        playLabel_ = play;
        if (onPlayChanged) onPlayChanged(play);
        labelChanged_ = true;  // the PLAY / STOP button is in the software paint
    }
    const int pause = processor_.uiPause();
    if (pause >= 0) {
        g.setColour(Colour(0xff4fb3bf));
        clockText = String("PAUSE: ") + kette::pauseName(pause) + "   " + clockText;
    }
    g.drawText(clockText, x0, 48, 500, 30, Justification::left, true);
    g.setColour(Colours::grey);
    g.drawText("bar " + String(processor_.uiBar() + 1), x0 + 500, 48, 96, 30, Justification::right);

    // steps
    const int step = processor_.uiStep();
    const int played = (step + kette::kSteps - 1) % kette::kSteps;  // uiStep is the step about to play
    for (int s = 0; s < kette::kSteps; ++s) {
        g.setColour(s == played ? Colours::orange : (s % 4 == 0 ? Colours::grey : Colours::darkgrey));
        g.fillEllipse(float(x0 + s * 42), 88.0f, 26.0f, 26.0f);
    }

    // one cell per box: flashes on every hit, shows its sample and MIDI note
    // (4 x 150 px end at 1506, left of the SSP's menu buttons at 1529)
    const int cw = 146, ch = 104, cy0 = 128;
    for (int b = 0; b < kette::kBoxes; ++b) {
        const uint32_t n = processor_.hitCount(b);
        if (n != lastHits_[b]) {
            lastHits_[b] = n;
            flashUntil_[b] = now + 90.0;
        }
        const bool lit = now < flashUntil_[b];
        const int x = x0 + (b % 4) * (cw + 4), y = cy0 + (b / 4) * (ch + 4);
        g.setColour(lit ? Colours::orange : Colour(0xff202020));
        g.fillRect(x, y, cw, ch);
        g.setColour(lit ? Colours::black : Colours::orange);
        g.setFont(Font(FontOptions(26, Font::bold)));
        g.drawText(String(b + 1), x + 8, y + 4, 40, 30, Justification::left);
        g.setColour(lit ? Colours::black : Colours::grey);
        g.setFont(Font(FontOptions(18, Font::plain)));
        const int note = drumio::Params::ival(*processor_.params_.io.note[size_t(b)]);
        g.drawText(noteName(note), x + cw - 70, y + 4, 62, 30, Justification::right);
        g.setColour(lit ? Colours::black : Colours::white);
        String sample = info.sampleNames[b];
        if (sample == "-") sample = "test sound";
        sample = sample.upToLastOccurrenceOf(".", false, true);
        // as g.drawFittedText(sample, x + 8, y + 40, cw - 16, ch - 46, topLeft, 3), laid out once per name
        if (!nameLaid_[b] || sample != nameText_[b]) {
            nameGlyphs_[b].clear();
            if (sample.isNotEmpty())
                nameGlyphs_[b].addFittedText(g.getCurrentFont(), sample, float(x + 8), float(y + 40), float(cw - 16),
                                             float(ch - 46), Justification::topLeft, 3);
            nameText_[b] = sample;
            nameLaid_[b] = true;
        }
        nameGlyphs_[b].draw(g);
    }

    // pattern and take, under the cells (the soft buttons start at y 379)
    String line;
    const String pat = processor_.patternName();
    if (pat.isNotEmpty()) line << "pattern: " << pat << "    ";
    line << processor_.takeStatus();
    g.setColour(Colours::grey);
    g.setFont(Font(FontOptions(18, Font::plain)));
    g.drawText(line, x0, 350, 596, 26, Justification::left, true);
}

// ---- editor ----

PluginEditor::PluginEditor(PluginProcessor& p) : base_type(&p), processor_(p) {
    main_ = std::make_shared<MainView>(p);
    main_->onPlayChanged = [this](int play) { rightBtn_.label(play == 0 ? "PLAY" : "STOP"); };
    kits_ = std::make_shared<KitBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_MAKE); },
                                         [this] { setView(V_PATTERNS); });
    wires_ = std::make_shared<WireView>(p);
    make_ = std::make_shared<MakeView>(p, [this] { setView(V_MAIN); });
    box_ = std::make_shared<BoxView>(p);
    patterns_ = std::make_shared<PatternBrowser>(p, [this] { setView(V_MAIN); }, [this] { setView(V_KITS); });
    addView(main_);
    addView(kits_);
    addView(wires_);
    addView(make_);
    addView(box_);
    addView(patterns_);

    leftBtn_.setVisible(false);
    rightBtn_.setVisible(true);
    addAndMakeVisible(rightShiftBtn_);
    addAndMakeVisible(leftShiftBtn_);

    setView(V_MAIN);
    setSize(1600, 480);
}

void PluginEditor::setView(unsigned newView) {
    base_type::setView(newView);
    rightShiftBtn_.label(newView == V_KITS || newView == V_PATTERNS ? "LOAD"
                         : newView == V_MAKE                        ? "MAKE"
                         : newView == V_WIRES                       ? "BOX"
                         : newView == V_BOX                         ? "WIRES"
                                                                    : "KITS");
    rightShiftBtn_.setVisible(true);
    rightBtn_.setVisible(newView == V_MAIN);
    rightBtn_.label(processor_.uiPlay() == 0 ? "PLAY" : "STOP");
    leftShiftBtn_.label(newView == V_MAIN ? "WIRES" : "BACK");
    rightShiftBtn_.toFront(false);
    leftShiftBtn_.toFront(false);
    repaint();
}

void PluginEditor::onRightShiftButton(bool v) {
    ssp::BaseEditor::onRightShiftButton(v);              // button highlight only
    if (!shift_.right(v)) return;          // act on a lone release
    if (view_ == V_KITS) kits_->loadSelected();          // back to main, or on to the maker
    else if (view_ == V_MAKE) make_->make();             // back to main when made
    else if (view_ == V_PATTERNS) patterns_->loadSelected();
    else if (view_ == V_MAIN) setView(V_KITS);
    else if (view_ == V_WIRES) {                          // the box the wires go from
        box_->setBox(wires_->fromBox());
        setView(V_BOX);
    } else if (view_ == V_BOX) {
        wires_->setFromBox(box_->box());
        setView(V_WIRES);
    }
}

void PluginEditor::onRightButton(bool v) {
    ssp::BaseEditor::onRightButton(v);
    if (v || view_ != V_MAIN) return;  // on release, main view only
    processor_.togglePlay();
}

void PluginEditor::onLeftShiftButton(bool v) {
    ssp::BaseEditor::onLeftShiftButton(v);
    if (!shift_.left(v)) return;
    if (view_ == V_MAKE || view_ == V_PATTERNS) setView(V_KITS);
    else setView(view_ == V_MAIN ? V_WIRES : V_MAIN);
}

bool PluginEditor::changedSinceLastPaint() {
    if (view_ == V_MAIN && main_->overlayActive()) {  // the live panel is the overlay's
        const bool handOver = main_->takeRepaint();
        // the kit line (name, loading status) changes on its own while a kit loads
        const auto info = processor_.kitInfo();
        const int64 key = (info.name + "|" + info.status + "|" + String(int(info.loading))).hashCode64();
        const bool kit = key != kitKey_;
        kitKey_ = key;
        return watch_.changed(processor_, double(view_)) || handOver || kit;
    }
    const bool handBack = view_ == V_MAIN && main_->takeRepaint();  // the overlay stopped (not running)
    uint64_t hits = 0;
    for (int b = 0; b < kette::kBoxes; ++b) hits += uint64_t(processor_.hitCount(b)) * uint64_t(b + 3);
    const double now = Time::getMillisecondCounterHiRes();
    if (hits != seenHits_) {
        seenHits_ = hits;
        hitAt_ = now;
    }
    const bool flashing = now - hitAt_ < 150.0;  // a flash lasts 90 ms: paint it on and off
    const bool moved = watch_.changed(processor_, double(view_) + 101.0 * double(processor_.uiStep()));
    return moved || flashing || handBack;
}
