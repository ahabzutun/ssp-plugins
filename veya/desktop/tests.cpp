// Engine tests for Veya (plain asserts with messages; exit code 1 on the first failure).
//   ./build-desktop/veya-tests
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "veya/Engine.h"
#include "veya/Lane.h"
#include "veya/Tuning.h"
#include "veya/Warp.h"
#include "veya/Scala.h"
#include "veya/Mod.h"

namespace {

constexpr float kSr = 48000.0f;
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}
void check(bool ok, const std::string& what) { check(ok, what.c_str()); }

std::vector<float> tones(int n, std::initializer_list<float> freqs, float level = 0.15f, float noise = 0.0f) {
    std::vector<float> x(size_t(n), 0.0f);
    std::mt19937 rng(7);
    std::normal_distribution<float> g(0.0f, 1.0f);
    float ph = 0.3f;
    for (float f : freqs) {
        for (int i = 0; i < n; ++i) x[size_t(i)] += level * std::sin(2.0f * float(M_PI) * f * float(i) / kSr + ph);
        ph += 1.1f;
    }
    if (noise > 0)
        for (auto& v : x) v += noise * g(rng);
    return x;
}

std::vector<float> run(const std::vector<float>& x, veya::Speed sp, const veya::LaneSettings& s, int block = 128) {
    veya::Lane lane;
    lane.prepare(kSr, sp);
    std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size(); i += size_t(block)) {
        const int n = int(std::min(x.size() - i, size_t(block)));
        lane.process(x.data() + i, y.data() + i, n, s);
    }
    return y;
}

// frequency from zero crossings (linear interpolation) over [a, b)
float freqOf(const std::vector<float>& y, size_t a, size_t b) {
    double first = -1, last = -1;
    int count = 0;
    for (size_t i = a + 1; i < b; ++i) {
        if (y[i - 1] < 0 && y[i] >= 0) {
            const double t = double(i - 1) + double(-y[i - 1] / (y[i] - y[i - 1]));
            if (first < 0) first = t;
            last = t;
            ++count;
        }
    }
    return count > 1 ? float((count - 1) * double(kSr) / (last - first)) : 0.0f;
}

void identity() {
    const auto x = tones(int(kSr), { 98, 247, 523, 1250, 3300 }, 0.1f, 0.01f);
    for (auto sp : { veya::kTight, veya::kNormal, veya::kWide }) {
        veya::LaneSettings s;
        s.attraction = 0.0f;
        const auto y = run(x, sp, s);
        const int d = 2 * veya::futureSamples(sp);
        float err = 0;
        for (size_t i = size_t(veya::kN + d); i < x.size(); ++i) err = std::max(err, std::fabs(y[i] - x[i - size_t(d)]));
        char msg[160];
        std::snprintf(msg, sizeof msg, "attraction 0 returns the input delayed by 2F = %d samples (speed %d): max error %.2g",
                      d, int(sp), double(err));
        check(err < 1e-4f, msg);
    }
}

void economy() {
    // overlap 2 and a 50 dB peak floor: still exact at attraction 0, still retunes
    const auto x = tones(int(kSr * 1.5f), { 98, 452 }, 0.15f, 0.01f);
    veya::LaneSettings s;
    s.attraction = 0.0f;
    veya::Lane lane;
    lane.prepare(kSr);
    lane.setEconomy(2, 50.0f);
    std::vector<float> y(x.size());
    lane.process(x.data(), y.data(), int(x.size()), s);
    float err = 0;
    for (size_t i = size_t(veya::kN + 320); i < x.size(); ++i) err = std::max(err, std::fabs(y[i] - x[i - 320]));
    char msg[120];
    std::snprintf(msg, sizeof msg, "overlap 2, floor 50 dB: attraction 0 returns the input (max error %.2g)", double(err));
    check(err < 1e-4f, msg);
    const auto x2 = tones(int(kSr * 1.5f), { 452 }, 0.3f);
    const auto t = veya::builtin(0, 0);
    s.attraction = 1.0f;
    s.tuning = &t;
    lane.reset();
    lane.process(x2.data(), y.data(), int(x2.size()), s);
    const float f = freqOf(y, size_t(kSr * 0.5f), size_t(kSr * 1.4f));
    std::snprintf(msg, sizeof msg, "overlap 2, floor 50 dB: 452.0 Hz -> %.2f Hz (target 440.00)", double(f));
    check(std::fabs(f - 440.0f) < 0.5f, msg);
}

void mixDry() {
    const auto x = tones(20000, { 440 }, 0.3f, 0.05f);
    veya::LaneSettings s;
    s.mix = 0.0f;
    const auto y = run(x, veya::kNormal, s);
    const int d = 320;
    float err = 0;
    for (size_t i = size_t(d); i < x.size(); ++i) err = std::max(err, std::fabs(y[i] - x[i - size_t(d)]));
    check(err == 0.0f, "mix 0 is the dry signal delayed by the same 2F");
}

void blockSizes() {
    const auto x = tones(30000, { 180, 452, 2100 }, 0.2f, 0.02f);
    const auto t = veya::builtin(0, 0);
    veya::LaneSettings s;
    s.tuning = &t;
    const auto ref = run(x, veya::kNormal, s, 4096);
    float err = 0;
    for (int b : { 1, 37, 128, 1000 }) {
        const auto y = run(x, veya::kNormal, s, b);
        for (size_t i = 0; i < x.size(); ++i) err = std::max(err, std::fabs(y[i] - ref[i]));
    }
    check(err < 1e-6f, "the output does not depend on the host's block size");
}

