#pragma once

#include "GateClient.h"
#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view, two parts above the encoder row:
//   band map (left): a log frequency axis 20 Hz - 20 kHz, one region per band between the
//     crossover lines, four gain-reduction bars per region (FL FR RL RR) hanging from the top
//     (0..24 dB), the band of the current page highlighted, bypassed / muted bands dimmed;
//   transfer curve (right): input vs output dB of the selected band (the last BAND page shown),
//     with threshold, knee, makeup and a dot at the band's level right now.
// The software image (text, frames, curve) repaints on changes or every 250 ms; the bars and the
// dot are written into the host's image on every frame by overlay().
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void overlay(unsigned char* buffer, int width, int height);  // bars + dot, on every frame

    // band regions in screen x (shared by drawView and overlay)
    struct Map {
        int bands;
        float edge[thrum::kMaxBands + 1];  // x of each region's left edge, then the right end
    };

private:
    Map map() const;
    int selectedBand(int bands) const;  // the curve's band
    bool overlayActive() const;         // overlay() is running: the software paint leaves bars and dot to it
    void takeMeters();
    void drawMap(Graphics& g, const Map& m, bool live);
    void drawCurve(Graphics& g, int band, bool live);
    PluginProcessor& processor_;
    PluginProcessor::UiMeters meters_{};
    float shown_[thrum::kMaxBands][thrum::kLanes] = {};  // displayed reduction, dB
    double lastOverlay_ = 0.0;
    int lastBand_ = 0;
};

class AboutView : public ssp::BaseEditor {
public:
    explicit AboutView(PluginProcessor& p);
    void drawView(Graphics& g) override;
};

// Views: main, about.
//   left shift : ABOUT (main) / BACK (about)
//   left       : BYPASS on / off (main)
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    // SSPApi, after every frame's image is in the host's buffer
    void overlay(unsigned char* buffer, int width, int height) override {
        if (view_ == V_MAIN) main_->overlay(buffer, width, height);
    }

    // for SSPApi's repaint gate: a parameter changed since the last call (encoder, MIDI, recall)
    double minFrameMs() override { return 250.0; }  // the dB readouts
    bool changedSinceLastPaint() override { return takeParamChange(); }
    bool takeParamChange() {
        const uint32_t s = processor_.paramSerial();
        const bool changed = s != seenSerial_;
        seenSerial_ = s;
        return changed;
    }

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;
    void onRightButton(bool) override {}
    void paintOverChildren(Graphics& g) override;
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // draw it once
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }

private:
    enum { V_MAIN, V_ABOUT };
    void updateLeftLabel();
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<AboutView> about_;
    uint32_t seenSerial_ = 0;
    // Both shift buttons together open / close the host's system screen; their releases must
    // not also act here. A shift button counts as held only within kShiftHoldS of its press:
    // the SSP forgets button states when a plugin's screen is hidden, so a release can get lost.
    bool shiftAct(double& mine, double other, bool v);
    double lsAt_ = 0.0, rsAt_ = 0.0;  // press time in seconds, 0 = up
    bool shiftCombo_ = false;
    static constexpr double kShiftHoldS = 5.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
