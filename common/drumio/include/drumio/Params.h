// drumio parameters: the settings every drum plugin shows for the clock, the mode and notes, made
// and read the same way everywhere. Needs JUCE and TheTechnobear's parameter classes (the SSP
// plugins have both); DrumIO.h itself does not.
//
//   const drumio::Layout io = ...;              // voices, controls, defaults (see below)
//   drumio::addParameters(layout, io);          // in createParameterLayout() (or one by one: Add::)
//   drumio::Params ioParams(vts, io);           // a member, after the parameters exist
//   io_.process(ioParams.read(runParam), inputs, n);   // every block
#pragma once

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include <juce_audio_processors/juce_audio_processors.h>

#include "drumio/DrumIO.h"
#include "ssp/controls/BaseParameter.h"

namespace drumio {

struct VoiceDef {
    const char* name;      // "Kick"
    int note;              // its drum-map note by default (General MIDI: 36 kick, 38 snare, 42 closed hat ...)
    const char* noteId = nullptr;  // its note parameter's ID; nullptr = Layout::idNotePrefix + 1, 2, ...
};

struct ControlDef {
    const char* name;  // "Gate"
    bool held;         // a gate (note off / input low let it go), not a trigger
};

// What a plugin declares. The parameter IDs can be changed so a plugin keeps the ones its saved
// presets already use (Surge's per-box "note1".."note8", say).
struct Layout {
    std::vector<VoiceDef> voices;      // up to kMaxVoices
    std::vector<ControlDef> controls;  // the plugin's own, after RUN and RESET (up to kMaxControls - 2)

    Mode mode = Mode::Both;
    Clock clock = Clock::Auto;
    float bpm = 120.0f, bpmMin = 40.0f, bpmMax = 300.0f;
    int midiUnit = UNIT_24PPQN, inputUnit = UNIT_16TH;
    int pitchedVoice = 0, root = 60;
    int controlBase = 24;  // C1; -1 = no control notes

    std::string idMode = "io_mode", idClock = "io_clock", idBpm = "bpm", idMidiUnit = "io_midiunit",
                idInputUnit = "io_inunit", idNotes = "io_notes", idPitchedVoice = "io_pvoice", idRoot = "io_root",
                idControlBase = "io_ctlnote", idNotePrefix = "io_note";

    std::string noteId(size_t voice) const {
        return voices[voice].noteId ? std::string(voices[voice].noteId) : idNotePrefix + std::to_string(voice + 1);
    }
};

// "C1", "F#3": note names with middle C = C4 (note 60)
inline juce::String noteName(int note) {
    static const char* names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (note < 0) return "off";
    return juce::String(names[note % 12]) + juce::String(note / 12 - 1);
}

// Each parameter on its own, so a plugin can put each one where an older one was: the SSP keeps
// MIDI mappings by parameter position, and new parameters only ever go at the end.
// A new plugin simply calls addParameters() for all of them.
struct Add {
    using ParameterLayout = juce::AudioProcessorValueTreeState::ParameterLayout;
    static void choice(ParameterLayout& p, const std::string& id, const char* name, const char* const* names,
                       int count, int def) {
        juce::StringArray a;
        for (int i = 0; i < count; ++i) a.add(names[i]);
        p.add(std::make_unique<ssp::BaseChoiceParameter>(juce::String(id), name, a, def));
    }
    static void mode(ParameterLayout& p, const Layout& l) { choice(p, l.idMode, "Mode", kModeNames, 3, int(l.mode)); }
    static void clock(ParameterLayout& p, const Layout& l) { choice(p, l.idClock, "Clock", kClockNames, 4, int(l.clock)); }
    static void bpm(ParameterLayout& p, const Layout& l) {
        p.add(std::make_unique<ssp::BaseFloatParameter>(juce::String(l.idBpm), "BPM", l.bpmMin, l.bpmMax, l.bpm));
    }
    static void midiUnit(ParameterLayout& p, const Layout& l) {
        choice(p, l.idMidiUnit, "MIDI clk", kUnitNames, UNIT_COUNT, l.midiUnit);
    }
    static void inputUnit(ParameterLayout& p, const Layout& l) {
        choice(p, l.idInputUnit, "Clock in", kUnitNames, UNIT_COUNT, l.inputUnit);
    }
    static void notes(ParameterLayout& p, const Layout& l) { choice(p, l.idNotes, "Notes", kNotesNames, 2, 0); }
    static void pitchedVoice(ParameterLayout& p, const Layout& l) {
        juce::StringArray v;
        for (const auto& d : l.voices) v.add(d.name);
        p.add(std::make_unique<ssp::BaseChoiceParameter>(juce::String(l.idPitchedVoice), "Pitched", v, l.pitchedVoice));
    }
    static void root(ParameterLayout& p, const Layout& l) {
        p.add(std::make_unique<ssp::BaseIntParameter>(juce::String(l.idRoot), "Root", 0.0f, 127.0f, float(l.root)));
    }
    static void controlBase(ParameterLayout& p, const Layout& l) {
        juce::StringArray n{ "off" };
        for (int i = 0; i < 120; ++i) n.add(noteName(i) + " " + juce::String(i));
        p.add(std::make_unique<ssp::BaseChoiceParameter>(juce::String(l.idControlBase), "Ctl notes", n, l.controlBase + 1));
    }
    static void voiceNote(ParameterLayout& p, const Layout& l, size_t voice) {
        p.add(std::make_unique<ssp::BaseIntParameter>(juce::String(l.noteId(voice)),
                                                      juce::String(l.voices[voice].name) + " note", 0.0f, 127.0f,
                                                      float(l.voices[voice].note)));
    }
};

inline void addParameters(juce::AudioProcessorValueTreeState::ParameterLayout& p, const Layout& l) {
    Add::mode(p, l);
    Add::clock(p, l);
    Add::bpm(p, l);
    Add::midiUnit(p, l);
    Add::inputUnit(p, l);
    Add::notes(p, l);
    Add::pitchedVoice(p, l);
    Add::root(p, l);
    Add::controlBase(p, l);
    for (size_t i = 0; i < l.voices.size(); ++i) Add::voiceNote(p, l, i);
}

// The parameters, found again by ID, and read into Settings every block.
class Params {
public:
    using Parameter = juce::RangedAudioParameter;