void retune(int scale, int root, float in, float expect, float tol) {
    const auto x = tones(int(kSr * 1.5f), { in }, 0.3f);
    const auto t = veya::builtin(scale, root);
    veya::LaneSettings s;
    s.tuning = &t;
    const auto y = run(x, veya::kNormal, s);
    const float f = freqOf(y, size_t(kSr * 0.5f), size_t(kSr * 1.4f));
    char msg[160];
    std::snprintf(msg, sizeof msg, "%s root %d: %.1f Hz -> %.2f Hz (target %.2f)", veya::builtinName(scale), root,
                  double(in), double(f), double(expect));
    check(std::fabs(f - expect) < tol, msg);
}

void noiseStays() {
    // white noise at attraction 100 %: few peaks count as tonal, so few move; at 200 % most do
    std::mt19937 rng(5);
    std::normal_distribution<float> g(0.0f, 0.2f);
    const auto t = veya::builtin(0, 0);
    double share[2];
    for (int a = 0; a < 2; ++a) {
        veya::Lane lane;
        lane.prepare(kSr);
        veya::LaneSettings s;
        s.tuning = &t;
        s.attraction = a == 0 ? 1.0f : 2.0f;
        std::vector<float> buf(128);
        long peaks = 0, moved = 0;
        uint32_t seen = 0;
        for (int b = 0; b < 800; ++b) {
            for (auto& v : buf) v = g(rng);
            lane.process(buf.data(), buf.data(), 128, s);
            if (b > 100 && lane.frames() != seen) {
                seen = lane.frames();
                peaks += lane.peaks();
                moved += lane.moved();
            }
        }
        share[a] = double(moved) / double(std::max(1L, peaks));
    }
    char msg[160];
    std::snprintf(msg, sizeof msg, "noise: %.0f %% of peaks move at attraction 100 %%, %.0f %% at 200 %%", share[0] * 100,
                  share[1] * 100);
    check(share[0] < 0.45 && share[1] > 0.8, msg);  // a better split comes with Purity (milestone 5)
}

void level() {
    // a retuned tone keeps its level (within 1 dB)
    const auto x = tones(int(kSr), { 452 }, 0.3f);
    const auto t = veya::builtin(0, 0);
    veya::LaneSettings s;
    s.tuning = &t;
    const auto y = run(x, veya::kNormal, s);
    double ex = 0, ey = 0;
    for (size_t i = size_t(kSr * 0.3f); i < x.size(); ++i) {
        ex += double(x[i]) * x[i];
        ey += double(y[i]) * y[i];
    }
    const double db = 10.0 * std::log10(ey / ex);
    char msg[120];
    std::snprintf(msg, sizeof msg, "a retuned tone keeps its level: %+.2f dB", db);
    check(std::fabs(db) < 1.0, msg);
}

void robust() {
    veya::Lane lane;
    lane.prepare(kSr);
    const auto t = veya::builtin(4, 9);
    veya::LaneSettings s;
    s.tuning = &t;
    s.attraction = 2.0f;
    std::vector<float> buf(128);
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    bool finite = true, silent = true;
    for (int b = 0; b < 2000; ++b) {
        const bool loud = b > 400 && b < 1400;
        for (auto& v : buf) v = loud ? u(rng) : 0.0f;
        if (b == 900) lane.setSpeed(veya::kTight);
        if (b == 1100) lane.setSpeed(veya::kWide);
        lane.process(buf.data(), buf.data(), 128, s);
        for (float v : buf) finite &= std::isfinite(v);
        if (b < 300 || b > 1800)
            for (float v : buf) silent &= v == 0.0f;
    }
    check(finite, "full-scale noise, attraction 200 % and speed changes: every sample finite");
    check(silent, "silence in, silence out (before and long after the noise)");
}

void engineLanes() {
    veya::Engine e;
    e.prepare(kSr);
    veya::Settings s;
    s.attraction = 0.0f;
    e.set(s);
    std::vector<std::vector<float>> io(4, std::vector<float>(128));
    float* ptr[4];
    for (int l = 0; l < 4; ++l) ptr[l] = io[size_t(l)].data();
    const bool active[4] = { true, false, true, false };
    bool untouched = true;
    for (int b = 0; b < 200; ++b) {
        for (int l = 0; l < 4; ++l)
            for (int i = 0; i < 128; ++i) io[size_t(l)][size_t(i)] = float(l + 1) * 0.1f;
        e.process(ptr, active, 128);
        for (int i = 0; i < 128; ++i) untouched &= io[1][size_t(i)] == 0.2f && io[3][size_t(i)] == 0.4f;
    }
    check(untouched, "an inactive lane is left alone");
    check(e.lane(0).frames() > 0 && e.lane(1).frames() == 0, "only active lanes run frames");
}

// hits every `gap` seconds: a noise click (2 ms) and a 180 Hz body falling over 120 ms
std::vector<float> hits(int count, float gap, float level, std::vector<int>* at = nullptr) {
    const int n = int((float(count) * gap + 0.3f) * kSr);
    std::vector<float> x(size_t(n), 0.0f);
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (int h = 0; h < count; ++h) {
        const int t0 = int((0.1f + float(h) * gap) * kSr);
        if (at) at->push_back(t0);
        for (int i = 0; i < int(0.25f * kSr) && t0 + i < n; ++i) {
            const float t = float(i) / kSr;
            x[size_t(t0 + i)] += level * (u(rng) * std::exp(-t / 0.002f) + 0.6f * std::sin(2.0f * float(M_PI) * 180.0f * t) * std::exp(-t / 0.12f));
        }
    }
    return x;
}

double energy(const std::vector<float>& y, size_t a, size_t b) {
    double e = 0;
    for (size_t i = a; i < b && i < y.size(); ++i) e += double(y[i]) * double(y[i]);
    return e;
}

