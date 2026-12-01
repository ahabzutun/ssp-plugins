#include "drumio/DrumIO.h"

#include <algorithm>
#include <cmath>

namespace drumio {

const char* const kModeNames[3] = { "sequencer", "triggers", "both" };
const char* const kClockNames[4] = { "own bpm", "midi", "clock in", "auto" };
const double kUnitSteps[UNIT_COUNT] = { 1.0 / 6.0, 0.5, 1.0, 2.0, 4.0 };
const char* const kUnitNames[UNIT_COUNT] = { "24 ppqn", "1/32", "1/16", "1/8", "1/4" };
const char* const kNotesNames[2] = { "drum map", "pitched" };
const char* const kRunFromNames[5] = { "play", "run input", "run note", "button", "control input" };

namespace {

constexpr float kHigh = 0.2f;  // a trigger: above ~1 V (1.0 = 5 V on the SSP) ...
constexpr float kLow = 0.1f;   // ... and below 0.5 V again before the next one

// rising edge, with hysteresis
bool rises(float v, bool& high) {
    if (!high && v > kHigh) return high = true;
    if (high && v < kLow) high = false;
    return false;
}

// any change of a gate: returns true when `high` changed
bool changes(float v, bool& high) {
    if (!high && v > kHigh) return high = true;
    if (high && v < kLow) {
        high = false;
        return true;
    }
    return false;
}

float velocityOf(float v) { return std::clamp(v, 0.3f, 1.0f); }  // 1.5 V .. 5 V and up

int unitOf(int u) { return std::clamp(u, 0, int(UNIT_COUNT) - 1); }

}  // namespace

// ---- MIDI thread ----

void MidiInbox::note(int note, int velocity) {
    const uint32_t w = write_.load(std::memory_order_relaxed);
    notes_[w % kFifo].store(uint16_t(((note & 0x7f) << 8) | (velocity & 0x7f)), std::memory_order_relaxed);
    write_.store(w + 1, std::memory_order_release);
}

// ---- any thread ----

void DrumIO::prepare(double sampleRate) { sr_ = sampleRate > 0.0 ? sampleRate : 48000.0; }

void DrumIO::fireVoice(int voice, float velocity, bool always) {
    if (voice < 0 || voice >= kMaxVoices || velocity <= 0.0f) return;
    if (always) fireAlways_[size_t(voice)].store(true, std::memory_order_relaxed);
    fire_[size_t(voice)].store(std::max(1, int(std::min(velocity, 1.0f) * 1000.0f)), std::memory_order_release);
}

void DrumIO::stopNow() { stopNow_.store(true, std::memory_order_release); }

void DrumIO::fireControl(int control) {
    if (control >= 0 && control < kMaxControls) fireControls_.fetch_or(1u << control, std::memory_order_release);
}

// ---- audio thread ----

void DrumIO::add(int offset, Event::Type type, int index, float velocity, float semis, double steps) {
    if (count_ >= kMaxEvents) return;
    Event& e = events_[size_t(count_++)];
    e.offset = offset;
    e.type = type;
    e.index = index;
    e.velocity = velocity;
    e.semis = semis;
    e.steps = steps;
}

void DrumIO::transport(int offset, Event::Type type, int index) {
    switch (type) {
        case Event::START:
            running_ = true;
            ppqnCount_ = 0;
            subLeft_ = 0;
            break;
        case Event::CONTINUE: running_ = true; break;
        case Event::RUN:
            if (running_) return;
            running_ = true;
            break;
        case Event::STOP:
            if (!running_ && index == 0) return;  // a STOP button always gets through (it may cut tails)
            running_ = false;
            break;
        case Event::RESET:
            ppqnCount_ = 0;
            subLeft_ = 0;
            break;
        default: return;
    }
    // the own clock steps at once when playing starts or the bar starts again
    if (type != Event::STOP && type != Event::CONTINUE && clock_.source == Clock::Own) ownPhase_ = 1.0;
    add(offset, type, index);
}

void DrumIO::control(const Settings& s, int offset, int index, bool on, int from) {
    if (index == CTL_RUN) {
        if (on) transport(offset, running_ ? Event::STOP : Event::RUN, running_ ? 0 : from);
    } else if (index == CTL_RESET) {
        if (on) transport(offset, Event::RESET);
    } else if (on) {
        add(offset, Event::CONTROL_ON, index);
    } else if (s.held[size_t(index)]) {
        add(offset, Event::CONTROL_OFF, index);
    }
}

void DrumIO::routeNote(const Settings& s, int note, int velocity) {
    if (s.controlBase >= 0 && note >= s.controlBase && note < s.controlBase + s.controls) {
        control(s, 0, note - s.controlBase, velocity > 0, FROM_NOTE);
        return;
    }
    if (velocity == 0 || !outsidePlays(s.mode)) return;  // drums: a note off means nothing
    const float v = float(velocity) / 127.0f;
    if (s.notes == Notes::Pitched) {
        if (s.pitchedVoice >= 0 && s.pitchedVoice < s.voices) add(0, Event::VOICE, s.pitchedVoice, v, float(note - s.root));
        return;
    }
    for (int i = 0; i < s.voices; ++i)
        if (s.voiceNote[size_t(i)] == note) add(0, Event::VOICE, i, v);
}

// One outside pulse as STEP events: every 6th of 24 ppqn, a 16th as it is, and 8ths and
// quarters split into 16ths spaced by the tempo (a pulse that comes early drops the rest).
void DrumIO::pulseSteps(int offset, double steps, double spacing) {
    if (steps < 1.0) {
        const int per = std::max(1, int(std::lround(1.0 / steps)));
        if (ppqnCount_ == 0) add(offset, Event::STEP);
        ppqnCount_ = (ppqnCount_ + 1) % per;
        return;
    }
    add(offset, Event::STEP);
    subLeft_ = spacing > 0.0 ? int(std::lround(steps)) - 1 : 0;
    subLen_ = subIn_ = spacing;
}

void DrumIO::process(const Settings& s, const Inputs& in, int n) {
    count_ = 0;
    wantSteps_ = s.wantSteps;
    const bool outside = outsidePlays(s.mode);
    const double unitMidi = kUnitSteps[unitOf(s.midiUnit)], unitIn = kUnitSteps[unitOf(s.inputUnit)];

    // 1. the clock: MIDI pulses since the last block, which clock leads, the tempo.
    //    MIDI comes once per block: its tempo is averaged over at least two steps.
    const int ticks = midi.ticks_.exchange(0, std::memory_order_relaxed);
    const long gap = long(sr_ * (s.midiUnit >= UNIT_8TH ? 1.6 : 0.6));  // a quarter at 60 BPM: once a second
    if (ticks > 0 && sinceMidiTick_ > gap) {  // (re)starting: a new estimate
        midiHaveFirst_ = false;
        midiAccSamples_ = midiAccSteps_ = 0.0;
    }
    if (ticks > 0) sinceMidiTick_ = 0;
    clock_.midiRunning = sinceMidiTick_ < gap;
    sinceMidiTick_ = std::min(sinceMidiTick_ + long(n), 1L << 30);
    midiSamples_ += n;
    if (ticks > 0) {
        if (midiHaveFirst_) {
            midiAccSamples_ += double(midiSamples_);
            midiAccSteps_ += double(ticks) * unitMidi;
        }
        midiHaveFirst_ = true;
        midiSamples_ = 0;
        if (midiAccSteps_ >= 2.0) {
            const double est = midiAccSamples_ / midiAccSteps_;
            const bool jump = midiStepEst_ <= 0.0 || std::fabs(est - midiStepEst_) > 0.25 * midiStepEst_;
            midiStepEst_ = jump ? est : 0.6 * midiStepEst_ + 0.4 * est;
            midiAccSamples_ = midiAccSteps_ = 0.0;
        }
    }
    Clock source = s.clock;
    if (source == Clock::Auto) source = in.clock ? Clock::Input : clock_.midiRunning ? Clock::Midi : Clock::Own;
    clock_.source = source;
    double sps = sr_ * 60.0 / double(std::max(s.bpm, 1.0f)) / 4.0;
    if (source == Clock::Midi && midiStepEst_ > 0.0) sps = midiStepEst_;
    if (source == Clock::Input && inputPeriod_ > 0.0) sps = inputPeriod_ / unitIn;
    clock_.samplesPerStep = sps;
    clock_.bpm = float(15.0 * sr_ / sps);

    // 2. at the start of the block: MIDI transport, the RUN parameter, notes, fires
    if (stopNow_.exchange(false, std::memory_order_acquire)) transport(0, Event::STOP, 1);
    if (midi.stop_.exchange(false, std::memory_order_acquire)) transport(0, Event::STOP);
    if (midi.start_.exchange(false, std::memory_order_acquire)) {
        transport(0, Event::START);
        midiHaveFirst_ = false;  // a new tempo estimate from here
        midiAccSamples_ = midiAccSteps_ = 0.0;
    }
    if (midi.cont_.exchange(false, std::memory_order_acquire)) transport(0, Event::CONTINUE);
    if (s.run != lastRunParam_) {  // changed (by hand, a preset, MIDI learn); no echo of our own mirror
        lastRunParam_ = s.run;
        if (s.run != running_) transport(0, s.run ? Event::RUN : Event::STOP);
    }
    const uint32_t w = midi.write_.load(std::memory_order_acquire);
    if (w - midi.read_ > uint32_t(MidiInbox::kFifo)) midi.read_ = w - MidiInbox::kFifo;  // overrun: the newest
    for (; midi.read_ != w; ++midi.read_) {
        const uint16_t v = midi.notes_[midi.read_ % MidiInbox::kFifo].load(std::memory_order_relaxed);
        routeNote(s, v >> 8, v & 0x7f);
    }
    for (int i = 0; i < s.voices && i < kMaxVoices; ++i) {
        const int f = fire_[size_t(i)].exchange(0, std::memory_order_acquire);
        if (f <= 0) continue;
        const bool always = fireAlways_[size_t(i)].exchange(false, std::memory_order_relaxed);
        if (outside || always) add(0, Event::VOICE, i, float(f) / 1000.0f);
    }
    const uint32_t ctl = fireControls_.exchange(0, std::memory_order_acquire);
    for (int c = 0; c < s.controls && c < kMaxControls; ++c)
        if (ctl & (1u << c)) control(s, 0, c, true, FROM_BUTTON);
    if (source == Clock::Midi)
        for (int t = 0; t < ticks; ++t) {
            add(0, Event::PULSE, 0, 0.0f, 0.0f, unitMidi);
            if (wantSteps_) pulseSteps(0, unitMidi, midiStepEst_);
        }

    // 3. sample by sample: the inputs, and the steps between pulses
    const double ownInc = 1.0 / sps;
    for (int i = 0; i < n; ++i) {
        if (wantSteps_) {
            if (source == Clock::Own) {
                ownPhase_ += ownInc;
                if (ownPhase_ >= 1.0) {
                    ownPhase_ = std::fmod(ownPhase_ - 1.0, 1.0);
                    add(i, Event::STEP);
                }
            } else if (subLeft_ > 0 && (subIn_ -= 1.0) <= 0.0) {
                --subLeft_;
                subIn_ += subLen_;
                add(i, Event::STEP);
            }
        }
        if (in.run && changes(in.run[i], runHigh_)) transport(i, runHigh_ ? Event::RUN : Event::STOP, runHigh_ ? FROM_INPUT : 0);
        if (in.reset && rises(in.reset[i], resetHigh_)) transport(i, Event::RESET);
        if (in.clock) {
            ++sinceInputPulse_;
            if (rises(in.clock[i], clockHigh_)) {
                const double p = double(sinceInputPulse_);
                if (p < sr_ * 4.0) {  // a gap over 4 s is a restart, not a tempo
                    const bool jump = inputPeriod_ <= 0.0 || std::fabs(p - inputPeriod_) > 0.25 * inputPeriod_;
                    inputPeriod_ = jump ? p : 0.7 * inputPeriod_ + 0.3 * p;
                }
                sinceInputPulse_ = 0;
                if (source == Clock::Input) {
                    add(i, Event::PULSE, 0, 0.0f, 0.0f, unitIn);
                    if (wantSteps_) pulseSteps(i, unitIn, inputPeriod_ / unitIn);
                }
            }
        }
        for (int v = 0; v < s.voices && v < kMaxVoices; ++v) {
            const float* x = in.voice[size_t(v)];
            if (x && rises(x[i], voiceHigh_[size_t(v)]) && outside) add(i, Event::VOICE, v, velocityOf(x[i]));
        }
        for (int c = 0; c < s.controls && c < kMaxControls; ++c) {
            const float* x = in.control[size_t(c)];
            if (x && changes(x[i], controlHigh_[size_t(c)])) control(s, i, c, controlHigh_[size_t(c)], FROM_CONTROL_INPUT);
        }
    }
    // events at the same sample keep the order they were made in; everything was made in order
    // of time already (block start first, then sample by sample)
}

}  // namespace drumio
