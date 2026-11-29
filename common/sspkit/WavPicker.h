// A maker screen: browse a folder of WAVs on the card, pick files (in order), MAKE. The left side
// lists folders and WAVs with their lengths; the right side (drawPanel) by default shows what is
// picked, a line on what the make will do, and the maker's progress and status. When a make finishes
// cleanly the picks are cleared and onMade is called (back to the main view); otherwise its status
// stays on screen.
//
//   encoders / up-down : move (encoders a subclass uses for settings excepted)
//   encoder push       : open a folder (".." = up) / pick or unpick a WAV
//   push encoder 2     : pick (or unpick) every WAV in this folder (not with Style::single)
//   right shift        : make() - the editor calls it
//
// Surge's, Frond's and Hypha's makers use the default panel; Spore's (one WAV + analysis settings)
// draws its own.
#pragma once

#include <functional>
#include <map>
#include <vector>

#include "ListCursor.h"

#include "ssp/editors/BaseEditor.h"

namespace sspkit {

class WavPicker : public ssp::BaseEditor {
public:
    struct Style {
        juce::Colour accent = juce::Colours::orange;  // title, selection bar, plan line
        juce::String root;                            // browse inside this folder
        int maxPicks = 16;
        bool single = false;                          // one WAV at a time (a second push replaces it)
        bool keepPicksOnFailure = false;              // a failed make leaves the picks (else cleared)
        double maxSecondsPerFile = 0;                 // a longer file counts this much in the total (0: all)
        int titleW = 220, pathX = 240, pathW = 640;   // header: title box from x 20, folder line
        int countW = 600;                             // "N files, total" line (default panel)
        int shownPicks = 6;                           // picked files listed (default panel)
        float helpFont = 16.0f;                       // bottom line
    };
    struct MakeState {
        bool busy = false;
        float progress = 0;  // 0..1
        juce::String status;
    };

    WavPicker(ssp::BaseProcessor* p, Style style, std::function<void()> onMade);

    void editorShown() override;
    void drawView(juce::Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;

    void make();  // right shift
    const juce::StringArray& picks() const { return picked_; }

protected:
    virtual juce::String title() const = 0;
    virtual bool startMake(const juce::StringArray& files) = 0;
    virtual MakeState makeState() const = 0;
    // a finished make went cleanly: go back
    virtual bool madeCleanly(const juce::String& status) const {
        return status.startsWith("made") && !status.contains("(");
    }

    // settings on encoders: true = this encoder (enc 0-3) is a setting, d = -1 / +1
    virtual bool isSetting(unsigned enc) const { return false; }
    virtual void changeSetting(unsigned enc, int d) {}
    // which encoders' pushes open / pick (default: all but the settings)
    virtual bool pushes(unsigned enc) const { return !isSetting(enc); }

    // the right side
    virtual void drawPanel(juce::Graphics& g, const MakeState& info);
    virtual juce::String plan() const { return {}; }  // default panel: what the make will do ("" = none)
    // default panel, after the "N files" line (font 22 set): settings shown there
    virtual void drawSettings(juce::Graphics& g, int x) {}
    virtual juce::String help() const { return "push: open / pick    push enc 2: pick whole folder"; }

    double seconds(const juce::File& f);  // from the header, cached
    static juce::String duration(double seconds);
    static const juce::Colour kFolder;
    Style style_;

private:
    using base_type = ssp::BaseEditor;
    struct Entry {
        enum Kind { UP, FOLDER, WAV } kind;
        juce::File file;
    };
    void scan();
    void move(int delta);
    void activate(bool wholeFolder);

    std::function<void()> onMade_;
    juce::File folder_;
    std::vector<Entry> entries_;
    juce::StringArray picked_;  // full paths, in the order picked
    std::map<juce::String, double> lengths_;
    ListCursor cursor_;
    bool wasBusy_ = false;
};

}  // namespace sspkit