// counts onsets, lane by lane, block by block
int countOnsets(const std::vector<float>& x, const veya::LaneSettings& s, std::vector<int>* where = nullptr) {
    veya::Lane lane;
    lane.prepare(kSr);
    std::vector<float> y(128);
    int count = 0;
    for (size_t i = 0; i + 128 <= x.size(); i += 128) {
        lane.process(x.data() + i, y.data(), 128, s);
        if (lane.onsetAt() >= 0) {
            ++count;
            if (where) where->push_back(int(i) + lane.onsetAt());
        }
    }
    return count;
}

void attack() {
    veya::LaneSettings s;
    s.attraction = 0.0f;
    s.edge = 1.0f;
    std::vector<int> at;
    const auto x = hits(6, 0.25f, 0.5f, &at);
    std::vector<int> found;
    const int n = countOnsets(x, s, &found);
    bool prompt = n == 6;
    for (size_t h = 0; prompt && h < found.size(); ++h) prompt &= found[h] >= at[h] && found[h] - at[h] < 24;
    check(prompt, "6 hits: 6 onsets, each found within 0.5 ms of the hit");
    check(countOnsets(hits(6, 0.25f, 0.002f), s) == 0, "hits at -54 dB open no gate");
    check(countOnsets(tones(int(2 * kSr), { 220.0f, 330.0f }, 0.3f), s) == 1, "a steady chord: one onset where it starts");

    for (veya::Speed sp : { veya::kTight, veya::kNormal, veya::kWide }) {
        const int lat = veya::futureSamples(sp) * 2;
        auto y0 = run(x, sp, [&] { auto t = s; t.edge = 0.0f; return t; }(), 128);
        auto y1 = run(x, sp, s, 128);
        // the first 2F samples of a hit: silent without the pass, there with it
        double in = 0, off = 0, on = 0, whole = 0, wholeIn = 0;
        for (int t0 : at) {
            in += energy(x, size_t(t0), size_t(t0 + lat));
            off += energy(y0, size_t(t0), size_t(t0 + lat));
            on += energy(y1, size_t(t0), size_t(t0 + lat));
            whole += energy(y1, size_t(t0), size_t(t0 + int(0.24f * kSr)));
            wholeIn += energy(x, size_t(t0), size_t(t0 + int(0.24f * kSr)));
        }
        const double onDb = 10 * std::log10(on / in), offDb = 10 * std::log10(off / in + 1e-12), wholeDb = 10 * std::log10(whole / wholeIn);
        char msg[200];
        std::snprintf(msg, sizeof msg, "speed %d: the attack plays at once (%.1f dB, %.0f dB without: the last hit's tail), no doubled attack (whole hit %+.1f dB)", int(sp), onDb, offDb, wholeDb);
        check(std::fabs(onDb) < 1.0 && offDb < -12 && std::fabs(wholeDb) < 1.5, msg);
    }
    // no clicks: a 1 kHz tone that starts as a hit; the output's second difference stays near the input's
    for (veya::Speed sp : { veya::kTight, veya::kNormal, veya::kWide })
        for (float holdMs : { 1.0f, 6.0f, 30.0f }) {
            const int n = int(0.8f * kSr), t0 = int(0.2f * kSr);
            std::vector<float> in(size_t(n), 0.0f);
            for (int i = t0; i < n; ++i) {
                const float t = float(i - t0) / kSr;
                in[size_t(i)] = 0.5f * std::min(1.0f, t / 0.001f) * std::sin(2.0f * float(M_PI) * 1000.0f * t);
            }
            auto t = s;
            t.hold = holdMs / 1000.0f;
            const auto y = run(in, sp, t);
            float dIn = 0, dOut = 0;
            for (int i = t0 + 2; i < n; ++i) {
                dIn = std::max(dIn, std::fabs(in[size_t(i)] - 2 * in[size_t(i - 1)] + in[size_t(i - 2)]));
                dOut = std::max(dOut, std::fabs(y[size_t(i)] - 2 * y[size_t(i - 1)] + y[size_t(i - 2)]));
            }
            char msg[160];
            std::snprintf(msg, sizeof msg, "speed %d, hold %.0f ms: no click where the engine comes back (2nd difference %.3f, input %.3f)",
                          int(sp), double(holdMs), double(dOut), double(dIn));
            check(dOut < 2.5f * dIn, msg);
        }
    // no second copy of the attack: bare clicks (noise falling over 0.3 ms); 2F later the output
    // must be (nearly) silent, or the engine's copy of the click got through
    for (veya::Speed sp : { veya::kTight, veya::kNormal, veya::kWide }) {
        const int lat = veya::futureSamples(sp) * 2;
        std::vector<float> c(size_t(1.6f * kSr), 0.0f);
        std::vector<int> ct;
        std::mt19937 rng(9);
        std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        for (int h = 0; h < 6; ++h) {
            const int t0 = int((0.1f + 0.25f * float(h)) * kSr);
            ct.push_back(t0);
            for (int i = 0; i < 200; ++i) c[size_t(t0 + i)] = 0.6f * u(rng) * std::exp(-float(i) / (0.0003f * kSr));
        }
        const auto y = run(c, sp, s);
        double worst = 0;
        for (int t0 : ct) {
            const double ein = energy(c, size_t(t0), size_t(t0 + 64));
            worst = std::max(worst, std::sqrt(energy(y, size_t(t0 + lat - 16), size_t(t0 + lat + 64)) / ein));
        }
        char msg[160];
        std::snprintf(msg, sizeof msg, "speed %d: the engine's late copy of the attack is muted (%.1f %% of it gets through)", int(sp), 100 * worst);
        check(worst < 0.03, msg);
    }
    // edge 0 leaves the output exactly as before
    {
        auto t = s;
        t.edge = 0.0f;
        const auto ya = run(x, veya::kNormal, t);
        veya::LaneSettings plain;
        plain.attraction = 0.0f;
        const auto yb = run(x, veya::kNormal, plain);
        check(ya == yb, "edge 0: the attack pass changes nothing");
    }
}

