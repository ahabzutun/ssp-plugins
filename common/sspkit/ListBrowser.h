// A chooser screen: title and folder at the top, a list of nine rows on the left, a preview of the
// selected entry on the right, soft buttons, and a status line at the bottom. Surge's kits and
// patterns, Frond's kits (and next Hypha's packs, Spore's maps, Trip's packs) are subclasses.
//
//   encoders / up-down buttons : move (header rows are stepped over)
//   encoder push, right shift  : activate the selected entry (loadSelected; the editor calls it on
//                                right shift)
//   soft button 8              : DELETE, push again (SURE?) to delete - when deletable() says so;
//                                any other button disarms
//
// A subclass fills its own entries in scan(), then calls cursor_.centre(i) on what is loaded, and
// answers count() / row(i) for the list. Everything else it may leave to the defaults.
#pragma once

#include "ListCursor.h"

#include "ssp/editors/BaseEditor.h"

namespace sspkit {

class ListBrowser : public ssp::BaseEditor {
public:
    struct Style {
        juce::Colour accent = juce::Colours::orange;  // title, selection bar
        juce::Colour grey = juce::Colours::grey;      // folder line, header rows, status
        int titleW = 200;                             // title box from x 20
        int pathX = 140, pathW = 740;                 // folder line
        float rowFont = 26.0f;                        // monospaced list font
        int y0 = 80;                                  // first row (9 rows of 32 end at 368)
        int listW = 860;                              // selection bar from x 16; text is 20 narrower
        int textX = 26;                               // row text
    };
    struct Row {
        juce::String text;
        juce::Colour colour = juce::Colours::white;  // when not selected
        bool header = false;                         // a label row that can't be selected
    };
    struct Status {
        juce::String text;
        juce::Colour colour;
    };

    ListBrowser(ssp::BaseProcessor* p, juce::String title, Style style);

    void editorShown() override;
    void drawView(juce::Graphics& g) override;
    void onEncoder(unsigned enc, float v) override;
    void onEncoderSwitch(unsigned enc, bool v) override;
    void onUpButton(bool v) override;
    void onDownButton(bool v) override;
    void onButton(unsigned btn, bool v) override;

    // activate the selected entry (encoder push, right shift)
    void loadSelected();

protected:
    // ---- the subclass's list
    virtual void scan() = 0;  // refill the entries; cursor_.centre(i) on what is loaded
    virtual int count() const = 0;
    virtual Row row(int i) const = 0;
    virtual void activate(int i) = 0;
    virtual juce::String subtitle() const { return {}; }  // the folder line

    // ---- the rest of the screen
    virtual bool beforeDraw() { return true; }  // false: stop drawing this frame (it switched view)
    virtual void drawPreview(juce::Graphics&, int selected) {}
    virtual void drawButtons(juce::Graphics&) {}       // soft button labels (DELETE is drawn here)
    virtual Status status() const = 0;                  // the bottom line
    virtual void onSoftButton(unsigned btn, bool v) {}  // after DELETE handling
    // shown under the fixed entries when there is nothing else
    virtual int fixedEntries() const { return 0; }
    virtual juce::String emptyHint() const { return {}; }
    virtual void drawEmptyHint(juce::Graphics& g, int y);  // default: emptyHint() on one grey line

    // ---- delete (soft button 8)
    virtual bool deletable(int i) const { return false; }
    virtual juce::String deleteEntry(int i) { return {}; }  // returns the note shown
    virtual juce::String entryName(int i) const { return row(i).text; }  // in "delete <name> for good"

    // A soft button's label where TheTechnobear's framework puts the button (BaseEditor::
    // setButtonBounds): 4 columns of 100 from x 900, rows of 50 from y 379. Buttons 1-8 = idx 0-7.
    // Right of x 1300 are the host's own labels (shift, arrows): never draw there.
    static void drawSoftLabel(juce::Graphics& g, int idx, const juce::String& text, juce::Colour colour,
                              float fontSize = 22.0f);

    void move(int delta);
    int selected() const { return cursor_.selected; }
    bool valid(int i) const { return i >= 0 && i < count(); }
    void setNote(const juce::String& n) { note_ = n; }

    ListCursor cursor_;
    Style style_;

private:
    using base_type = ssp::BaseEditor;
    void deleteSelected();

    juce::String title_;
    int armed_ = -1;  // entry waiting for the second DELETE push
    juce::String note_;
};

}  // namespace sspkit
