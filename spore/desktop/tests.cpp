// Engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "spore/Analyse.h"
#include "spore/Engine.h"
#include "spore/Freeze.h"
#include "kette/Kit.h"

using namespace spore;

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);    \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static void test(const char* name, const std::function<void()>& f) {
    const int before = failures;
    f();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
}

struct Out {
    std::array<std::vector<float>, 4> ch;
    float rms(int c, size_t from = 0) const {
        double sum = 0.0;
        for (size_t i = from; i < ch[size_t(c)].size(); ++i) sum += double(ch[size_t(c)][i]) * ch[size_t(c)][i];
        const size_t n = ch[size_t(c)].size() - from;
        return n ? float(std::sqrt(sum / double(n))) : 0.0f;
    }
    float peak() const {
        float p = 0.0f;
        for (const auto& c : ch)
            for (float v : c) p = std::max(p, std::isfinite(v) ? std::abs(v) : 1e9f);
        return p;
    }
};

// renders `samples` in blocks of 100 (not a multiple of the control block on purpose)
static Out run(Engine& e, int samples) {
    Out o;
    for (auto& c : o.ch) c.assign(size_t(samples), 0.0f);
    for (int pos = 0; pos < samples; pos += 100) {
        const int n = std::min(100, samples - pos);
        float* out[4] = {&o.ch[0][size_t(pos)], &o.ch[1][size_t(pos)], &o.ch[2][size_t(pos)], &o.ch[3][size_t(pos)]};
        e.render(out, n);
    }
    return o;
}

static Settings still() {  // partials stay at home, no Doppler, no air: easy to reason about
    Settings s;
    s.speed = 0.0f;
    s.doppler = 0.0f;
    s.air = 0.0f;
    return s;
}

static Engine make(const Map& m, const Settings& s) {
    Engine e;
    e.prepare(48000.0f);
    e.set(s);
    e.setMap(&m);
    return e;
}

