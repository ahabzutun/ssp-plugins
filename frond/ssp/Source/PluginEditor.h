#pragma once

#include "KitBrowser.h"
#include "MakeView.h"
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

private:
    void drawBar(Graphics& g, const PluginProcessor::UiState& u, int n);
    void drawStatus(Graphics& g, const PluginProcessor::UiState& u);
    void drawRoom(Graphics& g, const PluginProcessor::UiState& u, int n);
    PluginProcessor& processor_;
    std::vector<PluginProcessor::UiHit> hits_ = std::vector<PluginProcessor::UiHit>(PluginProcessor::kUiHits);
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

// SOUND: the eight slots as one table (source, pitch, decay, ctrl, level, sample).
//   encoder 1        : slot          encoders 2-4: the three columns lit (push while turning: fine)
//   up / down        : source pitch decay <-> ctrl level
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
class PluginEditor : public ssp::BaseViewEditor {
public:
    explicit PluginEditor(PluginProcessor&);
    ~PluginEditor() override = default;

protected:
    using base_type = ssp::BaseViewEditor;
    void setView(unsigned newView) override;
    void onRightShiftButton(bool v) override;
    void onLeftShiftButton(bool v) override;
    void onLeftButton(bool v) override;
    void onRightButton(bool v) override;

private:
    enum { V_MAIN, V_SETUP, V_KITS, V_MAKE, V_SOUND };
    PluginProcessor& processor_;
    std::shared_ptr<MainView> main_;
    std::shared_ptr<SetupView> setup_;
    std::shared_ptr<SoundView> sound_;
    std::shared_ptr<KitBrowser> kits_;
    std::shared_ptr<MakeView> make_;
    // Both shift buttons together open / close the host's system screen; their releases must
    // not also act here. A shift button counts as held only within kShiftHoldS of its press:
    // the SSP forgets button states when a plugin's screen is hidden, so a release can get lost.
    bool shiftAct(double& mine, double other, bool v);
    double lsAt_ = 0.0, rsAt_ = 0.0;  // press time in seconds, 0 = up
    bool shiftCombo_ = false;
    static constexpr double kShiftHoldS = 5.0;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PluginEditor)
};