// ---- warp ----

void warpMaths() {
    veya::WarpSettings w;
    bool ok = std::fabs(veya::warpHz(w, 1000.0f) - 1000.0f) < 0.01f && std::fabs(veya::warpHz(w, 50.0f) - 50.0f) < 0.01f;
    check(ok, "the default warp is the straight line");
    w.shift = 12.0f;
    check(std::fabs(veya::warpHz(w, 440.0f) - 880.0f) < 0.1f, "Shift +12 st: 440 -> 880 Hz");
    w = {};
    w.count = 1;
    w.points[0] = { 1000.0f, 1500.0f, 0.0f };
    w.smooth = 0.0f;
    check(std::fabs(veya::curveHz(w, 1000.0f) - 1500.0f) < 0.5f, "a point 1000 -> 1500 Hz takes 1000 Hz to 1500");
    w.smooth = 1.0f;
    check(std::fabs(veya::curveHz(w, 1000.0f) - 1500.0f) < 0.5f, "... with Smooth 1 too");
    w.warp = 0.5f;
    check(std::fabs(veya::warpHz(w, 1000.0f) - 1224.74f) < 0.5f, "Warp 50 %: half way in octaves (1224.7 Hz)");
    w = {};
    w.bend = 1.0f;
    w.pivotHz = 1000.0f;
    check(std::fabs(veya::warpHz(w, 500.0f) - 250.0f) < 0.1f && std::fabs(veya::warpHz(w, 2000.0f) - 4000.0f) < 0.5f,
          "Bend +100 % around 1 kHz doubles the octaves: 500 -> 250, 2000 -> 4000 Hz");
    w.bend = -1.0f;
    check(std::fabs(veya::warpHz(w, 250.0f) - 500.0f) < 0.1f, "Bend -100 % halves them: 250 -> 500 Hz");
    w = {};
    w.count = 1;
    w.points[0] = { 1000.0f, 1000.0f, -1.0f };
    const float hole = veya::warpGain(w, 1000.0f), near = veya::warpGain(w, 2000.0f);
    w.points[0].size = 1.0f;
    const float boost = veya::warpGain(w, 1000.0f);
    char msg[160];
    std::snprintf(msg, sizeof msg, "Size -100 %% cuts a hole (%.3f), an octave away %.2f; +100 %% boosts %.1f dB", double(hole),
                  double(near), 20.0 * std::log10(double(boost)));
    check(hole < 0.01f && near > 0.9f && std::fabs(20 * std::log10(boost) - 12.04f) < 0.1f, msg);
}

std::vector<float> runWarp(const std::vector<float>& x, const veya::WarpSettings& w, float attraction = 0.0f,
                           const veya::Tuning* t = nullptr) {
    static veya::WarpTable table;
    table.prepare(kSr / float(veya::kN), veya::kBins);
    table.build(w);
    veya::LaneSettings s;
    s.attraction = attraction;
    s.tuning = t;
    s.warp = &table;
    return run(x, veya::kNormal, s);
}

double bandDb(const std::vector<float>& y, size_t a, size_t b, float lo, float hi) {
    // energy between lo and hi Hz, by a plain DFT on a few probe frequencies (slow, but tests only)
    double e = 0;
    for (float f = lo; f <= hi; f += 10.0f) {
        double re = 0, im = 0;
        for (size_t i = a; i < b; ++i) {
            const double ph = 2 * M_PI * double(f) * double(i) / double(kSr);
            re += double(y[i]) * std::cos(ph);
            im += double(y[i]) * std::sin(ph);
        }
        e += re * re + im * im;
    }
    return 10 * std::log10(e + 1e-20);
}