int main() {
    const Map harmonic = makeHarmonicMap(110.0f, 48, 4.0f);

    test("harmonic map: 48 lanes, low to high, loudness normalised", [&] {
        CHECK(harmonic.lanes == 48);
        CHECK(harmonic.frames == 801);
        CHECK(std::abs(harmonic.f(10, 0) - 110.0f) < 0.01f);
        CHECK(std::abs(harmonic.f(10, 47) - 48 * 110.0f) < 0.1f);
        double mean = 0.0;  // sqrt of the summed squares per frame, averaged: 1
        for (int fr = 0; fr < harmonic.frames; ++fr) {
            double e = 0.0;
            for (int l = 0; l < kLanes; ++l) e += double(harmonic.a(fr, l)) * harmonic.a(fr, l);
            mean += std::sqrt(e);
        }
        CHECK(std::abs(mean / harmonic.frames - 1.0) < 0.02);
        CHECK(harmonic.a(10, 48) == 0.0f);
    });

    test("parse .utu: tracks, fundamental, unknown keys skipped", [] {
        const std::string text = R"({ "version": 1, "type": "VutuPartials", "fundamental": 220.5,
            "params": { "tuning": null, "quantize": false, "list": [1, "a", {"x": []}] },
            "p1": { "time": [0, 1], "amp": [0.5, 0.5], "freq": [440, 440], "bw": [0.2, 0.2], "phase": [0, 0] },
            "p0": { "time": [0, 0.5, 1], "amp": [0, 2, 0], "freq": [220, 220, 221], "bw": [0, 0, 0], "phase": [0, 0, 0] } })";
        Map m;
        std::string err;
        CHECK(parseUtu(text, "t", m, err));
        CHECK(err.empty());
        CHECK(std::abs(m.fundamental - 220.5f) < 1e-4f);
        CHECK(m.lanes == 2);
        CHECK(m.frames == 201);
        CHECK(std::abs(m.f(100, 0) - 220.0f) < 0.01f);  // lowest lane first
        CHECK(std::abs(m.a(100, 1) / m.a(100, 0) - 0.25f) < 1e-4f);  // 0.5 against 2: balance kept
        CHECK(std::abs(m.b(100, 1) - 0.2f) < 1e-5f);
    });

    test("parse .utu: errors", [] {
        Map m;
        std::string err;
        CHECK(!parseUtu("{ \"p0\": { \"time\": [0, 1], ", "t", m, err));
        CHECK(!err.empty());
        CHECK(!parseUtu("{ \"fundamental\": 100 }", "t", m, err));
        CHECK(!loadUtu("/nonexistent/x.utu", m, err));
    });

    test("lanes: tracks one after another share lanes; more than 64 at once are dropped", [] {
        std::vector<Track> tracks;
        for (int k = 0; k < 100; ++k) {  // 100 tracks, 10 at a time
            const float t0 = float(k / 10);
            tracks.push_back({{t0, t0 + 0.9f}, {100.0f + k, 100.0f + k}, {1, 1}, {0, 0}});
        }
        Map m;
        std::string err;
        CHECK(buildMap(tracks, 100.0f, "seq", m, err));
        CHECK(m.lanes == 10);
        CHECK(m.tracksDropped == 0);
        tracks.clear();
        for (int k = 0; k < 70; ++k) tracks.push_back({{0, 1}, {100.0f + k, 100.0f + k}, {1, 1}, {0, 0}});
        CHECK(buildMap(tracks, 100.0f, "many", m, err));
        CHECK(m.lanes == 64);
        CHECK(m.tracksDropped == 6);
    });

    test("silent without a gate, and without a map", [&] {
        Engine e = make(harmonic, still());
        CHECK(run(e, 9600).peak() == 0.0f);
        Engine f = make(harmonic, still());
        f.setMap(nullptr);
        f.gate(true);
        CHECK(run(f, 9600).peak() == 0.0f);
    });

    test("gate plays, release fades to silence, no clipping or NaN", [&] {
        Settings s = still();
        s.decay = 0.3f;
        Engine e = make(harmonic, s);
        e.gate(true);
        const Out on = run(e, 48000);
        CHECK(on.rms(0, 9600) > 0.01f);
        CHECK(on.peak() <= 1.0f);
        e.gate(false);
        run(e, 48000);
        CHECK(run(e, 4800).peak() < 1e-4f);
    });

    test("deterministic: same settings, same output", [&] {
        Settings s;
        s.field = Field::Drift;
        s.speed = 0.5f;
        Engine a = make(harmonic, s), b = make(harmonic, s);
        a.gate(true);
        b.gate(true);
        const Out x = run(a, 24000), y = run(b, 24000);
        CHECK(x.ch[2] == y.ch[2]);
    });

    test("pitch: +12 semitones doubles every partial", [&] {
        Settings s = still();
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 960);
        const float f0 = e.lanes()[0].freq, f5 = e.lanes()[5].freq;
        s.pitch = 12.0f;
        e.set(s);
        run(e, 960);
        CHECK(std::abs(e.lanes()[0].freq / f0 - 2.0f) < 1e-3f);
        CHECK(std::abs(e.lanes()[5].freq / f5 - 2.0f) < 1e-3f);
        e.setVoct(-12.0f);
        run(e, 960);
        CHECK(std::abs(e.lanes()[0].freq / f0 - 1.0f) < 1e-3f);
    });

    test("count 1 plays only the lowest lane; tilt down lowers the centroid", [&] {
        Settings s = still();
        s.count = 1;
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 9600);
        CHECK(std::abs(e.centroid() - 110.0f) < 1.0f);
        CHECK(e.lanes()[1].amp == 0.0f);
        s.count = kLanes;
        e.set(s);
        run(e, 9600);
        const float flat = e.centroid();
        s.tilt = -12.0f;
        e.set(s);
        run(e, 9600);
        CHECK(e.centroid() < 0.6f * flat);
    });

    test("odd/even: +1 removes even harmonics", [&] {
        Settings s = still();
        s.oddEven = 1.0f;
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 9600);
        CHECK(e.lanes()[0].amp > 0.0f);   // 1st
        CHECK(e.lanes()[1].amp == 0.0f);  // 2nd
        CHECK(e.lanes()[2].amp > 0.0f);   // 3rd
    });

    test("quad: lane 0 at home sits in front; theta 90 deg turns it to the right", [&] {
        Settings s = still();
        s.count = 1;
        Engine e = make(harmonic, s);
        e.gate(true);
        Out o = run(e, 24000);
        CHECK(o.rms(0, 9600) > 0.01f);
        CHECK(std::abs(o.rms(0, 9600) - o.rms(1, 9600)) < 0.05f * o.rms(0, 9600));
        CHECK(o.rms(2, 9600) < 0.01f * o.rms(0, 9600));
        s.theta = 1.5707963f;
        e.set(s);
        o = run(e, 24000);
        CHECK(o.rms(1, 9600) > 10.0f * o.rms(0, 9600));
        CHECK(o.rms(3, 9600) > 10.0f * o.rms(2, 9600));
        CHECK(std::abs(o.rms(1, 9600) - o.rms(3, 9600)) < 0.05f * o.rms(1, 9600));
    });

    test("image: a partial to the right reaches the right side first; behind is quieter in stereo", [&] {
        auto lag = [&](float image) {  // samples by which R leads L, lane 0 turned 60 deg right
            Settings s = still();
            s.count = 1;
            s.quad = false;
            s.image = image;
            s.theta = 1.0471976f;
            Engine e = make(harmonic, s);
            e.gate(true);
            const Out o = run(e, 24000);
            int best = 0;
            double bestV = -1e30;
            for (int d = -40; d <= 40; ++d) {  // R[t] against L[t + d]
                double v = 0.0;
                for (size_t t = 9600; t < 19200; ++t) v += double(o.ch[1][t]) * o.ch[0][t + size_t(d + 40) - 40];
                if (v > bestV) {
                    bestV = v;
                    best = d;
                }
            }
            return best;
        };
        CHECK(lag(0.0f) == 0);
        const int l1 = lag(1.0f);  // 0.7 ms x sin 60 deg = 0.61 ms = 29 samples
        CHECK(l1 >= 25 && l1 <= 33);
        Settings s = still();
        s.count = 1;
        s.quad = false;
        Engine front = make(harmonic, s);
        s.theta = 3.1415927f;  // lane 0 behind
        Engine back = make(harmonic, s);
        front.gate(true);
        back.gate(true);
        run(front, 9600);
        run(back, 9600);
        const float ratio = back.lanes()[0].amp / front.lanes()[0].amp;
        CHECK(ratio > 0.55f && ratio < 0.7f);
    });

    test("stereo: outputs 3 and 4 stay silent", [&] {
        Settings s = still();
        s.quad = false;
        Engine e = make(harmonic, s);
        e.gate(true);
        const Out o = run(e, 24000);
        CHECK(o.rms(0) > 0.01f && o.rms(1) > 0.01f);
        CHECK(o.rms(2) == 0.0f && o.rms(3) == 0.0f);
    });

    test("rotate field moves partials; reset brings them home", [&] {
        Settings s = still();
        s.speed = 0.25f;  // a quarter turn per second
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 48000);
        CHECK(e.lanes()[0].x > 0.6f);  // front -> right after 1 s, clockwise
        e.resetSpace();
        s.speed = 0.0f;
        e.set(s);
        run(e, 64);
        CHECK(std::abs(e.lanes()[0].x) < 0.01f && e.lanes()[0].y > 0.69f);
    });

    test("loop off: the map plays once, then silence with the gate still high", [&] {
        Settings s = still();
        s.loop = Loop::Off;
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 48000 * 3);
        CHECK(e.envelope() > 0.0f);
        run(e, 48000 * 2);  // past 4 s
        CHECK(e.envelope() == 0.0f);
        e.gate(false);
        e.gate(true);  // a new gate starts it again
        run(e, 4800);
        CHECK(e.envelope() > 0.0f);
    });

    test("doppler: moving partials change pitch, still ones don't", [&] {
        Settings s = still();
        s.field = Field::Wave;
        s.speed = 1.0f;
        s.doppler = 1.0f;
        s.count = 1;
        Engine e = make(harmonic, s);
        e.gate(true);
        float lo = 1e9f, hi = 0.0f;
        for (int k = 0; k < 100; ++k) {
            run(e, 480);
            lo = std::min(lo, e.lanes()[0].freq);
            hi = std::max(hi, e.lanes()[0].freq);
        }
        CHECK(hi / lo > 1.05f);
        s.speed = 0.0f;
        e.set(s);
        run(e, 48000);  // the Doppler ratio glides back
        CHECK(std::abs(e.lanes()[0].freq - 110.0f) < 0.01f);
    });

    test("every home and field stays finite and inside the room", [&] {
        for (int h = 0; h < int(Home::Count); ++h)
            for (int f = 0; f < int(Field::Count); ++f) {
                Settings s;
                s.home = Home(h);
                s.field = Field(f);
                s.speed = 1.0f;
                s.drive = 1.0f;
                s.level = 1.0f;
                Engine e = make(harmonic, s);
                e.gate(true);
                const Out o = run(e, 48000);
                CHECK(o.peak() <= 1.0f);
                for (const auto& l : e.lanes()) CHECK(std::hypot(l.x, l.y) <= 1.61f);
            }
    });

    test("pulses: off does nothing; on, lanes fire by the bell and sound without a gate", [&] {
        Settings s = still();
        Engine e = make(harmonic, s);
        CHECK(e.pulse() == 0);  // pulses off
        s.pulses = true;
        s.pulseAmount = 1.0f;
        s.pulseCenter = 0.0f;
        s.pulseWidth = 0.1f;
        e.set(s);
        CHECK(e.pulseChance(0) > 0.99f);
        CHECK(e.pulseChance(63) < 1e-6f);
        CHECK(e.pulseChance(10) < e.pulseChance(1));
        int fired = 0;
        for (int k = 0; k < 20; ++k) fired += e.pulse();
        CHECK(fired >= 20);  // lane 0 fires every time
        const Out o = run(e, 9600);
        CHECK(o.rms(0) > 0.001f);
        CHECK(e.lanes()[0].pulse > 0.0f);
        CHECK(e.lanes()[40].amp == 0.0f);  // far from the bell: never fired
        run(e, 48000 * 3);                 // the pulses decay (no gate held)
        CHECK(e.envelope() < 1e-3f);
    });

    test("pulses: same seed, same pulses", [&] {
        Settings s;
        s.pulses = true;
        Engine a = make(harmonic, s), b = make(harmonic, s);
        for (int k = 0; k < 50; ++k) CHECK(a.pulse() == b.pulse());
    });

    test("modulator: index 0 is bit-identical to no modulator; FM and Ring change the sound", [&] {
        Settings s = still();
        s.count = 1;
        Engine plain = make(harmonic, s);
        s.modRatio = 1.5f;
        Engine zero = make(harmonic, s);
        plain.gate(true);
        zero.gate(true);
        const Out a = run(plain, 9600), b = run(zero, 9600);
        CHECK(a.ch[0] == b.ch[0]);
        for (Mod mode : {Mod::Fm, Mod::Ring}) {
            s.mod = mode;
            s.modIndex = 0.7f;
            Engine m = make(harmonic, s);
            m.gate(true);
            const Out c = run(m, 9600);
            CHECK(c.peak() <= 1.0f && c.rms(0) > 0.01f);
            double diff = 0.0;
            for (size_t k = 4800; k < 9600; ++k) diff += std::abs(c.ch[0][k] - a.ch[0][k]);
            CHECK(diff > 10.0);
        }
    });

    test("freeze (hold) stops the playheads; still (freeze) stops the partials", [&] {
        Settings s;
        s.speed = 0.5f;
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 4800);
        s.hold = true;
        s.freeze = true;
        e.set(s);
        run(e, 64);
        const float head = e.playhead(), x = e.lanes()[0].x, y = e.lanes()[0].y;
        run(e, 48000);
        CHECK(e.playhead() == head);
        CHECK(e.lanes()[0].x == x && e.lanes()[0].y == y);
        CHECK(e.envelope() > 0.0f);  // still sounding
        s.hold = s.freeze = false;
        e.set(s);
        run(e, 4800);
        CHECK(e.playhead() > head);
        CHECK(e.lanes()[0].x != x);
    });

    test("freeze captures the spectrum: a playable sound that ignores time, loop and new gates", [&] {
        Settings s = still();
        s.loop = Loop::Off;
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 24000);  // 0.5 s into the map
        s.hold = true;
        e.set(s);
        run(e, 64);
        CHECK(e.frozen());
        const float a3 = e.lanes()[3].amp, f3 = e.lanes()[3].freq;
        CHECK(a3 > 0.0f);
        run(e, 48000 * 5);  // past the end of the map (4 s) with Loop off: still sounding
        CHECK(std::abs(e.lanes()[3].amp - a3) < 1e-4f && e.lanes()[3].freq == f3);
        e.gate(false);
        run(e, 48000 * 2);
        CHECK(e.envelope() < 1e-3f);  // the gate closes it
        e.gate(true);                 // and opens it again: the same snapshot
        run(e, 9600);
        CHECK(std::abs(e.lanes()[3].amp - a3) < 1e-3f);
        e.setVoct(12.0f);             // transposed by V/Oct
        run(e, 960);
        CHECK(std::abs(e.lanes()[3].freq / f3 - 2.0f) < 1e-3f);
        float peak = 0.0f;            // normalised: the loudest partial is 1 before shaping
        for (const auto& l : e.lanes()) peak = std::max(peak, l.amp);
        CHECK(peak > 0.1f);
        s.hold = false;
        e.set(s);
        run(e, 960);
        CHECK(!e.frozen());
    });

    test("freeze switched on before anything sounds captures as soon as something does", [&] {
        Settings s = still();
        s.hold = true;
        Engine e = make(harmonic, s);  // frozen from the start: the first capture is empty
        e.gate(true);
        run(e, 9600);
        CHECK(e.lanes()[0].amp > 0.0f);
        const float a0 = e.lanes()[0].amp;
        run(e, 48000 * 2);  // and then it holds
        CHECK(std::abs(e.lanes()[0].amp - a0) < 1e-4f);
    });

    test("save a freeze: steady tracks -> a map that plays the same partials -> a 24-bit WAV", [&] {
        Settings s = still();
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 24000);
        s.hold = true;
        e.set(s);
        run(e, 64);
        float f[kLanes], a[kLanes], b[kLanes];
        e.frozenSpectrum(f, a, b);
        double loud = 0.0;
        for (float v : a) loud += double(v) * v;
        CHECK(std::abs(std::sqrt(loud) - 1.0) < 0.01);  // loudness 1, like a map
        const auto tracks = frozenTracks(f, a, b, 2.0f);
        CHECK(tracks.size() == 48);
        Map m;
        std::string err;
        CHECK(buildMap(tracks, harmonic.fundamental, "frozen", m, err));
        CHECK(std::abs(m.f(50, 3) - f[3]) < 0.01f && std::abs(m.a(50, 3) / m.a(50, 0) - a[3] / a[0]) < 1e-3f);
        std::vector<float> l, r;
        renderSteady(m, s, 1.0f, 0.5f, 48000.0f, l, r);
        float peak = 0.0f;
        for (size_t i = 0; i < l.size(); ++i) peak = std::max({peak, std::abs(l[i]), std::abs(r[i])});
        CHECK(l.size() == 72000 && std::abs(peak - 0.89f) < 1e-3f);
        const std::string path = "/tmp/spore-test-freeze.wav";
        CHECK(ahz::writeWav(path, { l, r }, 48000, ahz::WavFormat::Pcm24, err, true));
        kette::Sample back;
        CHECK(kette::loadWav(path, back, err));
        CHECK(back.data.size() == 72000 && back.sampleRate == 48000.0f);
        std::remove(path.c_str());
        // a restored capture plays without a new capture
        Engine g = make(harmonic, s);  // FREEZE on from the start
        g.restoreFrozen(f, a, b);
        g.gate(true);
        run(g, 9600);
        CHECK(std::abs(g.lanes()[3].freq - f[3]) < 0.01f && g.lanes()[3].amp > 0.0f);
    });

    test("filter: lowpass, highpass and bandpass by octaves above the fundamental, following pitch", [&] {
        auto amps = [&](Filter f, float cutoff, float voct) {
            Settings s = still();
            s.filter = f;
            s.cutoff = cutoff;
            s.slope = 24.0f;
            Engine e = make(harmonic, s);
            e.setVoct(voct);
            e.gate(true);
            run(e, 9600);
            return e.lanes();
        };
        const auto flat = amps(Filter::Off, 0.0f, 0.0f);
        const auto lp = amps(Filter::Lowpass, 2.0f, 0.0f);  // cutoff at harmonic 4
        CHECK(std::abs(lp[0].amp / flat[0].amp - 1.0f) < 0.01f);    // harmonic 1: passes
        CHECK(std::abs(lp[3].amp / flat[3].amp - 0.7071f) < 0.01f); // at the cutoff: -3 dB
        CHECK(lp[7].amp / flat[7].amp < 0.07f);                     // an octave above: ~-24 dB
        const auto hp = amps(Filter::Highpass, 2.0f, 0.0f);
        CHECK(hp[0].amp / flat[0].amp < 0.01f && hp[15].amp / flat[15].amp > 0.95f);
        const auto bp = amps(Filter::Bandpass, 2.0f, 0.0f);
        CHECK(bp[3].amp / flat[3].amp > 0.99f && bp[0].amp < bp[3].amp && bp[15].amp < bp[3].amp);
        // an octave up on V/Oct moves the cutoff with it: harmonic 4 still sits at -3 dB
        const auto up = amps(Filter::Lowpass, 2.0f, 12.0f), upFlat = amps(Filter::Off, 0.0f, 12.0f);
        CHECK(std::abs(up[3].amp / upFlat[3].amp - 0.7071f) < 0.01f);
    });

    test("limiter: nothing above the ceiling, whatever the settings", [&] {
        for (float ceilingDb : {-6.0f, -12.0f, 0.0f}) {
            Settings s;  // the loudest things at once: chord snap, contrast, resonance, level 1, drive
            s.level = 1.0f;
            s.chord = 1.0f;
            s.chordType = 0;
            s.contrast = 1.0f;
            s.resonance = 1.0f;  // (no filter: the resonance alone does nothing; kept for the mix)
            s.drive = 0.5f;
            s.ceilingDb = ceilingDb;
            Engine e = make(harmonic, s);
            e.gate(true);
            float most = 0.0f, peak = 0.0f;  // the largest reduction the limiter reported
            double sum = 0.0;
            std::vector<float> b0(100), b1(100), b2(100), b3(100);
            float* out[4] = {b0.data(), b1.data(), b2.data(), b3.data()};
            for (int k = 0; k < 960; ++k) {
                e.render(out, 100);
                most = std::min(most, e.limiterDb());
                for (int j = 0; j < 100; ++j) {
                    peak = std::max({peak, std::abs(b0[j]), std::abs(b1[j]), std::abs(b2[j]), std::abs(b3[j])});
                    sum += double(b0[j]) * b0[j];
                }
            }
            const float ceil = std::pow(10.0f, ceilingDb / 20.0f);
            CHECK(peak <= ceil + 1e-6f);
            CHECK(std::sqrt(sum / 96000.0) > 0.05 * ceil);  // turned down, not silenced
            if (ceilingDb < 0.0f) CHECK(most < -1.0f);      // and it says so
        }
    });

    test("limiter: below the ceiling the sound passes untouched, 1.5 ms later", [&] {
        Settings s = still();
        s.level = 0.05f;
        Engine on = make(harmonic, s);
        s.limiter = false;
        Engine off = make(harmonic, s);
        on.gate(true);
        off.gate(true);
        const Out a = run(on, 9600), b = run(off, 9600);
        const size_t ahead = 72;  // 1.5 ms at 48 kHz
        for (size_t k = 1000; k < 9600; k += 37) CHECK(a.ch[0][k] == b.ch[0][k - ahead]);
        CHECK(on.limiterDb() == 0.0f);
    });

    // ---- spectral shaping and chords ----
    auto shaped = [&](const std::function<void(Settings&)>& set) {
        Settings s = still();
        s.lpg = false;
        s.distance = 0.0f;
        set(s);
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 9600);
        return e.lanes();
    };
    auto loudness = [](const std::array<Engine::Lane, kLanes>& ls) {
        double e = 0.0;
        for (const auto& l : ls) e += double(l.amp) * l.amp;
        return std::sqrt(e);
    };
    auto centroidOf = [](const std::array<Engine::Lane, kLanes>& ls) {
        double a = 0.0, f = 0.0;
        for (const auto& l : ls) {
            a += l.amp;
            f += l.amp * l.freq;
        }
        return a > 0.0 ? f / a : 0.0;
    };

    test("shape: neutral settings change nothing", [&] {
        const auto a = shaped([](Settings&) {});
        const auto b = shaped([](Settings& s) { s.chordType = 7; s.chordRoot = 5; s.chordMode = ChordMode::Split; });
        for (int l = 0; l < kLanes; ++l) CHECK(a[size_t(l)].amp == b[size_t(l)].amp && a[size_t(l)].freq == b[size_t(l)].freq);
    });

    test("shape: formant moves the colour, not the pitches; loudness kept", [&] {
        // 32 harmonics of 110 Hz with a formant peak at harmonic 6 (660 Hz)
        std::vector<Track> tracks;
        for (int n = 1; n <= 32; ++n) {
            const float a = std::exp(-0.5f * std::pow(std::log2(float(n) / 6.0f) / 0.4f, 2.0f)) + 0.01f;
            tracks.push_back({{0, 2}, {110.0f * n, 110.0f * n}, {a, a}, {0, 0}});
        }
        Map vowel;
        std::string err;
        CHECK(buildMap(tracks, 110.0f, "vowel", vowel, err));
        auto play = [&](float formant) {
            Settings s = still();
            s.lpg = false;
            s.distance = 0.0f;
            s.formant = formant;
            Engine e = make(vowel, s);
            e.gate(true);
            run(e, 9600);
            return e.lanes();
        };
        const auto flat = play(0.0f), up = play(1.0f);
        int peakFlat = 0, peakUp = 0;
        for (int l = 0; l < 32; ++l) {
            CHECK(up[size_t(l)].freq == flat[size_t(l)].freq);  // pitches stay
            if (flat[size_t(l)].amp > flat[size_t(peakFlat)].amp) peakFlat = l;
            if (up[size_t(l)].amp > up[size_t(peakUp)].amp) peakUp = l;
        }
        CHECK(peakFlat == 5 && peakUp == 11);  // the peak moves from harmonic 6 to 12
        CHECK(std::abs(loudness(up) / loudness(flat) - 1.0) < 0.01);
    });

    test("shape: shift adds the same Hz to every partial", [&] {
        const auto flat = shaped([](Settings&) {});
        const auto sh = shaped([](Settings& s) { s.shift = 0.5f; });
        for (int l : {0, 5, 30}) CHECK(std::abs(sh[size_t(l)].freq - flat[size_t(l)].freq - 55.0f) < 0.05f);
    });

    test("shape: contrast sharpens or flattens, loudness kept; blur smooths", [&] {
        const auto flat = shaped([](Settings&) {});
        const auto sharp = shaped([](Settings& s) { s.contrast = 1.0f; });
        const auto soft = shaped([](Settings& s) { s.contrast = -1.0f; });
        CHECK(sharp[0].amp / sharp[9].amp > 3.0f * flat[0].amp / flat[9].amp);
        CHECK(soft[0].amp / soft[9].amp < 0.5f * flat[0].amp / flat[9].amp);
        CHECK(std::abs(loudness(sharp) / loudness(flat) - 1.0) < 0.01);
        Settings odd = still();
        (void)odd;
        const auto holes = shaped([](Settings& s) { s.oddEven = 1.0f; });  // even harmonics silent ...
        CHECK(holes[1].amp == 0.0f);
        const auto blurred = shaped([](Settings& s) { s.blur = 1.0f; s.contrast = 0.0f; });
        CHECK(blurred[0].amp / blurred[1].amp < flat[0].amp / flat[1].amp);  // ... blur evens neighbours out
    });

    test("chord snap: at 1 every partial sits on a chord note; at 0.5 halfway", [&] {
        const auto c = shaped([](Settings& s) { s.chord = 1.0f; s.chordType = 5; });  // minor on A (110 Hz)
        for (int l = 0; l < 48; ++l) {
            const float semis = 12.0f * std::log2(c[size_t(l)].freq / 110.0f);
            const int pc = ((int(std::lround(semis)) % 12) + 12) % 12;
            CHECK(std::abs(semis - std::round(semis)) < 0.01f);
            CHECK(pc == 0 || pc == 3 || pc == 7);
        }
        // harmonic 5 (550 Hz, C#) is 1 semitone above C (minor third): halfway is 0.5 semitone down
        // harmonic 5 (550 Hz) is 0.863 semitones above C, the minor third: halfway is 0.43 down
        const auto h = shaped([](Settings& s) { s.chord = 0.5f; s.chordType = 5; });
        const float toC = 12.0f * std::log2(550.0f / (110.0f * std::exp2(27.0f / 12.0f)));
        CHECK(std::abs(12.0f * std::log2(550.0f / h[4].freq) - 0.5f * toC) < 0.01f);
    });

    test("chord split: partials go to the chord's voices, transposed; root follows", [&] {
        const auto c = shaped([](Settings& s) { s.chord = 1.0f; s.chordType = 4; s.chordMode = ChordMode::Split; });
        // lanes 0, 1, 2 -> root, +4, +7 semitones
        CHECK(std::abs(c[0].freq - 110.0f) < 0.01f);
        CHECK(std::abs(c[1].freq - 220.0f * std::exp2(4.0f / 12.0f)) < 0.05f);
        CHECK(std::abs(c[2].freq - 330.0f * std::exp2(7.0f / 12.0f)) < 0.05f);
        CHECK(std::abs(c[3].freq - 440.0f) < 0.01f);
        const auto r = shaped([](Settings& s) { s.chord = 1.0f; s.chordType = 4; s.chordRoot = 5; });  // snap on D
        const float semis = 12.0f * std::log2(r[0].freq / (110.0f * std::exp2(5.0f / 12.0f)));
        const int pc = ((int(std::lround(semis)) % 12) + 12) % 12;
        CHECK(pc == 0 || pc == 4 || pc == 7);
    });

    test("chord: harmonics snaps to whole multiples of the root", [&] {
        const auto c = shaped([](Settings& s) { s.stretch = 0.5f; s.chord = 1.0f; s.chordType = kChordTypes - 1; });
        for (int l = 0; l < 20; ++l) {
            const float n = c[size_t(l)].freq / 110.0f;
            CHECK(std::abs(n / std::round(n) - 1.0f) < 1e-4f);
        }
    });

    test("shimmer detunes partials a little, and only when on", [&] {
        Settings s = still();
        Engine e = make(harmonic, s);
        e.gate(true);
        run(e, 4800);
        CHECK(std::abs(e.lanes()[3].freq - 440.0f) < 0.01f);
        s.shimmer = 1.0f;
        e.set(s);
        float lo = 1e9f, hi = 0.0f;
        for (int k = 0; k < 50; ++k) {
            run(e, 960);
            lo = std::min(lo, e.lanes()[3].freq);
            hi = std::max(hi, e.lanes()[3].freq);
        }
        CHECK(hi > lo * 1.002f);                       // it moves
        CHECK(hi < 440.0f * 1.03f && lo > 440.0f / 1.03f);  // within ~50 cents
    });

    test("FM runs on the lowest 16 partials only", [&] {
        // below the clipper everything adds up linearly, so "FM minus plain" must be the same
        // with 16 partials as with all 48 when FM leaves partials 17+ alone
        auto diff = [&](int count) {
            Settings s = still();
            s.level = 0.05f;
            s.count = count;
            Engine plain = make(harmonic, s);
            s.modIndex = 0.5f;
            s.modRatio = 1.5f;
            Engine fm = make(harmonic, s);
            plain.gate(true);
            fm.gate(true);
            const Out a = run(fm, 4800), b = run(plain, 4800);
            std::vector<float> d(4800);
            for (size_t k = 0; k < d.size(); ++k) d[k] = a.ch[0][k] - b.ch[0][k];
            return d;
        };
        const auto d16 = diff(16), d64 = diff(64);
        double size = 0.0, err = 0.0;
        for (size_t k = 0; k < d16.size(); ++k) {
            size += std::abs(d16[k]);
            err += std::abs(d16[k] - d64[k]);
        }
        CHECK(size > 1.0);          // FM does something
        CHECK(err < 1e-3 * size);   // and nothing above partial 16
    });

    // ---- analysis ----
    auto tone = [](std::vector<std::pair<float, float>> partials, float seconds, float noise) {
        std::vector<float> x(size_t(48000 * seconds));
        kette::Rng r;
        for (size_t i = 0; i < x.size(); ++i) {
            const double t = double(i) / 48000.0;
            float v = 0.0f;
            for (const auto& [f, a] : partials) v += a * float(std::sin(2.0 * 3.14159265358979 * f * t));
            x[i] = v + noise * (2.0f * r.uniform() - 1.0f);
        }
        return x;
    };
    auto trackNear = [](const Analysis& an, float freq, float& meanAmp, float& meanBw) {
        for (const auto& t : an.tracks) {
            const float mid = t.freq[t.freq.size() / 2];
            if (std::abs(mid - freq) < 3.0f && t.time.back() - t.time.front() > 0.5f) {
                double a = 0, b = 0;
                for (size_t i = 2; i + 2 < t.amp.size(); ++i) {
                    a += t.amp[i];
                    b += t.bw[i];
                }
                meanAmp = float(a / double(t.amp.size() - 4));
                meanBw = float(b / double(t.amp.size() - 4));
                return true;
            }
        }
        return false;
    };

    test("analyse: three sines come back with their pitch, level and no noise", [&] {
        const auto x = tone({{220.0f, 0.5f}, {440.0f, 0.25f}, {660.0f, 0.125f}}, 1.5f, 0.0f);
        Analysis an;
        std::string err;
        CHECK(analyse(x.data(), x.size(), 48000.0f, AnalyseSettings{}, an, err));
        float a = 0, b = 0;
        CHECK(trackNear(an, 220.0f, a, b) && std::abs(a - 0.5f) < 0.03f && b < 0.1f);
        CHECK(trackNear(an, 440.0f, a, b) && std::abs(a - 0.25f) < 0.02f && b < 0.1f);
        CHECK(trackNear(an, 660.0f, a, b) && std::abs(a - 0.125f) < 0.01f && b < 0.1f);
        CHECK(std::abs(an.fundamental - 220.0f) < 1.0f);
        CHECK(an.tracks.size() <= 6);  // no junk tracks
    });

    test("analyse: noise reads as noisy", [&] {
        const auto x = tone({{440.0f, 0.02f}}, 1.0f, 0.3f);
        Analysis an;
        std::string err;
        AnalyseSettings s;
        s.floorDb = -30.0f;
        CHECK(analyse(x.data(), x.size(), 48000.0f, s, an, err));
        double bw = 0;
        size_t n = 0;
        for (const auto& t : an.tracks)
            for (float v : t.bw) {
                bw += v;
                ++n;
            }
        CHECK(n > 0 && bw / double(n) > 0.3);
    });

    test("analyse: silence and empty input fail cleanly; .utu round trip", [&] {
        Analysis an;
        std::string err;
        std::vector<float> zero(48000, 0.0f);
        CHECK(!analyse(zero.data(), zero.size(), 48000.0f, AnalyseSettings{}, an, err));
        CHECK(!analyse(nullptr, 0, 48000.0f, AnalyseSettings{}, an, err));
        const auto x = tone({{110.0f, 0.4f}, {330.0f, 0.2f}}, 1.0f, 0.0f);
        CHECK(analyse(x.data(), x.size(), 48000.0f, AnalyseSettings{}, an, err));
        Map m;
        CHECK(parseUtu(utuText(an, "two \"sines\"", AnalyseSettings{}), "rt", m, err));
        CHECK(m.lanes >= 2 && m.tracksDropped == 0);
        CHECK(std::abs(m.fundamental - 110.0f) < 1.0f);
        CHECK(std::abs(m.f(100, 0) - 110.0f) < 1.0f && std::abs(m.f(100, 1) - 330.0f) < 1.0f);
        CHECK(std::abs(m.a(100, 1) / m.a(100, 0) - 0.5f) < 0.05f);
    });

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? 1 : 0;
}
