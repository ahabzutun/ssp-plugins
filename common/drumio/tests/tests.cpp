// drumio-tests: the clock, transport, notes and trigger inputs, without a plugin around them.
#include <cmath>
#include <cstdio>
#include <functional>
#include <string>
#include <vector>

#include "drumio/DrumIO.h"

using namespace drumio;

namespace {

constexpr double kSr = 48000.0;
constexpr int kBlock = 128;
int failures = 0;

void test(const char* name, const std::function<bool()>& f) {
    const bool ok = f();
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", name);
    if (!ok) ++failures;
}

Settings drums(int voices = 3) {
    Settings s;
    s.voices = voices;
    for (int i = 0; i < voices; ++i) s.voiceNote[size_t(i)] = 36 + 2 * i;  // 36 38 40
    s.controls = 4;
    s.held[2] = true;  // control 2 is a gate
    return s;
}

// all events of `blocks` blocks, offsets made absolute
struct Rec {
    int at;
    Event e;
};
std::vector<Rec> run(DrumIO& io, const Settings& s, int blocks, const std::function<void(int, Inputs&)>& feed = {}) {
    std::vector<Rec> out;
    for (int b = 0; b < blocks; ++b) {
        Inputs in;
        if (feed) feed(b, in);
        io.process(s, in, kBlock);
        for (const Event& e : io) out.push_back({ b * kBlock + e.offset, e });
    }
    return out;
}
std::vector<int> times(const std::vector<Rec>& r, Event::Type t) {
    std::vector<int> v;
    for (const auto& x : r)
        if (x.e.type == t) v.push_back(x.at);
    return v;
}

}  // namespace