void warpAudio() {
    const size_t a = size_t(kSr * 0.5f), b = size_t(kSr * 1.4f);
    auto tone = [](float f) { return tones(int(kSr * 1.5f), { f }, 0.3f); };
    char msg[200];
    struct Case { const char* what; float in, expect; veya::WarpSettings w; };
    veya::WarpSettings up, down, point, bend;
    up.shift = 12.0f;
    down.shift = -12.0f;
    point.count = 1;
    point.points[0] = { 1000.0f, 1500.0f, 0.0f };
    bend.bend = 0.5f;
    bend.pivotHz = 200.0f;
    const Case cases[] = {
        { "Shift +12 st", 440.0f, 880.0f, up },
        { "Shift -12 st", 2000.0f, 1000.0f, down },
        { "a point 1000 -> 1500 Hz", 1000.0f, 1500.0f, point },
        { "Bend +50 % around 200 Hz", 800.0f, 200.0f * std::pow(4.0f, std::sqrt(2.0f)), bend },
    };
    for (const auto& c : cases) {
        const float f = freqOf(runWarp(tone(c.in), c.w), a, b);
        std::snprintf(msg, sizeof msg, "%s: %.0f Hz -> %.1f Hz (target %.1f)", c.what, double(c.in), double(f), double(c.expect));
        check(std::fabs(f / c.expect - 1.0f) < 0.01f, msg);
    }
    // warp, then attraction: 440 Hz up 2 st is 493.9 Hz (B4), pulled exactly there in chromatic
    {
        veya::WarpSettings w;
        w.shift = 2.3f;
        const auto t = veya::builtin(0, 0);
        const float f = freqOf(runWarp(tone(440.0f), w, 1.0f, &t), a, b);
        std::snprintf(msg, sizeof msg, "Shift +2.3 st, then attraction 100 %% chromatic: 440 Hz -> %.2f Hz (B4 493.88)", double(f));
        check(std::fabs(f - 493.88f) < 0.6f, msg);
    }
    // Size: a hole and a boost at the tone
    {
        veya::WarpSettings w;
        w.count = 1;
        w.points[0] = { 1000.0f, 1000.0f, -1.0f };
        const auto x = tone(1000.0f);
        const double in = bandDb(x, a, b, 990, 1010);
        const double cut = bandDb(runWarp(x, w), a, b, 990, 1010) - in;
        w.points[0].size = 1.0f;
        const double boost = bandDb(runWarp(x, w), a, b, 990, 1010) - in;
        std::snprintf(msg, sizeof msg, "Size at 1 kHz on a 1 kHz tone: -100 %% %.0f dB, +100 %% %+.1f dB", cut, boost);
        check(cut < -30 && std::fabs(boost - 12.0) < 1.0, msg);
    }
    // above 8 kHz: the band moves as a block (10 kHz with Shift +12: by the move at 8 kHz, +8 kHz)
    {
        const auto x = tone(10000.0f);
        const auto y = runWarp(x, up);
        const double moved = bandDb(y, a, a + 4800, 17800, 18200), stayed = bandDb(y, a, a + 4800, 9900, 10100);
        std::snprintf(msg, sizeof msg, "above 8 kHz the band moves as one block: 10 kHz -> 18 kHz (%.0f dB over what stayed)", moved - stayed);
        check(moved - stayed > 30, msg);
    }
    // a folded curve on loud noise: finite, and not silent
    {
        veya::WarpSettings w;
        w.count = 2;
        w.points[0] = { 200.0f, 5000.0f, 0.5f };
        w.points[1] = { 5000.0f, 200.0f, -0.5f };
        std::mt19937 rng(4);
        std::uniform_real_distribution<float> u(-0.8f, 0.8f);
        std::vector<float> x(static_cast<size_t>(kSr));
        for (auto& v : x) v = u(rng);
        const auto y = runWarp(x, w, 2.0f, nullptr);
        bool finite = true;
        double e = 0;
        for (float v : y) {
            finite &= std::isfinite(v);
            e += double(v) * double(v);
        }
        check(finite && e > 100.0, "a folded curve on full-scale noise: every sample finite, and sound comes out");
    }
}

// ---- tunings (milestone 4) ----

void scala() {
    veya::ScalaFile f;
    std::string err;
    const char* ji = "! ji.scl\n!\nJust major, unsorted, with a cents pitch\n 7\n!\n 5/4\n 9/8\n 4/3 fourth\n 701.955\n 5/3\n 15/8\n 2\n";
    bool ok = veya::parseScl(ji, f, err) && f.tuning.count == 7 && std::fabs(f.tuning.period - 1200.0f) < 0.01f &&
              std::fabs(f.tuning.degrees[1] - 203.91f) < 0.01f && std::fabs(f.tuning.degrees[2] - 386.31f) < 0.01f &&
              std::fabs(f.tuning.degrees[4] - 701.955f) < 0.01f && f.description == "Just major, unsorted, with a cents pitch";
    check(ok, "a .scl: ratios, cents and a whole number, comments, unsorted pitches -> 7 sorted degrees, period 1200");
    const char* bp = "Bohlen-Pierce\n13\n27/25\n25/21\n9/7\n7/5\n75/49\n5/3\n9/5\n49/25\n15/7\n7/3\n63/25\n25/9\n3/1\n";
    ok = veya::parseScl(bp, f, err) && f.tuning.count == 13 && std::fabs(f.tuning.period - 1901.955f) < 0.01f;
    check(ok, "a .scl with a 3/1 period (Bohlen-Pierce): 13 degrees, period 1902 cents");
    const char* alpha = "Carlos alpha\n1\n78.0\n";
    ok = veya::parseScl(alpha, f, err) && f.tuning.count == 1 && std::fabs(f.tuning.period - 78.0f) < 0.01f;
    check(ok, "a one-step .scl (Carlos alpha): every 78 cents");
    const bool refused = !veya::parseScl("bad\n2\n3/2\nabc\n", f, err);
    check(refused && !err.empty(), "a bad pitch is refused (" + err + ")");
    check(!veya::parseScl("short\n", f, err), "a file without a count is refused");

    // .kbm: 12 keys, middle C (60) is degree 0, A4 (69) = 432 Hz, the black keys unused
    veya::Kbm k;
    const char* kbm = "! test\n12\n0\n127\n60\n69\n432.0\n12\n0\nx\n2\nx\n4\n5\nx\n7\nx\n9\nx\n11\n";
    ok = veya::parseKbm(kbm, k, err);
    veya::ScalaFile e12;
    veya::parseScl("12-EDO\n12\n100.\n200.\n300.\n400.\n500.\n600.\n700.\n800.\n900.\n1000.\n1100.\n2/1\n", e12, err);
    const auto t = veya::applyKbm(e12.tuning, k);
    char msg[160];
    std::snprintf(msg, sizeof msg, ".kbm: A4 = 432 Hz puts degree 0 at %.2f Hz (C4 at 432: 256.87); %d of 12 degrees used", double(t.rootHz), t.count);
    check(ok && std::fabs(t.rootHz - 256.87f) < 0.05f && t.count == 7, msg);
}

void tuningFile() {
    // a 19-EDO file pulls exactly as the built-in 19-EDO
    veya::ScalaFile f;
    std::string err, text = "19-EDO\n19\n";
    for (int i = 1; i < 19; ++i) text += std::to_string(1200.0 * i / 19.0) + "\n";
    text += "2/1\n";
    veya::parseScl(text, f, err);
    auto ft = f.tuning;
    const auto bt = veya::builtin(9, 0);
    ft.rootHz = bt.rootHz;
    const auto x = tones(int(kSr * 1.5f), { 440.0f }, 0.3f);
    veya::LaneSettings s;
    s.tuning = &ft;
    const float a = freqOf(run(x, veya::kNormal, s), size_t(kSr * 0.5f), size_t(kSr * 1.4f));
    s.tuning = &bt;
    const float b = freqOf(run(x, veya::kNormal, s), size_t(kSr * 0.5f), size_t(kSr * 1.4f));
    char msg[160];
    std::snprintf(msg, sizeof msg, "a 19-EDO .scl pulls 440 Hz to %.2f Hz, the built-in to %.2f Hz (436.0)", double(a), double(b));
    check(std::fabs(a - b) < 0.05f && std::fabs(a - 436.0f) < 0.6f, msg);
}

