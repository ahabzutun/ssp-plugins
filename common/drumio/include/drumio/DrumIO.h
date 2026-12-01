// drumio: how a drum plugin is played. One place for the clock, the transport, MIDI notes and
// trigger inputs, so every drum module behaves the same way. See common/drumio/README.md.
//
//   Mode    what plays: the module's own pattern (Sequencer), only what comes in from outside
//           (Triggers), or both layered (Both).
//   Clock   Own (the module's BPM, free) / MIDI / Clock input / Auto (the input if patched, else
//           MIDI while it runs, else Own). With an outside clock the pattern follows its pulses.
//   Notes   Map: every voice has its own note. Pitched: every note plays one voice, retuned
//           (Root = its own pitch). A block of control notes (run, reset, then the plugin's own)
//           works in both.
//
// Plain C++17, no JUCE: the plugin feeds it MIDI (from its MIDI thread) and its input channels
// (once per block) and gets back what happened in that block as events in time order.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>

namespace drumio {

constexpr int kMaxVoices = 16;   // voices a note or trigger input can play
constexpr int kMaxControls = 8;  // controls (RUN and RESET included)
constexpr int kMaxEvents = 256;  // events per audio block (more are dropped)

// ---- what plays ----------------------------------------------------------------------------

enum class Mode { Sequencer, Triggers, Both };
inline bool patternPlays(Mode m) { return m != Mode::Triggers; }  // the module's own pattern
inline bool outsidePlays(Mode m) { return m != Mode::Sequencer; } // notes, trigger inputs, fire params
extern const char* const kModeNames[3];  // "sequencer", "triggers", "both"

// ---- the clock -----------------------------------------------------------------------------

enum class Clock { Own, Midi, Input, Auto };
extern const char* const kClockNames[4];  // "own bpm", "midi", "clock in", "auto"

// What one clock pulse is worth, in 16th steps: 1/24 quarter (the MIDI standard), a 32nd, a 16th,
// an 8th, a quarter. Teletype's I2M.CLK sends one MIDI clock message per call: 1/32 or slower.
enum Unit { UNIT_24PPQN, UNIT_32ND, UNIT_16TH, UNIT_8TH, UNIT_QUARTER, UNIT_COUNT };
extern const double kUnitSteps[UNIT_COUNT];
extern const char* const kUnitNames[UNIT_COUNT];  // "24 ppqn", "1/32", "1/16", "1/8", "1/4"

// ---- notes ---------------------------------------------------------------------------------

enum class Notes { Map, Pitched };
extern const char* const kNotesNames[2];  // "drum map", "pitched"

// Control notes start at Settings::controlBase. The first two are the same in every plugin and
// handled here; the plugin's own controls (gate, mutate, pause ...) follow from CTL_FIRST_CUSTOM.
enum : int { CTL_RUN = 0, CTL_RESET = 1, CTL_FIRST_CUSTOM = 2 };

// Where a RUN came from: its Event::index (so a plugin can show what started it).
enum RunFrom : int { FROM_PARAM = 0, FROM_INPUT = 1, FROM_NOTE = 2, FROM_BUTTON = 3, FROM_CONTROL_INPUT = 4 };
extern const char* const kRunFromNames[5];  // "play", "run input", "run note", "button", "control input"

// ---- settings: read from the plugin's parameters once per block ----------------------------

struct Settings {
    Mode mode = Mode::Both;
    Clock clock = Clock::Auto;
    float bpm = 120.0f;          // the Own clock
    int midiUnit = UNIT_24PPQN;  // what a MIDI clock pulse is worth
    int inputUnit = UNIT_16TH;   // what a pulse on the Clock input is worth
    bool run = false;            // the RUN parameter: its changes start and stop the transport

    Notes notes = Notes::Map;
    int voices = 0;                           // how many voices the plugin has
    std::array<int, kMaxVoices> voiceNote{};  // Map: each voice's note (-1 = none)
    int pitchedVoice = 0;                     // Pitched: the voice every note plays
    int root = 60;                            // Pitched: the note that plays it at its own pitch
    int controls = 2;                         // controls in use: RUN, RESET and the plugin's own
    int controlBase = 24;                     // the first control note; -1 = no control notes
    std::array<bool, kMaxControls> held{};    // held controls get CONTROL_OFF (note off, input low)

