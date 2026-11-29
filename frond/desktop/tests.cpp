// Engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <string>
#include <tuple>
#include <vector>

#include <chrono>
#include <ctime>

#include "ahz/Wav.h"
#include "frond/Engine.h"
#include "frond/Mutate.h"
#include "frond/Kits.h"
#include "kette/Kit.h"

using namespace frond;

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

constexpr int kSr = 48000;
constexpr int kBlock = 256;
constexpr double kStep = 6000.0;              // 120 BPM
constexpr int kBar = int(kStep) * kStepsPerBar;  // 96000 samples

struct Rec {
    std::vector<std::vector<float>> out = std::vector<std::vector<float>>(OUT_COUNT);
    struct H {
        long long at;
        Hit h;
    };
    std::vector<H> hits;
};

// Runs the engine for `samples`, recording every output and every hit (with its absolute sample).
static void run(Engine& e, Rec& rec, int samples, long long& clock) {
    std::array<std::vector<float>, OUT_COUNT> buf;
    for (auto& b : buf) b.resize(kBlock);
    float* ptrs[OUT_COUNT];
    for (int o = 0; o < OUT_COUNT; ++o) ptrs[o] = buf[size_t(o)].data();
    for (int done = 0; done < samples; done += kBlock) {
        const int n = std::min(kBlock, samples - done);
        e.render(ptrs, n);
        for (int o = 0; o < OUT_COUNT; ++o)
            rec.out[size_t(o)].insert(rec.out[size_t(o)].end(), buf[size_t(o)].begin(), buf[size_t(o)].begin() + n);
        for (int i = 0; i < e.hitCount(); ++i) rec.hits.push_back({ clock + e.hits()[i].offset, e.hits()[i] });
        clock += n;
    }
}

static Rec play(const Settings& s, int samples, bool start = true) {
    Engine e;
    e.prepare(float(kSr));
    e.set(s);
    e.setSamplesPerStep(kStep);
    if (start) e.setRunning(true);
    Rec rec;
    long long clock = 0;
    run(e, rec, samples, clock);
    return rec;
}

static int count(const Rec& r, HitKind k) {
    int n = 0;
    for (const auto& h : r.hits) n += h.h.kind == k ? 1 : 0;
    return n;
}

// the hits of one bar, relative to the bar's start: (position, kind, slot, level)
static std::vector<std::tuple<long long, int, int, int>> barHits(const Rec& r, int bar) {
    std::vector<std::tuple<long long, int, int, int>> v;
    for (const auto& h : r.hits)
        if (h.at >= (long long)bar * kBar && h.at < (long long)(bar + 1) * kBar)
            v.emplace_back(h.at - (long long)bar * kBar, h.h.kind, h.h.slot, h.h.level);
    std::sort(v.begin(), v.end());
    return v;
}

static double energy(const std::vector<float>& v) {
    double e = 0.0;
    for (float x : v) e += double(x) * double(x);
    return e;
}