void chords() {
    const auto x = tones(int(kSr * 1.5f), { 440.0f }, 0.3f);
    auto pull = [&](const veya::Tuning& t) {
        veya::LaneSettings s;
        s.tuning = &t;
        return freqOf(run(x, veya::kNormal, s), size_t(kSr * 0.5f), size_t(kSr * 1.4f));
    };
    const float ceg[] = { 261.63f, 329.63f, 392.0f };  // C4 E4 G4
    float f = pull(veya::chordTuning(ceg, 3));
    char msg[160];
    std::snprintf(msg, sizeof msg, "Chord C-E-G: 440 Hz -> %.2f Hz (G4 392.00)", double(f));
    check(std::fabs(f - 392.0f) < 0.6f, msg);
    // A minor pentatonic (A C D E G) and the chord C#-F: snapped onto the scale they are C and E
    const auto pent = veya::builtin(4, 9);
    const float csf[] = { 277.18f, 349.23f };
    const auto sc = veya::scaleAndChord(pent, csf, 2);
    f = pull(sc);
    std::snprintf(msg, sizeof msg, "Scale & Chord (A pent. minor, C#-F -> C, E): 440 Hz -> %.2f Hz (C5 523.25); %d degrees", double(f), sc.count);
    check(sc.count == 2 && std::fabs(f - 523.25f) < 0.8f, msg);
    check(veya::chordTuning(nullptr, 0).count == 0, "an empty chord pulls nothing");
}

void glide() {
    // 452 Hz, chromatic from A: the target is 440. Attraction switches on at 0.5 s; with Glide
    // 200 ms the tone is still on its way 60 ms later, without it it is there
    const auto x = tones(int(kSr * 2.0f), { 452.0f }, 0.3f);
    const auto t = veya::builtin(0, 9);
    float mid[2];
    for (int g = 0; g < 2; ++g) {
        veya::Lane lane;
        lane.prepare(kSr);
        veya::LaneSettings s;
        s.tuning = &t;
        s.glide = g ? 0.2f : 0.0f;
        std::vector<float> y(x.size());
        for (size_t i = 0; i < x.size(); i += 128) {
            s.attraction = i < size_t(kSr * 0.5f) ? 0.0f : 1.0f;
            lane.process(x.data() + i, y.data() + i, int(std::min<size_t>(128, x.size() - i)), s);
        }
        mid[g] = freqOf(y, size_t(kSr * 0.56f), size_t(kSr * 0.60f));
        if (g) {
            const float end = freqOf(y, size_t(kSr * 1.6f), size_t(kSr * 1.95f));
            char msg[160];
            std::snprintf(msg, sizeof msg, "Glide 200 ms: 60 ms after the pull starts %.1f Hz (without: %.1f), at the end %.2f Hz",
                          double(mid[1]), double(mid[0]), double(end));
            check(mid[1] > 443.0f && mid[1] < 451.0f && std::fabs(mid[0] - 440.0f) < 1.0f && std::fabs(end - 440.0f) < 0.6f, msg);
        }
    }
}

void tuningChangeNoClick() {
    // Focus 100 %, ring 1 s: a 440 Hz tone rings on its note; the tuning moves a quarter tone up
    // halfway through. The ringing tone slides over instead of stopping: no jump in the output
    const auto x = tones(int(kSr * 1.0f), { 440.0f }, 0.3f);
    const auto a = veya::builtin(0, 9);
    auto b = a;
    b.rootHz *= std::exp2(50.0f / 1200.0f);
    veya::Lane lane;
    lane.prepare(kSr);
    veya::LaneSettings s;
    s.focus = 1.0f;
    s.ring = 1.0f;
    std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size(); i += 128) {
        const bool second = i >= size_t(kSr * 0.5f);
        s.tuning = second ? &b : &a;
        s.tuningGen = second ? 2 : 1;
        lane.process(x.data() + i, y.data() + i, 128, s);
    }
    float steady = 0, around = 0;
    for (size_t i = size_t(kSr * 0.3f); i < size_t(kSr * 0.45f); ++i)
        steady = std::max(steady, std::fabs(y[i] - 2 * y[i - 1] + y[i - 2]));
    for (size_t i = size_t(kSr * 0.49f); i < size_t(kSr * 0.53f); ++i)
        around = std::max(around, std::fabs(y[i] - 2 * y[i - 1] + y[i - 2]));
    char msg[160];
    std::snprintf(msg, sizeof msg, "a new tuning under ringing Focus tones: no click (2nd difference %.4f, steady %.4f)",
                  double(around), double(steady));
    check(around < 2.0f * steady, msg);
}

// ---- shaping (milestone 5) ----

std::vector<float> runShaped(const std::vector<float>& x, float purity, float time, float energy) {
    veya::LaneSettings s;
    s.attraction = 0.0f;
    s.purity = purity;
    s.time = time;
    s.energy = energy;
    return run(x, veya::kNormal, s);
}