int main() {
    test("own clock: a STEP every 16th at the BPM, the first at once on RUN", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.clock = Clock::Own;
        s.bpm = 120.0f;  // 6000 samples a 16th
        s.wantSteps = true;
        s.run = true;
        const auto r = run(io, s, 400);
        const auto st = times(r, Event::STEP);
        const auto rn = times(r, Event::RUN);
        bool ok = rn.size() == 1 && rn[0] == 0 && st.size() >= 8 && st[0] == 0;
        for (size_t i = 1; i < st.size(); ++i) ok = ok && std::abs(st[i] - st[i - 1] - 6000) <= 1;
        return ok && io.running() && std::fabs(io.clock().bpm - 120.0f) < 0.01f;
    });

    test("RUN parameter: changes start and stop; the mirrored value is no new event", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.run = true;
        auto r = run(io, s, 2);
        bool ok = times(r, Event::RUN).size() == 1;
        // a stop note (run control toggles), then the plugin mirrors running() = false into RUN
        io.midi.note(24, 100);
        r = run(io, s, 1);
        ok = ok && times(r, Event::STOP).size() == 1 && !io.running();
        s.run = false;  // the mirror
        r = run(io, s, 2);
        return ok && r.empty();
    });

    test("MIDI clock 24 ppqn: PULSEs, a STEP every 6th, tempo after two steps", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.clock = Clock::Midi;
        s.wantSteps = true;
        std::vector<Rec> all;
        for (int b = 0; b < 200; ++b) {  // 3 ticks every 3 blocks: 384 samples per 3 ticks -> a 16th = 768
            if (b % 3 == 0)
                for (int t = 0; t < 3; ++t) io.midi.clock();
            Inputs in;
            io.process(s, in, kBlock);
            for (const Event& e : io) all.push_back({ b * kBlock + e.offset, e });
        }
        const auto p = times(all, Event::PULSE), st = times(all, Event::STEP);
        return p.size() == 201 && st.size() == 34 && std::fabs(io.clock().samplesPerStep - 768.0) < 1.0
               && io.clock().source == Clock::Midi;
    });

    test("Clock input 1/8: a STEP on the pulse and one half way to the next", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.clock = Clock::Auto;  // the patched input wins
        s.inputUnit = UNIT_8TH;
        s.wantSteps = true;
        std::vector<float> x(kBlock);
        const auto r = run(io, s, 200, [&](int b, Inputs& in) {
            for (int i = 0; i < kBlock; ++i) {
                const int t = b * kBlock + i;
                x[size_t(i)] = (t % 2000) < 100 ? 1.0f : 0.0f;  // an 8th every 2000 samples
            }
            in.clock = x.data();
        });
        const auto st = times(r, Event::STEP);
        // the first pulse has no tempo yet: from the second on, steps every 1000 samples
        bool ok = io.clock().source == Clock::Input && std::fabs(io.clock().samplesPerStep - 1000.0) < 1.0;
        int even = 0;
        for (size_t i = 2; i < st.size(); ++i) even += std::abs(st[i] - st[i - 1] - 1000) <= 1;
        return ok && even >= int(st.size()) - 4;
    });

    test("notes: drum map, velocities, mode filters them, controls always work", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        io.midi.note(38, 127);
        io.midi.note(40, 64);
        io.midi.note(41, 100);  // no voice
        auto r = run(io, s, 1);
        bool ok = r.size() == 2 && r[0].e.index == 1 && r[0].e.velocity == 1.0f && r[1].e.index == 2
                  && std::fabs(r[1].e.velocity - 64.0f / 127.0f) < 1e-6f;
        s.mode = Mode::Sequencer;
        io.midi.note(36, 100);
        io.midi.note(26, 100);  // control 2 on
        io.midi.note(26, 0);    // and off (a held control)
        r = run(io, s, 1);
        return ok && r.size() == 2 && r[0].e.type == Event::CONTROL_ON && r[0].e.index == 2
               && r[1].e.type == Event::CONTROL_OFF;
    });

    test("notes: pitched mode plays one voice, Root = its own pitch", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.notes = Notes::Pitched;
        s.pitchedVoice = 1;
        s.root = 60;
        io.midi.note(67, 90);
        io.midi.note(48, 90);
        io.midi.note(25, 90);  // reset control: still a control
        const auto r = run(io, s, 1);
        return r.size() == 3 && r[0].e.index == 1 && r[0].e.semis == 7.0f && r[1].e.semis == -12.0f
               && r[2].e.type == Event::RESET;
    });

    test("trigger inputs: rising edge, level = velocity (at least 0.3), Triggers mode passes", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.mode = Mode::Triggers;
        std::vector<float> x(kBlock, 0.0f);
        x[10] = x[11] = 0.6f;
        x[50] = 0.25f;
        const auto r = run(io, s, 1, [&](int, Inputs& in) { in.voice[0] = x.data(); });
        return r.size() == 2 && r[0].at == 10 && std::fabs(r[0].e.velocity - 0.6f) < 1e-6f && r[1].at == 50
               && r[1].e.velocity == 0.3f;
    });

    test("fires from other threads; `always` plays in Sequencer mode, others don't", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.mode = Mode::Sequencer;
        io.fireVoice(0, 0.5f);
        io.fireVoice(1, 0.8f, true);
        io.fireControl(3);
        const auto r = run(io, s, 1);
        return r.size() == 2 && r[0].e.type == Event::VOICE && r[0].e.index == 1 && r[1].e.type == Event::CONTROL_ON
               && r[1].e.index == 3;
    });

    test("Run input: a gate starts and stops; MIDI start / continue / stop", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        std::vector<float> g(kBlock, 0.0f);
        for (int i = 20; i < 80; ++i) g[size_t(i)] = 1.0f;
        auto r = run(io, s, 1, [&](int, Inputs& in) { in.run = g.data(); });
        bool ok = r.size() == 2 && r[0].e.type == Event::RUN && r[0].at == 20 && r[1].e.type == Event::STOP;
        io.midi.start();
        r = run(io, s, 1);
        ok = ok && r.size() == 1 && r[0].e.type == Event::START && io.running();
        io.midi.stop();
        io.midi.cont();
        r = run(io, s, 1);
        return ok && r.size() == 2 && r[0].e.type == Event::STOP && r[1].e.type == Event::CONTINUE && io.running();
    });

    test("auto clock: own BPM without MIDI or input, MIDI while it runs, own again after", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        run(io, s, 2);
        bool ok = io.clock().source == Clock::Own;
        for (int b = 0; b < 20; ++b) {
            io.midi.clock();
            run(io, s, 1);
        }
        ok = ok && io.clock().source == Clock::Midi;
        run(io, s, 300);  // 0.8 s without pulses
        return ok && io.clock().source == Clock::Own;
    });

    test("RUN says where it came from: Play, Run input, run note, button", [] {
        DrumIO io;
        io.prepare(kSr);
        Settings s = drums();
        s.run = true;  // the Play parameter
        auto r = run(io, s, 1);
        bool ok = r.size() == 1 && r[0].e.type == Event::RUN && r[0].e.index == FROM_PARAM;
        io.stopNow();
        run(io, s, 1);
        io.midi.note(24, 100);  // the run note
        r = run(io, s, 1);
        ok = ok && r.size() == 1 && r[0].e.type == Event::RUN && r[0].e.index == FROM_NOTE;
        io.midi.note(24, 100);  // toggles: a stop
        run(io, s, 1);
        io.fireControl(CTL_RUN);  // a screen button / learned toggle
        r = run(io, s, 1);
        ok = ok && r.size() == 1 && r[0].e.type == Event::RUN && r[0].e.index == FROM_BUTTON;
        io.stopNow();
        run(io, s, 1);
        std::vector<float> g(kBlock, 1.0f);
        r = run(io, s, 1, [&](int, Inputs& in) { in.run = g.data(); });
        return ok && r.size() == 1 && r[0].e.type == Event::RUN && r[0].e.index == FROM_INPUT;
    });

    std::printf("\n%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
