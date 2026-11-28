# drumio: how a drum plugin is played

One shared piece for every drum plugin in this repository (Surge, Frond, and the ones to come): the
clock, the transport, MIDI notes, trigger inputs and fire buttons. Each plugin only says what its
voices and controls are, and what its engine does with the events drumio hands it. So every drum
module plays the same way, and a fix here fixes them all.

## What the player sees

Three settings decide everything:

| setting | values | what it means |
|---|---|---|
| **Mode** | sequencer / triggers / both | what plays: the module's own pattern, only what comes in from outside (notes, trigger inputs, fire buttons), or both layered |
| **Clock** | own bpm / midi / clock in / auto | who sets the time. *own bpm*: the module's BPM, free, ignores every clock. *midi*, *clock in*: follow that clock pulse by pulse. *auto* (default): the Clock input if patched, else MIDI clock while it runs, else own bpm |
| **Notes** | drum map / pitched | *drum map*: each voice has its own note (General MIDI by default). *pitched*: every note plays one voice (*Pitched*), retuned; *Root* (default C4 = 60) plays it at its own pitch |

Plus: *MIDI clk* and *Clock in* (what one pulse is worth: 24 ppqn, 1/32, 1/16, 1/8, 1/4; Teletype's
`I2M.CLK` sends one MIDI clock message per call) and *Ctl notes* (where the control notes start).

**Outside hits play at once**, never quantised: right for finger drumming on a controller.

**Control notes** sit together from *Ctl notes* up (default C1 = 24, *off* = none). They work in
every mode and both note layouts:

| note | |
|---|---|
| Ctl notes + 0 | run / stop (toggles) |
| Ctl notes + 1 | reset to bar 1 |
| + 2, + 3 ... | the plugin's own (Frond: gate (held), mutate, undo; Surge: pause now, throw (held)) |

**Transport.** RUN (the parameter), the Run input (a gate: runs while high), the run note, and MIDI
start (from bar 1) / continue / stop all move the same transport; RUN follows it on screen. With an
outside clock the engine decides how it comes in (both Frond and Surge wait for the clock's next
bar line).

**Trigger inputs**: a rising edge above ~1 V; the level is the velocity (1.5 V .. 5 V and up).

## Using it in a plugin

```cpp
// 1. Say what the voices and controls are (PluginProcessor.cpp)
const drumio::Layout& PluginProcessor::ioLayout() {
    static const drumio::Layout layout = [] {
        drumio::Layout l;
        l.voices = { { "Kick", 36 }, { "Snare", 38 }, { "Hat", 42 } };   // name, drum-map note
        l.controls = { { "Fill", false }, { "Mute", true } };            // after run and reset; true = held
        l.bpm = 120.0f;
        return l;
    }();
    return layout;
}

// 2. Its parameters (createParameterLayout), and a drumio::Params in the parameter struct
drumio::addParameters(params, ioLayout());   // or one by one with drumio::Add:: (see below)
drumio::Params io{ vts, ioLayout() };

// 3. MIDI (MIDI thread)
io_.midi.note(n, velocity);   // from handleIncomingMidiMessage, note offs too (velocity 0)
io_.midi.clock(); io_.midi.start(); io_.midi.stop(); io_.midi.cont();
io_.fireVoice(v, velocity);   // MIDI-learned fire buttons; (v, 1, true) for the screen's own buttons

// 4. Every block (audio thread): read the settings, hand over the inputs, play the events
drumio::Settings s = params_.io.read(runParameterIsOn, /*wantSteps*/ false);
drumio::Inputs in;            // nullptr = not patched
in.clock = ...; in.reset = ...; in.run = ...; in.voice[0] = ...; in.control[CTL_FILL] = ...;
io_.process(s, in, n);
engine.setTempo(io_.clock().samplesPerStep);
engine.setPatternOn(drumio::patternPlays(s.mode));
for (const drumio::Event& e : io_) {
    render up to e.offset;
    switch (e.type) {
        case drumio::Event::VOICE: engine.play(e.index, e.velocity, e.semis); break;
        case drumio::Event::PULSE: engine.clockPulse(e.steps); break;   // or STEP (wantSteps)
        case drumio::Event::RUN: ...; case drumio::Event::STOP: ...;    // START, CONTINUE, RESET
        case drumio::Event::CONTROL_ON: ...; case drumio::Event::CONTROL_OFF: ...;
    }
}

// 5. Mirror the transport to the RUN parameter (not on the audio thread), only when it changed
```

Two kinds of engine:

- **Follows pulses** (Frond): read `PULSE` events (`steps` = what the pulse is worth) and
  `clock().locked()`; the engine keeps its own position between pulses.
- **Moves in steps** (Surge): ask for `STEP` events (`read(run, true)`): one per 16th from whichever
  clock, 24 ppqn counted down, 1/8 and 1/4 pulses split into 16ths. Own clock: a step comes at once
  when RUN or RESET arrive.

**Parameter positions.** The SSP keeps MIDI mappings by parameter position. A plugin that already
had clock parameters puts drumio's in their places with `drumio::Add::clock(params, layout)` etc.
and adds the new ones at the end; `Layout`'s `id...` fields and `VoiceDef::noteId` keep old IDs
where the meaning stayed the same, so saved patches keep them.

## Files

- `include/drumio/DrumIO.h`, `src/DrumIO.cpp`: the logic, plain C++17 (no JUCE).
- `include/drumio/Params.h`: the parameters (JUCE + TheTechnobear's parameter classes).
- `tests/`: `cmake -S common/drumio/tests -B build-drumio && cmake --build build-drumio && ./build-drumio/drumio-tests`
- In a plugin's `ssp/CMakeLists.txt`:
  `add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../../common/drumio drumio)` and link `drumio`.