    Params(juce::AudioProcessorValueTreeState& vts, const Layout& l)
        : mode(get(vts, l.idMode)), clock(get(vts, l.idClock)), bpm(get(vts, l.idBpm)),
          midiUnit(get(vts, l.idMidiUnit)), inputUnit(get(vts, l.idInputUnit)), notes(get(vts, l.idNotes)),
          pitchedVoice(get(vts, l.idPitchedVoice)), root(get(vts, l.idRoot)), controlBase(get(vts, l.idControlBase)) {
        for (size_t i = 0; i < l.voices.size() && i < size_t(kMaxVoices); ++i)
            note.push_back(&get(vts, l.noteId(i)));
        controls_ = std::min(kMaxControls, CTL_FIRST_CUSTOM + int(l.controls.size()));
        for (size_t i = 0; i < l.controls.size() && CTL_FIRST_CUSTOM + i < size_t(kMaxControls); ++i)
            held_[CTL_FIRST_CUSTOM + i] = l.controls[i].held;
    }

    Parameter &mode, &clock, &bpm, &midiUnit, &inputUnit, &notes, &pitchedVoice, &root, &controlBase;
    std::vector<Parameter*> note;  // each voice's drum-map note

    // run: the plugin's RUN parameter. wantSteps: STEP events for a step-based engine.
    Settings read(bool run, bool wantSteps = false) const {
        Settings s;
        s.mode = Mode(std::clamp(ival(mode), 0, 2));
        s.clock = Clock(std::clamp(ival(clock), 0, 3));
        s.bpm = val(bpm);
        s.midiUnit = ival(midiUnit);
        s.inputUnit = ival(inputUnit);
        s.run = run;
        s.notes = Notes(std::clamp(ival(notes), 0, 1));
        s.voices = int(note.size());
        for (size_t i = 0; i < note.size(); ++i) s.voiceNote[i] = ival(*note[i]);
        s.pitchedVoice = ival(pitchedVoice);
        s.root = ival(root);
        s.controls = controls_;
        s.controlBase = ival(controlBase) - 1;  // choice 0 = off
        s.held = held_;
        s.wantSteps = wantSteps;
        return s;
    }

    static float val(Parameter& p) { return p.convertFrom0to1(p.getValue()); }
    static int ival(Parameter& p) { return int(std::lround(val(p))); }

private:
    static Parameter& get(juce::AudioProcessorValueTreeState& vts, const std::string& id) {
        auto* p = vts.getParameter(juce::String(id));
        jassert(p != nullptr);  // addParameters() with the same Layout first
        return *p;
    }
    int controls_ = CTL_FIRST_CUSTOM;
    std::array<bool, kMaxControls> held_{};
};

}  // namespace drumio