void purity() {
    // a 1 kHz tone with white noise under it; tone band 990-1010 Hz, noise band 3-4 kHz
    const auto x = tones(int(kSr * 1.5f), { 1000.0f }, 0.3f, 0.05f);
    const size_t a = size_t(kSr * 0.7f), b = size_t(kSr * 1.4f);
    const double tIn = bandDb(x, a, b, 990, 1010), nIn = bandDb(x, a, b, 3000, 4000);
    char msg[200];
    for (float pv : { 1.0f, -1.0f }) {
        const auto y = runShaped(x, pv, 0, 0);
        const double t = bandDb(y, a, b, 990, 1010) - tIn, n = bandDb(y, a, b, 3000, 4000) - nIn;
        std::snprintf(msg, sizeof msg, "Purity %+.0f %%: the tone %+.1f dB, the noise %+.1f dB", double(pv * 100), t, n);
        check(pv > 0 ? (std::fabs(t) < 2.0 && n < -15.0) : (t < -15.0 && std::fabs(n) < 3.0), msg);
    }
}

void timeShape() {
    // a 600 Hz burst for 0.3 s, then silence
    std::vector<float> x(size_t(kSr * 3.5f), 0.0f);
    for (int i = 0; i < int(kSr * 0.3f); ++i) x[size_t(i)] = 0.3f * std::sin(2.0f * float(M_PI) * 600.0f * float(i) / kSr);
    const int lat = 2 * veya::futureSamples(veya::kNormal);
    auto level = [&](const std::vector<float>& y, float t0, float t1) {
        return 10 * std::log10(energy(y, size_t(kSr * t0) + size_t(lat), size_t(kSr * t1) + size_t(lat)) /
                                   (double(kSr) * double(t1 - t0)) + 1e-20);
    };
    const auto dry = runShaped(x, 0, 0, 0), held = runShaped(x, 0, 0.8f, 0);
    const double during = level(held, 0.1f, 0.25f), after = level(held, 0.5f, 0.6f), afterDry = level(dry, 0.5f, 0.6f),
                 late = level(held, 3.2f, 3.4f);
    char msg[200];
    std::snprintf(msg, sizeof msg, "Time +80 %%: 0.2 s after a burst ends %.0f dB of it is still there (without: %.0f dB); 3 s on %.0f dB (falls 1/e per 0.96 s)",
                  after - during, afterDry - during, late - during);
    check(after - during > -20 && afterDry - during < -60 && late - during < -20, msg);

    // Time -100 %: a steady tone goes, clicks on top of it stay
    std::vector<float> y(size_t(kSr * 1.6f));
    std::vector<int> at;
    std::mt19937 rng(3);
    std::uniform_real_distribution<float> u(-1.0f, 1.0f);
    for (size_t i = 0; i < y.size(); ++i) y[i] = 0.2f * std::sin(2.0f * float(M_PI) * 440.0f * float(i) / kSr);
    for (int h = 0; h < 5; ++h) {
        const int t0 = int((0.4f + 0.25f * float(h)) * kSr);
        at.push_back(t0);
        for (int i = 0; i < 480; ++i) y[size_t(t0 + i)] += 0.6f * u(rng) * std::exp(-float(i) / 96.0f);
    }
    const auto out = runShaped(y, 0, -1.0f, 0);
    const double tone = bandDb(out, size_t(kSr * 0.42f), size_t(kSr * 0.6f), 430, 450) -
                        bandDb(y, size_t(kSr * 0.42f), size_t(kSr * 0.6f), 430, 450);
    double clicks = 0, clicksIn = 0;
    for (int t0 : at) {
        clicks += energy(out, size_t(t0 + lat), size_t(t0 + lat + 480));
        clicksIn += energy(y, size_t(t0), size_t(t0 + 480));
    }
    std::snprintf(msg, sizeof msg, "Time -100 %%: a steady tone %+.0f dB, the clicks on it %+.1f dB", tone,
                  10 * std::log10(clicks / clicksIn));
    check(tone < -20 && 10 * std::log10(clicks / clicksIn) > -6, msg);
}

void energyShape() {
    const size_t a = size_t(kSr * 0.5f), b = size_t(kSr * 1.0f);
    char msg[200];
    // the tilt: 125 Hz and 6 kHz, equally loud: 3 dB per octave around 1 kHz is 16.8 dB between them
    const auto x = tones(int(kSr * 1.2f), { 125.0f, 6000.0f }, 0.1f);
    const double d0 = bandDb(x, a, b, 5990, 6010) - bandDb(x, a, b, 115, 135);
    for (float e : { 1.0f, -1.0f }) {
        const auto y = runShaped(x, 0, 0, e);
        const double d = bandDb(y, a, b, 5990, 6010) - bandDb(y, a, b, 115, 135) - d0;
        std::snprintf(msg, sizeof msg, "Energy %+.0f %%: 6 kHz against 125 Hz %+.1f dB (%+.1f)", double(e * 100), d, double(e * 16.8f));
        check(std::fabs(d - double(e) * 16.8) < 1.5, msg);
    }
    // the squeeze: a quiet 10 kHz tone (-40 dB) beside a loud 1 kHz one comes up more than the tilt
    auto y = tones(int(kSr * 1.2f), { 1000.0f }, 0.3f);
    for (size_t i = 0; i < y.size(); ++i) y[i] += 0.003f * std::sin(2.0f * float(M_PI) * 10000.0f * float(i) / kSr);
    const auto out = runShaped(y, 0, 0, 1.0f);
    const double loudG = bandDb(out, a, b, 990, 1010) - bandDb(y, a, b, 990, 1010);
    const double quietG = bandDb(out, a, b, 9990, 10010) - bandDb(y, a, b, 9990, 10010);
    std::snprintf(msg, sizeof msg, "Energy +100 %%: the loud 1 kHz %+.1f dB, a quiet 10 kHz %+.1f dB (tilt alone +10.0)", loudG, quietG);
    check(std::fabs(loudG) < 1.0 && quietG > 14.0 && quietG < 22.0, msg);
}