// frond-tests bench: real-time cost of a few scenarios (run it on the SSP: % of one core), and
// the slowest single block of the SSP's 128 samples (% of that block's time)
static double cpuNow() {  // this thread's CPU time: on a busy SSP other threads take turns
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

static double benchOne(const Settings& s, bool running, int seconds, double* voices, double* slowest) {
    constexpr int kSspBlock = 128;
    Engine e;
    e.prepare(float(kSr));
    e.set(s);
    e.setSamplesPerStep(kStep);
    if (running) e.setRunning(true);
    std::array<std::vector<float>, OUT_COUNT> buf;
    float* ptrs[OUT_COUNT];
    for (int o = 0; o < OUT_COUNT; ++o) {
        buf[size_t(o)].resize(kSspBlock);
        ptrs[o] = buf[size_t(o)].data();
    }
    const int blocks = seconds * kSr / kSspBlock;
    long v = 0;
    double total = 0.0, worst = 0.0;
    for (int b = 0; b < blocks; ++b) {
        const double t0 = cpuNow();
        e.render(ptrs, kSspBlock);
        const double dt = cpuNow() - t0;
        total += dt;
        worst = std::max(worst, dt);
        v += e.activeFractalVoices();
    }
    if (voices) *voices = double(v) / blocks;
    if (slowest) *slowest = 100.0 * worst / (double(kSspBlock) / kSr);
    return 100.0 * total / seconds;
}

static int bench() {
    struct Case {
        const char* name;
        Settings s;
        bool running;
    };
    std::vector<Case> cases;
    cases.push_back({ "stopped, nothing sounding", Settings{}, false });
    {
        Settings s;
        s.kick.hits = 0;
        s.snare.hits = 0;
        cases.push_back({ "running, no hits", s, true });
    }
    cases.push_back({ "default settings", Settings{}, true });
    Settings worst;
    worst.kick = { 16, 0, 1.0f, false, 0.0f, 0.0f, 16 };
    worst.snare = { 16, 0, 1.0f, false, 0.0f, 0.0f, 16 };
    worst.depth = 6;
    worst.branch = 1.0f;
    worst.decay = 1.0f;
    for (int i = kFirstFractalSlot; i < kSlots; ++i) {
        worst.slots[size_t(i)].source = SRC_WEIER;
        worst.slots[size_t(i)].ctrl = 0.0f;
        worst.slots[size_t(i)].decay = 1.0f;
    }
    Settings dry = worst;
    dry.crush = dry.decimate = dry.drive = dry.filter = 0.0f;
    dry.throwChance = 0.0f;
    cases.push_back({ "16 Weier voices, no effects", dry, true });
    Settings wet = worst;
    wet.crush = wet.decimate = wet.drive = wet.filter = 1.0f;
    wet.crushChance = wet.decimateChance = wet.driveChance = wet.filterChance = wet.throwChance = 1.0f;
    cases.push_back({ "16 Weier voices, every effect", wet, true });
    for (Source src : { SRC_CHAOS, SRC_CANTOR, SRC_FOLD }) {
        Settings s = dry;
        for (int i = kFirstFractalSlot; i < kSlots; ++i) s.slots[size_t(i)].source = src;
        static std::string names[3];
        const int k = src == SRC_CHAOS ? 0 : src == SRC_CANTOR ? 1 : 2;
        names[k] = std::string("16 ") + sourceName(src) + " voices, no effects";
        cases.push_back({ names[k].c_str(), s, true });
    }
    for (const auto& c : cases) {
        double v = 0, worst = 0;
        const double pct = benchOne(c.s, c.running, 10, &v, &worst);
        std::printf("%6.2f %% of one core, slowest block %5.1f %%   %-32s (%.1f voices)\n", pct, worst, c.name, v);
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "bench") return bench();
    test("silent while stopped", [] {
        const Rec r = play(Settings{}, kSr, false);
        CHECK(r.hits.empty());
        for (int o = 0; o < OUT_COUNT; ++o) CHECK(energy(r.out[size_t(o)]) == 0.0);
    });

    test("plays kick, snare and bursts by default", [] {
        const Rec r = play(Settings{}, 4 * kBar);
        CHECK(count(r, HIT_KICK) >= 4 * 2);   // at least the anchors plus some
        CHECK(count(r, HIT_SNARE) >= 4 * 2);  // anchors on 5 and 13
        CHECK(count(r, HIT_FRACTAL) > 20);
        CHECK(energy(r.out[OUT_MIX_FL]) > 1.0);
    });

    test("same seed renders the same, another seed differs", [] {
        Settings s;
        const Rec a = play(s, 2 * kBar), b = play(s, 2 * kBar);
        CHECK(a.out[OUT_MIX_FL] == b.out[OUT_MIX_FL]);
        CHECK(a.out[OUT_MIX_RR] == b.out[OUT_MIX_RR]);
        s.seed = 99;
        const Rec c = play(s, 2 * kBar);
        CHECK(a.out[OUT_MIX_FL] != c.out[OUT_MIX_FL]);
        CHECK(count(a, HIT_KICK) == count(c, HIT_KICK));  // the base has its own seed
    });

    test("bursts answer the base: no base, no bursts", [] {
        Settings s;
        s.kick.hits = 0;
        s.snare.hits = 0;
        const Rec r = play(s, 2 * kBar);
        CHECK(count(r, HIT_FRACTAL) == 0);
        s.kick.hits = 4;
        s.kick.chance = 1.0f;
        s.spawn = SPAWN_SNARE;  // kicks only, but bursts follow the snare
        CHECK(count(play(s, 2 * kBar), HIT_FRACTAL) == 0);
        s.spawn = SPAWN_KICK;
        CHECK(count(play(s, 2 * kBar), HIT_FRACTAL) > 0);
    });

    test("grid spawn works without any base", [] {
        Settings s;
        s.kick.hits = 0;
        s.snare.hits = 0;
        s.spawn = SPAWN_GRID;
        s.branch = 1.0f;
        CHECK(count(play(s, kBar), HIT_FRACTAL) > 0);
    });

    test("128-hit cap per burst; voices and events stay bounded", [] {
        Settings s;
        s.kick.hits = 1;
        s.snare.hits = 0;
        s.depth = 6;
        s.split = SPLIT_5;
        s.branch = 1.0f;
        s.decay = 1.0f;
        s.span = 16.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        run(e, r, 512, clock);
        CHECK(e.lastBurstSize() == kMaxBurstHits);
        CHECK(e.pendingEvents() <= kMaxEvents);
        run(e, r, kBar, clock);
        CHECK(e.activeFractalVoices() <= kFractalVoices);
        for (float x : r.out[OUT_MIX_FL]) CHECK(std::isfinite(x));
    });

    test("velocity guard drops quiet branches", [] {
        Settings s;
        s.snare.hits = 0;
        s.kick.velRange = 0.0f;
        s.depth = 6;
        s.branch = 1.0f;
        s.decay = 0.3f;  // 0.3^3 < 0.05: nothing below level 2 survives
        const Rec r = play(s, kBar);
        int deepest = 0;
        for (const auto& h : r.hits)
            if (h.h.kind == HIT_FRACTAL) deepest = std::max(deepest, int(h.h.level));
        CHECK(deepest == 2);
    });

    test("lock repeats the bar exactly; unlocked bars differ", [] {
        Settings s;
        s.lockBars = 1;
        const Rec r = play(s, 4 * kBar);
        CHECK(!barHits(r, 2).empty());
        CHECK(barHits(r, 2) == barHits(r, 3));
        s.lockBars = 0;
        const Rec u = play(s, 4 * kBar);
        CHECK(barHits(u, 2) != barHits(u, 3));
    });

    test("speed x2 plays twice the kicks; fractal-only speed keeps the base", [] {
        Settings s;
        s.kick.chance = 1.0f;
        s.kick.anchor = false;
        s.kick.driftMs = 0.0f;  // no early kick from the next bar sneaking in
        s.snare.hits = 0;
        const int base = count(play(s, 4 * kBar), HIT_KICK);
        s.speedStep = 7;  // 1/32: x2
        CHECK(count(play(s, 4 * kBar), HIT_KICK) == 2 * base);
        s.speedFractalOnly = true;
        CHECK(count(play(s, 4 * kBar), HIT_KICK) == base);
    });

    test("gate hold: bursts only while the gate is high", [] {
        Settings s;
        s.gateMode = GATE_HOLD;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        run(e, r, 2 * kBar, clock);
        CHECK(count(r, HIT_FRACTAL) == 0);
        CHECK(count(r, HIT_KICK) > 0);
        e.gate(true);
        run(e, r, 2 * kBar, clock);
        CHECK(count(r, HIT_FRACTAL) > 0);
    });

    test("gate toggle and duck", [] {
        Settings s;  // toggle is the default: starts on
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        CHECK(e.fractalOn());
        e.gate(true);
        e.gate(false);
        CHECK(!e.fractalOn());
        Rec r;
        long long clock = 0;
        run(e, r, kBar, clock);
        CHECK(count(r, HIT_FRACTAL) == 0);
        s.gateMode = GATE_DUCK;
        e.set(s);
        CHECK(e.fractalOn());
        e.gate(true);
        Rec d;
        run(e, d, kBar, clock);
        CHECK(count(d, HIT_KICK) == 0);
        CHECK(count(d, HIT_FRACTAL) > 0);  // ducked kicks still grow bursts
    });

    test("spawn and fire work while stopped", [] {
        Engine e;
        e.prepare(float(kSr));
        e.set(Settings{});
        e.setSamplesPerStep(kStep);
        e.fireKick(1.0f);
        e.spawnNow(1.0f);
        Rec r;
        long long clock = 0;
        run(e, r, kBar, clock);
        CHECK(count(r, HIT_KICK) == 1);
        CHECK(count(r, HIT_FRACTAL) > 0);
        CHECK(!e.running());
    });

    test("pattern off (drumio Triggers mode): no kick or snare of its own, fires still play", [] {
        Settings s;
        s.pattern = false;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        run(e, r, 2 * kBar, clock);
        CHECK(count(r, HIT_KICK) == 0 && count(r, HIT_SNARE) == 0 && count(r, HIT_FRACTAL) == 0);
        e.fireSnare(0.8f);
        run(e, r, kBar, clock);
        CHECK(count(r, HIT_SNARE) == 1);
        CHECK(count(r, HIT_FRACTAL) > 0);  // the snare's burst answers it
    });

    test("pitched fire: a kick a fifth up sounds higher", [] {
        auto kickOut = [](float semis) {
            Settings s;
            s.kick.hits = s.snare.hits = 0;
            s.spawn = SPAWN_GATE;  // no burst answers
            Engine e;
            e.prepare(float(kSr));
            e.set(s);
            e.setSamplesPerStep(kStep);
            e.fireKick(1.0f, semis);
            Rec r;
            long long clock = 0;
            run(e, r, kSr / 4, clock);
            // zero crossings of the kick output: a higher kick crosses more often
            int z = 0;
            const auto& k = r.out[OUT_KICK];
            for (size_t i = 1; i < k.size(); ++i) z += (k[i - 1] < 0.0f) != (k[i] < 0.0f);
            return z;
        };
        CHECK(kickOut(7.0f) > kickOut(0.0f));
    });

    test("quantised stop lands on the next beat", [] {
        Settings s;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        run(e, r, int(kStep * 5.5), clock);  // in step 5
        e.setRunning(false);
        run(e, r, kBar, clock);
        CHECK(!e.running());
        CHECK(std::fabs(e.position() - 8.0) < 1e-6);
    });

    test("quad: kick bursts sit in front, snare bursts behind", [] {
        Settings s;
        s.kick.chance = 1.0f;
        s.snare.hits = 0;
        s.spread = 0.0f;
        s.distance = 1.0f;
        s.depth = 2;
        s.rotateBars = 16;
        const Rec k = play(s, kBar);
        const double front = energy(k.out[OUT_FRAC_FL]) + energy(k.out[OUT_FRAC_FR]);
        const double rear = energy(k.out[OUT_FRAC_RL]) + energy(k.out[OUT_FRAC_RR]);
        CHECK(front > 3.0 * rear);
        s.kick.hits = 0;
        s.snare.hits = 2;
        s.snare.chance = 1.0f;
        const Rec n = play(s, kBar);
        CHECK(energy(n.out[OUT_FRAC_RL]) + energy(n.out[OUT_FRAC_RR])
              > 3.0 * (energy(n.out[OUT_FRAC_FL]) + energy(n.out[OUT_FRAC_FR])));
    });

    test("rotation offset turns the room", [] {
        Settings s;
        s.kick.chance = 1.0f;
        s.snare.hits = 0;
        s.spread = 0.0f;
        s.distance = 1.0f;
        s.depth = 2;
        s.rotateBars = 16;
        s.rotateOffset = 0.5f;  // half a turn: kick bursts now behind
        const Rec r = play(s, kBar);
        CHECK(energy(r.out[OUT_FRAC_RL]) + energy(r.out[OUT_FRAC_RR])
              > 3.0 * (energy(r.out[OUT_FRAC_FL]) + energy(r.out[OUT_FRAC_FR])));
    });

    test("stereo mode folds the rears into the fronts", [] {
        Settings s;
        s.stereo = true;
        const Rec r = play(s, kBar);
        CHECK(energy(r.out[OUT_MIX_RL]) == 0.0 && energy(r.out[OUT_MIX_RR]) == 0.0);
        CHECK(energy(r.out[OUT_MIX_FL]) > 1.0 && energy(r.out[OUT_MIX_FR]) > 1.0);
    });

    test("leaves only: just the deepest level sounds", [] {
        Settings s;
        s.leavesOnly = true;
        s.depth = 3;
        s.branch = 1.0f;
        const Rec r = play(s, kBar);
        int n = 0;
        for (const auto& h : r.hits)
            if (h.h.kind == HIT_FRACTAL) {
                CHECK(h.h.level == 3);
                ++n;
            }
        CHECK(n > 0);
    });

    test("every source makes bounded sound", [] {
        for (int src = SRC_KICK; src < SRC_COUNT; ++src) {
            Settings s;
            s.kick.hits = 0;
            s.snare.hits = 0;
            for (auto& sl : s.slots) sl.source = Source(src);
            Engine e;
            e.prepare(float(kSr));
            e.set(s);
            e.setSamplesPerStep(kStep);
            e.fireKick(1.0f);
            e.spawnNow(1.0f);
            Rec r;
            long long clock = 0;
            run(e, r, kSr, clock);
            float peak = 0.0f;
            bool finite = true;
            for (int o = 0; o < OUT_COUNT; ++o)
                for (float x : r.out[size_t(o)]) {
                    finite = finite && std::isfinite(x);
                    peak = std::max(peak, std::fabs(x));
                }
            if (!finite || peak < 0.01f || peak > 4.0f)
                std::printf("  %s: peak %.3f finite %d\n", sourceName(Source(src)), double(peak), int(finite));
            CHECK(finite);
            CHECK(peak > 0.01f && peak < 4.0f);
        }
    });

    test("dense settings stay finite and bounded", [] {
        Settings s;
        s.kick.chance = 1.0f;
        s.kick.hits = 8;
        s.snare.hits = 4;
        s.depth = 6;
        s.branch = 0.9f;
        s.decay = 0.95f;
        s.speedStep = 9;  // x4
        const Rec r = play(s, 4 * kBar);
        float peak = 0.0f;
        for (int o = 0; o < OUT_COUNT; ++o)
            for (float x : r.out[size_t(o)]) {
                CHECK(std::isfinite(x));
                peak = std::max(peak, std::fabs(x));
            }
        std::printf("  dense peak %.2f, %d fractal hits in 4 bars\n", double(peak), count(r, HIT_FRACTAL));
        CHECK(peak < 8.0f);
    });

    test("external clock: follows the pulses' phase, also at speed x2", [] {
        for (int sp : { kSpeedNormal, 7 }) {
            Settings s;
            s.speedStep = sp;
            Engine e;
            e.prepare(float(kSr));
            e.set(s);
            e.setSamplesPerStep(kStep * 1.01);  // tempo estimate 1 % slow: the phase lock must fix it
            e.setRunning(true);
            Rec r;
            long long clock = 0;
            for (int p = 0; p < 64; ++p) {  // one pulse per 16th, the first at the start
                e.clockPulse(1.0);
                run(e, r, int(kStep), clock);
            }
            const double want = 64.0 * (sp == kSpeedNormal ? 1.0 : 2.0);
            CHECK(std::fabs(e.position() - want) < 0.05);
        }
    });

    test("effects: change the sound, stay bounded and repeatable", [] {
        Settings dry;
        dry.crush = dry.decimate = dry.drive = dry.filter = 0.0f;
        Settings wet;
        wet.crush = wet.decimate = wet.drive = wet.filter = 1.0f;
        wet.crushChance = wet.decimateChance = wet.driveChance = wet.filterChance = 1.0f;
        const Rec a = play(dry, kBar), b = play(wet, kBar), c = play(wet, kBar);
        CHECK(count(a, HIT_FRACTAL) == count(b, HIT_FRACTAL));  // effects never change the pattern
        CHECK(a.out[OUT_FRAC_FL] != b.out[OUT_FRAC_FL]);
        CHECK(b.out[OUT_FRAC_FL] == c.out[OUT_FRAC_FL]);
        float peak = 0.0f;
        for (int o = 0; o < OUT_COUNT; ++o)
            for (float x : b.out[size_t(o)]) {
                CHECK(std::isfinite(x));
                peak = std::max(peak, std::fabs(x));
            }
        CHECK(peak < 4.0f);
        // amount 0 = off, whatever the chance
        Settings off = wet;
        off.crush = off.decimate = off.drive = off.filter = 0.0f;
        CHECK(play(off, kBar).out[OUT_FRAC_FL] == a.out[OUT_FRAC_FL]);
    });

    test("effects repeat under lock", [] {
        Settings s;
        s.lockBars = 1;
        s.rotateBars = 1;  // the room turns once per bar, so each bar starts at the same angle
        s.crushChance = s.decimateChance = s.driveChance = s.filterChance = 0.5f;
        const Rec r = play(s, 4 * kBar);
        // compare the fractal output of bars 2 and 3 sample by sample
        double diff = 0.0, sum = 0.0;
        for (int i = 0; i < kBar; ++i) {
            const double x = r.out[OUT_FRAC_FL][size_t(2 * kBar + i)], y = r.out[OUT_FRAC_FL][size_t(3 * kBar + i)];
            diff += (x - y) * (x - y);
            sum += x * x;
        }
        CHECK(sum > 0.0);
        CHECK(diff < 1e-6 * sum);
    });

    test("throw: silent at chance 0, sounding at chance 1", [] {
        Settings s;
        s.throwChance = 0.0f;
        const Rec a = play(s, kBar);
        CHECK(energy(a.out[OUT_THROW_L]) == 0.0 && energy(a.out[OUT_THROW_R]) == 0.0);
        s.throwChance = 1.0f;
        const Rec b = play(s, kBar);
        CHECK(energy(b.out[OUT_THROW_L]) > 0.1 && energy(b.out[OUT_THROW_R]) > 0.1);
    });

    test("base drive and crush change the mix, not the dry kick", [] {
        Settings s;
        const Rec a = play(s, kBar);
        s.baseDrive = 1.0f;
        s.baseCrush = 0.8f;
        const Rec b = play(s, kBar);
        CHECK(a.out[OUT_KICK] == b.out[OUT_KICK]);
        CHECK(a.out[OUT_MIX_FL] != b.out[OUT_MIX_FL]);
    });

    test("mutate: new seed, nudges within range, repeatable", [] {
        Genome g;
        const Genome m0 = mutate(g, 0.0f, 7);
        CHECK(m0.seed != g.seed);
        Genome rest = m0;
        rest.seed = g.seed;
        CHECK(rest == g);  // amount 0: only the seed
        CHECK(mutate(g, 1.0f, 7) == mutate(g, 1.0f, 7));
        CHECK(!(mutate(g, 1.0f, 7) == mutate(g, 1.0f, 8)));
        Genome x = g;
        for (int i = 0; i < 500; ++i) {
            x = mutate(x, 1.0f, uint32_t(i));
            CHECK(x.seed >= 1 && x.seed <= 9999);
            CHECK(x.depth >= 1 && x.depth <= kMaxDepth);
            CHECK(x.split >= 0 && x.split <= 3);
            CHECK(x.branch >= 0.05f && x.branch <= 1.0f);
            CHECK(x.lean >= -1.0f && x.lean <= 1.0f);
            CHECK(x.ratio >= 0.0f && x.ratio <= 12.0f);
            CHECK(x.filterChance >= 0.0f && x.filterChance <= 1.0f);
        }
    });

    test("undo: last in first out, keeps 8, survives saving", [] {
        UndoStack u;
        for (uint32_t i = 1; i <= 10; ++i) {
            Genome g;
            g.seed = i;
            g.branch = 0.1f * float(i % 10);
            u.push(g);
        }
        CHECK(u.size() == UndoStack::kUndo);
        UndoStack v;
        v.deserialise(u.serialise());
        CHECK(v.size() == UndoStack::kUndo);
        Genome g;
        CHECK(u.pop(g) && g.seed == 10);
        CHECK(v.pop(g) && g.seed == 10);
        CHECK(u.pop(g) && g.seed == 9);
        int left = 0;
        while (u.pop(g)) ++left;
        CHECK(left == 6);
        CHECK(g.seed == 3);  // 1 and 2 were dropped
    });

    test("cpu: 16 voices, 8-partial sources, every effect on every hit", [] {
        Settings s;
        s.kick.hits = 16;
        s.kick.chance = 1.0f;
        s.snare.hits = 16;
        s.snare.chance = 1.0f;
        s.depth = 6;
        s.branch = 1.0f;
        s.decay = 1.0f;
        s.crush = s.decimate = s.drive = s.filter = 1.0f;
        s.crushChance = s.decimateChance = s.driveChance = s.filterChance = s.throwChance = 1.0f;
        s.baseDrive = s.baseCrush = 0.5f;
        for (int i = kFirstFractalSlot; i < kSlots; ++i) {
            s.slots[size_t(i)].source = SRC_WEIER;
            s.slots[size_t(i)].ctrl = 0.0f;  // lambda 1.5: the most partials under Nyquist
            s.slots[size_t(i)].decay = 1.0f;
        }
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        std::array<std::vector<float>, OUT_COUNT> buf;
        float* ptrs[OUT_COUNT];
        for (int o = 0; o < OUT_COUNT; ++o) {
            buf[size_t(o)].resize(kBlock);
            ptrs[o] = buf[size_t(o)].data();
        }
        const int seconds = 20, blocks = seconds * kSr / kBlock;
        long voiceSum = 0;
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b) {
            e.render(ptrs, kBlock);
            voiceSum += e.activeFractalVoices();
        }
        const double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  %.2f%% of one core in real time here, %.1f voices on average\n", 100.0 * sec / seconds,
                    double(voiceSum) / blocks);
        CHECK(double(voiceSum) / blocks > 14.0);
        CHECK(sec < seconds * 0.2);  // sanity on the desktop; the SSP figure comes from the module
    });

    test("hits carry their tree: parent part starts before (or with) its child", [] {
        Settings s;
        s.jitterMs = 0.0f;
        s.swing = 0.0f;
        const Rec r = play(s, 2 * kBar);
        int n = 0;
        for (const auto& h : r.hits) {
            if (h.h.kind != HIT_FRACTAL) continue;
            ++n;
            CHECK(h.h.parentPos <= h.h.nodePos + 1e-6);
            CHECK(std::fabs(h.h.pos - h.h.nodePos) < 0.01);  // no jitter, no swing: plays where its part starts
            CHECK(h.h.nodePos - h.h.parentPos < s.span + 1e-3);
        }
        CHECK(n > 0);
    });

    test("surge import: kick and snare first, the rest in Surge's order", [] {
        const std::vector<std::string> surge = { "1-kick a.wav", "2-rim b.wav", "3-snare c.wav", "4-clap d.wav",
                                                 "5-perc e.wav", "6-tom f.wav", "7-hat g.wav", "8-open h.wav",
                                                 "readme.txt" };
        const auto plan = planSurgeImport(surge);
        CHECK(plan.size() == 8);
        if (plan.size() == 8) {
            CHECK(plan[0].from == "1-kick a.wav" && plan[0].to == "1-kick a.wav");
            CHECK(plan[1].from == "3-snare c.wav" && plan[1].to == "2-snare c.wav");
            CHECK(plan[2].from == "2-rim b.wav" && plan[2].to == "3-rim b.wav");
            CHECK(plan[7].from == "8-open h.wav" && plan[7].to == "8-open h.wav");
        }
        // the renamed files load into the slots the plan says
        std::vector<std::string> renamed;
        for (const auto& p : plan) renamed.push_back(p.to);
        const auto slots = kette::assignKitFiles(renamed);
        CHECK(slots[1] == "2-snare c.wav");
        CHECK(slots[2] == "3-rim b.wav");
    });

    test("micro chop: six grains, 60 down to 5 ms, in slots 3-8", [] {
        // a source: 12 decaying noise clicks of different loudness, 150 ms apart
        std::vector<float> src(size_t(kSr * 2), 0.0f);
        kette::Rng r;
        r.seed(5);
        for (int c = 0; c < 12; ++c) {
            const size_t at = size_t(c) * size_t(kSr * 0.15) + 2000;
            const float amp = 0.2f + 0.06f * float(c % 7);
            for (int k = 0; k < kSr / 20; ++k)
                src[at + size_t(k)] = amp * (r.uniform() * 2.0f - 1.0f) * std::exp(-float(k) / (kSr * 0.01f));
        }
        const std::string dir = "/tmp/frond-test-micro";
        std::string werr;
        CHECK(ahz::writeWavMono(dir + "-src.wav", src, kSr, ahz::WavFormat::Float32, werr));
        const auto res = microChop({ dir + "-src.wav" }, dir);
        CHECK(res.ok);
        CHECK(res.hits == kMicroHits);
        CHECK(res.candidates >= 12);
        std::vector<std::string> names(res.names.begin(), res.names.end());
        const auto slots = kette::assignKitFiles(names);
        for (int i = 0; i < kMicroHits; ++i) {
            CHECK(slots[size_t(kFirstFractalSlot + i)] == res.names[size_t(i)]);
            kette::Sample s;
            std::string err;
            CHECK(kette::loadWav(dir + "/" + res.names[size_t(i)], s, err));
            const double ms = 1000.0 * double(s.data.size()) / s.sampleRate;
            CHECK(std::fabs(ms - microLengthMs(i)) < 0.2);
            float peak = 0.0f;
            for (float v : s.data) peak = std::max(peak, std::fabs(v));
            CHECK(std::fabs(peak - 0.891f) < 0.01f);
            CHECK(std::fabs(s.data.front()) < 0.05f && std::fabs(s.data.back()) < 0.05f);  // faded
        }
    });

    test("samples play from their slot; audition plays with the bursts off", [] {
        kette::Sample smp;
        smp.sampleRate = float(kSr);
        smp.data.assign(4800, 0.0f);
        for (size_t i = 0; i < smp.data.size(); ++i) smp.data[i] = 0.5f * std::sin(0.05f * float(i));
        Settings s;
        s.kick.hits = 0;
        s.snare.hits = 0;
        s.slots[3].source = SRC_SAMPLE;
        s.gateMode = GATE_HOLD;  // bursts off: the gate is low
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setSample(3, &smp);
        CHECK(!e.fractalOn());
        e.audition(3, 1.0f);
        Rec r;
        long long clock = 0;
        run(e, r, 9600, clock);
        CHECK(count(r, HIT_FRACTAL) == 1);
        CHECK(energy(r.out[OUT_FRAC_FL]) > 1.0);
        e.audition(3, 1.0f);
        Rec r2;
        run(e, r2, 256, clock);
        e.stopSampleVoices();  // the kit is about to go away
        CHECK(e.activeFractalVoices() == 0);
        // sample source with no sample: falls back to a synth rather than going silent
        e.setSample(3, nullptr);
        e.audition(3, 1.0f);
        Rec r3;
        run(e, r3, 4800, clock);
        CHECK(energy(r3.out[OUT_FRAC_FL]) > 0.1);
    });

    // a locked engine fed one pulse per 16th for `pulses` steps
    auto pulsed = [](Engine& e, Rec& r, long long& clock, int pulses, double samplesPerPulse) {
        for (int p = 0; p < pulses; ++p) {
            e.clockPulse(1.0);
            run(e, r, int(samplesPerPulse), clock);
        }
    };

    test("locked: halts when the clock stops, follows a faster clock", [&] {
        Engine e;
        e.prepare(float(kSr));
        e.set(Settings{});
        e.setSamplesPerStep(kStep);
        e.setLocked(true);
        e.reset();
        e.setRunning(true);  // after reset: starts on the first pulse
        Rec r;
        long long clock = 0;
        pulsed(e, r, clock, 16, kStep);
        CHECK(e.running());
        CHECK(std::fabs(e.position() - 16.0) < 0.05);
        run(e, r, 4 * kBar, clock);  // the clock stops
        CHECK(e.position() <= 17.0 + 1e-6);
        const int kicks = count(r, HIT_KICK);
        Rec quiet;
        run(e, quiet, kBar, clock);
        CHECK(count(quiet, HIT_KICK) == 0);
        // the clock comes back 10 % faster: the position keeps up with it, pulse by pulse
        pulsed(e, r, clock, 32, kStep * 0.9);
        CHECK(std::fabs(e.position() - 48.0) < 1.05);
        CHECK(count(r, HIT_KICK) > kicks);
    });

    test("locked: RUN waits for the clock's next bar line", [&] {
        Settings s;
        s.kick.chance = 1.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setLocked(true);
        Rec r;
        long long clock = 0;
        pulsed(e, r, clock, 5, kStep);  // the clock is at step 5
        e.setRunning(true);
        CHECK(!e.running() && e.waitingForBar());
        pulsed(e, r, clock, 10, kStep);  // steps 5..14: still waiting
        CHECK(!e.running());
        CHECK(count(r, HIT_KICK) == 0);
        pulsed(e, r, clock, 2, kStep);  // step 16: the bar line
        CHECK(e.running());
        CHECK(count(r, HIT_KICK) >= 1);
    });

    test("unlocking while waiting for the bar line starts at once", [&] {
        Engine e;
        e.prepare(float(kSr));
        e.set(Settings{});
        e.setLocked(true);
        Rec r;
        long long clock = 0;
        pulsed(e, r, clock, 3, kStep);
        e.setRunning(true);
        CHECK(e.waitingForBar());
        e.setLocked(false);
        CHECK(e.running() && !e.waitingForBar());
    });

    test("polymeter: a 3-step kick against 16", [] {
        Settings s;
        s.kick = { 1, 0, 1.0f, false, 0.0f, 0.0f, 3 };
        s.snare.hits = 0;
        const Rec r = play(s, 2 * kBar);
        CHECK(count(r, HIT_KICK) == 11);  // steps 0, 3, ... 30
        std::vector<long long> at;
        for (const auto& h : r.hits)
            if (h.h.kind == HIT_KICK) at.push_back(h.at);
        bool even = true;
        for (size_t i = 1; i < at.size(); ++i) even = even && std::llabs(at[i] - at[i - 1] - 3 * (long long)kStep) <= 1;
        CHECK(even);
    });

    test("base swing delays every second 16th", [] {
        Settings s;
        s.kick = { 16, 0, 1.0f, false, 0.0f, 0.0f, 16 };
        s.snare.hits = 0;
        s.baseSwing = 0.5f;
        const Rec r = play(s, kBar);
        std::vector<long long> at;
        for (const auto& h : r.hits)
            if (h.h.kind == HIT_KICK) at.push_back(h.at);
        CHECK(at.size() == 16);
        if (at.size() == 16) {
            CHECK(std::llabs(at[1] - (long long)(1.5 * kStep)) <= 1);
            CHECK(std::llabs(at[2] - (long long)(2 * kStep)) <= 1);
        }
    });

    test("flam and level drag move burst hits by milliseconds", [] {
        Settings s;
        s.jitterMs = 0.0f;
        s.swing = 0.0f;
        s.snare.hits = 0;
        s.kick.driftMs = 0.0f;
        const Rec a = play(s, kBar);
        s.flamMs = 10.0f;
        s.levelDragMs = 2.0f;
        const Rec b = play(s, kBar);
        std::vector<Rec::H> fa, fb;
        for (const auto& h : a.hits) if (h.h.kind == HIT_FRACTAL) fa.push_back(h);
        for (const auto& h : b.hits) if (h.h.kind == HIT_FRACTAL) fb.push_back(h);
        CHECK(fa.size() == fb.size() && !fa.empty());
        // the offsets change the order hits play in: pair them by where they sit in the tree
        auto byTree = [](const Rec::H& x, const Rec::H& y) {
            return std::make_tuple(x.h.nodePos, x.h.level, x.h.slot) < std::make_tuple(y.h.nodePos, y.h.level, y.h.slot);
        };
        std::sort(fa.begin(), fa.end(), byTree);
        std::sort(fb.begin(), fb.end(), byTree);
        for (size_t i = 0; i < std::min(fa.size(), fb.size()); ++i) {
            const long long want = (long long)((10.0 + 2.0 * fa[i].h.level) * kSr / 1000.0);
            CHECK(std::llabs((fb[i].at - fa[i].at) - want) <= 2);
        }
    });

    test("snap 1 puts every burst hit on the grid", [] {
        for (float grid : { 0.5f, 1.0f / 3.0f }) {
            Settings s;
            s.snap = 1.0f;
            s.snapGrid = grid;
            s.jitterMs = 8.0f;
            s.split = SPLIT_5;
            const Rec r = play(s, 2 * kBar);
            int n = 0;
            for (const auto& h : r.hits) {
                if (h.h.kind != HIT_FRACTAL) continue;
                ++n;
                const double steps = double(h.at) / kStep / grid;
                const double off = std::fabs(steps - std::round(steps)) * grid * kStep;
                if (off > 1.5 && n < 4) std::printf("  off grid by %.1f samples at %lld (level %d)\n", off, h.at, h.h.level);
                CHECK(off <= 1.5);  // within a sample or so
            }
            CHECK(n > 0);
        }
    });

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? 1 : 0;
}
