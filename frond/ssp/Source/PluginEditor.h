#pragma once

#include "FramePatch.h"
#include "FrondGL.h"
#include "KitBrowser.h"
#include "MakeView.h"
#include "GateClient.h"
#include "ShiftKeys.h"
#include "PluginProcessor.h"
#include "ssp/editors/BaseEditor.h"
#include "ssp/editors/BaseViewEditor.h"
#include "ssp/editors/LineParamEditor.h"

using namespace juce;

// Main view: the plugin's own drawing across the top, one row of four parameters per page
// (up / down change the page, the encoders the values), soft buttons below.
class MainView : public ssp::LineParamEditor {
public:
    explicit MainView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void drawGL(int width, int height);  // the host's OpenGL pass (UI thread, after drawView)
    // the status column, ~10 times a second, drawn into the host's frame; while this runs the
    // software paint leaves it out, and the GPU geometry is built in drawGL instead of in the paint
    // (so it keeps its pace when the paint gets rare). FramePatch.h, Dec 2026.
    void overlay(unsigned char* buffer, int width, int height);
    bool overlayActive() const { return overlay_.active(); }
    bool takeRepaint() { return overlay_.takeRepaint(); }

private:
    void build(const PluginProcessor::UiState& u, bool gpu, double t0);  // geo_ from the engine's state
    sspkit::OverlayState overlay_;
    sspkit::FramePatch statusPatch_;
    void buildBar(const PluginProcessor::UiState& u, int n);   // into geo_
    void buildRoom(const PluginProcessor::UiState& u, int n);  // into geo_
    void paintGeometry(Graphics& g);                           // software fallback
    void drawLabels(Graphics& g);
    void drawStatus(Graphics& g, const PluginProcessor::UiState& u);
    FrondGL gl_;
    GLGeometry geo_;
    // the view's own clock (seconds), for the shaders' animation; engine time -> view time
    const double clock0_ = Time::getMillisecondCounterHiRes();
    float now() const { return float((Time::getMillisecondCounterHiRes() - clock0_) * 0.001); }
    float buildNow_ = 0.0f;   // when the geometry was built
    double engineAt_ = 0.0;   // the engine's seconds then
    float birthOf(double engineSeconds) const { return buildNow_ - float(engineAt_ - engineSeconds); }
    double lastPos_ = 0.0;    // the playhead's speed, steps per second, measured between builds
    float lastPosT_ = 0.0f, stepsPerSecond_ = 0.0f;
    double lastGL_ = 0.0, lastBuild_ = 0.0;
    bool builtForGpu_ = false, glSeen_ = false;
    PluginProcessor& processor_;
    std::vector<PluginProcessor::UiHit> hits_ = std::vector<PluginProcessor::UiHit>(PluginProcessor::kUiHits);
    std::vector<PluginProcessor::UiLeaf> leaves_ = std::vector<PluginProcessor::UiLeaf>(PluginProcessor::kUiLeaves);
    uint32_t lastBlocks_ = 0;
    double lastBlocksChange_ = 0;  // ms; audio counts as stopped after 500 ms without a block
};

// SETUP: the settings you set once (clock, transport, feel, voices, room extras, MIDI notes),
// one row of four encoders per page as on the main view, with the MIDI map alongside.
class SetupView : public ssp::LineParamEditor {
public:
    explicit SetupView(PluginProcessor& p);
    void drawView(Graphics& g) override;

private:
    PluginProcessor& processor_;
};

// SOUND: the eight slots as one table (source, pitch, decay, ctrl, level, cutoff, reso, filter,
// sample).
//   encoder 1        : slot          encoders 2-4: the three columns lit (push while turning: fine)
//   up / down        : the three columns before / after
//   push encoder 1, soft buttons 1-8: play the slot
class SoundView : public ssp::BaseEditor {
public:
    explicit SoundView(PluginProcessor& p);
    void drawView(Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;
    void onButton(unsigned btn, bool v) override;

private:
    RangedAudioParameter* column(int slot, int col) const;  // col 0..4: source pitch decay ctrl level
    PluginProcessor& processor_;
    int slot_ = 2, set_ = 0;
    bool held_[4] = {};
};

// Views: main, setup, kits, kit maker, sound.
//   main : right shift KITS, left shift SETUP, right arrow SOUND, left arrow STOP
//   kits : right shift LOAD, left shift BACK      maker: right shift MAKE, left shift BACK (to kits)
//   setup, sound: left shift BACK
//   both shifts together: the host's system (MIDI learn) screen
class PluginEditor : public ssp::BaseViewEditor, public sspkit::GateClient {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;
    void drawGL(int width, int height) override;
    void reportRender(float ms) override { processor_.reportRender(ms); }
    // repaint gate: repaint as soon as a parameter (encoder, MIDI, CV, recall) or the view changed,
    // otherwise every 100 ms; while the main view's overlay draws the status (Dec 2026), every 250 ms
    bool changedSinceLastPaint() override {
        const bool handOver = view_ == V_MAIN && main_->takeRepaint();
        return watch_.changed(processor_, double(view_)) || handOver;
    }
    double minFrameMs() override {
        // the CPU meter is the overlay's: a paint a second is a safety net
        return view_ == V_MAIN && main_->overlayActive() && !processor_.cpuMeter().idle() ? 1000.0 : 100.0;
    }
    void overlay(unsigned char* buffer, int width, int height) override {
        if (view_ != V_MAIN) return;
        main_->overlay(buffer, width, height);
        if (main_->overlayActive()) cpuPatch_.draw(buffer, width, height, processor_.cpuMeter());  // (FramePatch.h)
    }

protected:
    using base_type = ssp::BaseViewEditor;
    // the CPU meter in the title line, over every view
    void paintOverChildren(Graphics& g) override {  // while the overlay runs it draws the meter
        if (!(view_ == V_MAIN && main_->overlayActive())) drawCpuMeter(g, processor_.cpuMeter());
    }
    // BaseViewEditor::drawView draws the current view, and JUCE paints it again as a visible child:
    // every view was drawn twice per frame. Here only the child paint draws it.
    void drawView(Graphics& g) override { ssp::BaseEditor::drawView(g); }
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;
    void onRightButton(bool v) override;

private:
    enum { V_MAIN, V_SETUP, V_KITS, V_MAKE, V_SOUND };
    sspkit::ParamWatch watch_;  // parameters + view at the last software paint
    sspkit::CpuMeterPatch cpuPatch_;  // the CPU meter while the main view's overlay runs
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<SetupView> setup_;
    std::shared_ptr<SoundView> sound_;
    std::shared_ptr<KitBrowser> kits_;
    std::shared_ptr<MakeView> make_;
    sspkit::ShiftKeys shift_;  // both together open the host's MIDI learn screen: act on a lone release
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