    bool wantSteps = false;  // also send STEP events (for step-based engines, see Event::STEP)
};

// ---- events --------------------------------------------------------------------------------

struct Event {
    enum Type : uint8_t {
        VOICE,        // play voice `index` now: `velocity` 0..1, `semis` from its own pitch
        CONTROL_ON,   // the plugin's control `index` (>= CTL_FIRST_CUSTOM)
        CONTROL_OFF,  // a held control was let go
        PULSE,        // an outside clock pulse worth `steps` 16ths (only while locked)
        STEP,         // one 16th step from whichever clock (only with Settings::wantSteps)
        START,        // MIDI start: play from bar 1
        CONTINUE,     // MIDI continue: play on from where it is
        RUN,          // play (RUN parameter, Run input, run note): the engine's usual way in; `index` = RunFrom
        STOP,         // stop (`index` 1: at once, from a STOP button; 0: the engine's usual way out)
        RESET,        // back to bar 1 (Reset input, reset note)
    };
    int offset = 0;  // sample in the block
    Type type = VOICE;
    int index = 0;
    float velocity = 0.0f;
    float semis = 0.0f;
    double steps = 0.0;
};

// ---- the block's input channels (nullptr = not patched) ------------------------------------

struct Inputs {
    const float* clock = nullptr;  // pulses
    const float* reset = nullptr;  // trigger
    const float* run = nullptr;    // gate: runs while high, stops when low (RUN follows it)
    std::array<const float*, kMaxVoices> voice{};      // trigger inputs: the level is the velocity
    std::array<const float*, kMaxControls> control{};  // trigger or gate inputs for controls
};

// ---- the clock as it is now ----------------------------------------------------------------

struct ClockState {
    Clock source = Clock::Own;    // the one in use (Auto resolved)
    double samplesPerStep = 0.0;  // tempo: samples per 16th
    float bpm = 0.0f;             // the same in quarter notes per minute
    bool midiRunning = false;     // MIDI clock pulses came in the last moment
    bool locked() const { return source != Clock::Own; }  // an outside clock leads
};

// ---- MIDI thread -> audio thread -----------------------------------------------------------

// Lock-free: the MIDI thread writes, DrumIO::process reads.
class MidiInbox {
public:
    void note(int note, int velocity);  // velocity 0 = note off
    void clock() { ticks_.fetch_add(1, std::memory_order_relaxed); }
    void start() { start_.store(true, std::memory_order_release); }
    void stop() { stop_.store(true, std::memory_order_release); }
    void cont() { cont_.store(true, std::memory_order_release); }

private:
    friend class DrumIO;
    static constexpr int kFifo = 128;
    std::array<std::atomic<uint16_t>, kFifo> notes_{};  // note << 8 | velocity
    std::atomic<uint32_t> write_{ 0 };
    uint32_t read_ = 0;
    std::atomic<int> ticks_{ 0 };
    std::atomic<bool> start_{ false }, stop_{ false }, cont_{ false };
};

// ---- the whole thing -----------------------------------------------------------------------

class DrumIO {
public:
    MidiInbox midi;  // feed it from the MIDI thread

    void prepare(double sampleRate);

    // From any thread (soft buttons, MIDI-learned fire parameters, the UI): a voice or a control
    // at the start of the next block. `always`: plays in Sequencer mode too (the module's own
    // screen buttons, so a voice can always be tried out).
    void fireVoice(int voice, float velocity, bool always = false);
    void fireControl(int control);
    void stopNow();  // a STOP button: STOP with index 1 at the next block

    // Audio thread, once per block: what happens in it, in time order.
    void process(const Settings& s, const Inputs& in, int n);
    const Event* begin() const { return events_.data(); }
    const Event* end() const { return events_.data() + count_; }
    int eventCount() const { return count_; }

    const ClockState& clock() const { return clock_; }
    bool running() const { return running_; }  // the transport: mirror it to the RUN parameter

private:
    void add(int offset, Event::Type type, int index = 0, float velocity = 0.0f, float semis = 0.0f,
             double steps = 0.0);
    void transport(int offset, Event::Type type, int index = 0);
    void routeNote(const Settings& s, int note, int velocity);
    void control(const Settings& s, int offset, int index, bool on, int from);
    void pulseSteps(int offset, double steps, double spacing);

    double sr_ = 48000.0;
    std::array<Event, kMaxEvents> events_{};
    int count_ = 0;
    bool wantSteps_ = false;

    // transport
    bool running_ = false;
    bool lastRunParam_ = false;
    bool runHigh_ = false;
    bool resetHigh_ = false;

    // fires from other threads: velocity in 1/1000 per voice (0 = none)
    std::array<std::atomic<int>, kMaxVoices> fire_{};
    std::array<std::atomic<bool>, kMaxVoices> fireAlways_{};
    std::atomic<uint32_t> fireControls_{ 0 };
    std::atomic<bool> stopNow_{ false };

    // trigger inputs
    std::array<bool, kMaxVoices> voiceHigh_{};
    std::array<bool, kMaxControls> controlHigh_{};

    // clock
    ClockState clock_;
    bool clockHigh_ = false;
    long sinceInputPulse_ = 0;
    double inputPeriod_ = 0.0;  // samples between Clock input pulses
    long sinceMidiTick_ = 1L << 30;
    long midiSamples_ = 0;      // since the last block with MIDI clock pulses
    bool midiHaveFirst_ = false;
    double midiAccSamples_ = 0.0, midiAccSteps_ = 0.0, midiStepEst_ = 0.0;

    // STEP events
    double ownPhase_ = 0.0;   // Own clock: steps since the last STEP
    int ppqnCount_ = 0;       // 24 ppqn: pulses since the last STEP
    int subLeft_ = 0;         // 8th / quarter pulses: STEPs still to come after the pulse
    double subIn_ = 0.0, subLen_ = 0.0;  // samples to the next of them, and between them
};

}  // namespace drumio