// ---- modulation and the Pitch / Level outputs (milestone 6) ----

void snapNotes() {
    // a loud 452 Hz and a quieter 300 Hz, 12-EDO from A: they snap to A4 (440) and D4 (293.66)
    std::vector<float> x(size_t(kSr), 0.0f);
    for (size_t i = 0; i < x.size(); ++i) {
        const float t = float(i) / kSr;
        x[i] = 0.3f * std::sin(2.0f * float(M_PI) * 452.0f * t) + 0.1f * std::sin(2.0f * float(M_PI) * 300.0f * t + 1.0f);
    }
    const auto tun = veya::builtin(0, 9);
    veya::LaneSettings s;
    s.tuning = &tun;
    s.attraction = 1.0f;
    veya::Lane lane;
    lane.prepare(kSr);
    std::vector<float> y(x.size());
    for (size_t i = 0; i < x.size(); i += 128) lane.process(x.data() + i, y.data() + i, 128, s);
    char msg[200];
    std::snprintf(msg, sizeof msg, "snapped notes: %d: %.2f Hz at %.3f, %.2f Hz at %.3f (440 at 0.3, 293.66 at 0.1)",
                  lane.snapNotes(), double(lane.snapHz(0)), double(lane.snapAmp(0)), double(lane.snapHz(1)),
                  double(lane.snapAmp(1)));
    check(lane.snapNotes() == 2 && std::fabs(lane.snapHz(0) - 440.0f) < 0.05f &&
              std::fabs(lane.snapHz(1) - 293.66f) < 0.05f && std::fabs(20 * std::log10(lane.snapAmp(0) / 0.3f)) < 1.5f &&
              std::fabs(20 * std::log10(lane.snapAmp(1) / 0.1f)) < 1.5f,
          msg);
    // no attraction: nothing snaps
    s.attraction = 0.0f;
    for (size_t i = 0; i < x.size(); i += 128) lane.process(x.data() + i, y.data() + i, 128, s);
    check(lane.snapNotes() == 0, "no attraction: no snapped notes");
}

void modulators() {
    char msg[200];
    veya::Modulators m;
    m.prepare(kSr);
    // a 2 Hz sine over 2.2 s, in 128-sample blocks: 4 rising zero crossings (at 0.5, 1, 1.5, 2 s)
    int ups = 0;
    float last = 0.0f;
    for (int b = 0; b < int(2.2f * kSr / 128.0f); ++b) {
        m.process(128, 0.0f, 2.0f, veya::kLfoSine, 0.0f, 0.2f);
        if (last < 0.0f && m.lfo() >= 0.0f) ++ups;
        last = m.lfo();
    }
    std::snprintf(msg, sizeof msg, "LFO 2 Hz sine: %d cycles in 2.2 s", ups);
    check(ups == 4, msg);
    // every shape stays in -1 .. 1; random ones move
    for (int sh = 0; sh < veya::kLfoShapes; ++sh) {
        m.reset();
        float lo = 2.0f, hi = -2.0f;
        for (int b = 0; b < 3000; ++b) {
            m.process(128, 0.0f, 5.0f, veya::LfoShape(sh), 0.0f, 0.2f);
            lo = std::min(lo, m.lfo());
            hi = std::max(hi, m.lfo());
        }
        std::snprintf(msg, sizeof msg, "LFO shape %d: %.2f .. %.2f", sh, double(lo), double(hi));
        check(lo >= -1.0f && hi <= 1.0f && hi - lo > 0.5f, msg);
    }
    // follower: full scale for 0.1 s with a 200 ms fall (20 ms rise), then silence for 0.2 s
    m.reset();
    for (int b = 0; b < int(0.1f * kSr / 128.0f); ++b) m.process(128, 1.0f, 1.0f, veya::kLfoSine, 1.0f, 0.2f);
    const float up = m.follower(), fast = m.rate();
    for (int b = 0; b < int(0.2f * kSr / 128.0f); ++b) m.process(128, 0.0f, 1.0f, veya::kLfoSine, 1.0f, 0.2f);
    std::snprintf(msg, sizeof msg, "follower: %.2f after 0.1 s loud (LFO at %.1f Hz with Life +100 %%), %.2f 0.2 s after",
                  double(up), double(fast), double(m.follower()));
    check(up > 0.95f && fast > 14.0f && std::fabs(m.follower() - 0.37f) < 0.05f, msg);
}

}  // namespace

int main() {
    identity();
    mixDry();
    economy();
    blockSizes();
    retune(0, 0, 452.0f, 440.0f, 0.5f);
    retune(0, 0, 2100.0f, 2093.0f, 1.0f);
    retune(0, 0, 105.0f, 103.83f, 0.6f);
    retune(0, 0, 90.0f, 92.50f, 0.6f);    // low tom range: -> F#2
    retune(0, 0, 57.0f, 57.0f, 0.3f);     // under ~70 Hz the sub is left as it is
    retune(0, 0, 44.0f, 44.0f, 0.3f);
    retune(4, 9, 466.0f, 440.0f, 0.5f);   // A minor pentatonic: A# -> A
    retune(4, 9, 300.0f, 293.66f, 0.8f);  // ... -> D
    retune(10, 0, 285.0f, 285.31f, 1.0f); // 24-EDO from C: the quarter tone above C#
    noiseStays();
    level();
    robust();
    engineLanes();
    attack();
    warpMaths();
    warpAudio();
    scala();
    tuningFile();
    chords();
    glide();
    tuningChangeNoClick();
    purity();
    timeShape();
    energyShape();
    snapNotes();
    modulators();
    std::printf(failures ? "\n%d FAILED\n" : "\nall passed\n", failures);
    return failures ? 1 : 0;
}
