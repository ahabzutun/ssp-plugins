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
#include "frond/Macros.h"
#include "frond/Mutate.h"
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

// ---- grown rhythm helpers ----
using Leaves = std::vector<std::tuple<long, int>>;  // (position in 1/960 step incl. shift, hit bits)
static Leaves grownLeaves(const GrowSettings& g, int64_t bar, uint32_t seed = 7) {
    std::array<uint8_t, kGrowSteps> theme{}, anchors{};
    theme[0] = theme[10] = CELL_KICK;
    theme[4] = theme[12] = CELL_SNARE;
    anchors[0] = CELL_KICK;
    anchors[4] = anchors[12] = CELL_SNARE;
    GrownBar b;
    b.grow(theme, anchors, g, seed, bar);
    Leaves v;
    for (int i = 0; i < b.leafCount(); ++i) {
        const GrowLeaf& l = b.leaf(i);
        v.emplace_back(std::lround((l.pos + l.shift) * 960.0), int(l.hits));
    }
    std::sort(v.begin(), v.end());
    return v;
}
static double similarity(const Leaves& a, const Leaves& b) {  // Jaccard on (place, bits)
    size_t same = 0;
    for (const auto& x : a) same += std::count(b.begin(), b.end(), x) ? 1 : 0;
    const size_t all = a.size() + b.size() - same;
    return all ? double(same) / double(all) : 1.0;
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
    {
        Settings s;
        s.growth = 8.0f;  // the most rules: 8 per bar over a 32-bar memory, grown again every step
        s.gravity = 0.0f;
        s.offGrid = 1.0f;
        cases.push_back({ "grown rhythm, the most rules", s, true });
    }
    {
        Settings s;
        s.form = FORM_CLUSTERS;
        s.clusterRate = 16.0f;
        s.clump = 0.8f;
        s.shape = SHAPE_MIXED;
        s.depth = 5;
        s.cascade = 1.0f;
        s.energy = 1.0f;
        s.refill = 1.0f;
        s.generations = 4;
        s.mutation = 0.5f;
        cases.push_back({ "cascades, the fullest pool", s, true });
    }
    {
        Settings s;
        s.form = FORM_CLUSTERS;
        s.shape = SHAPE_MIXED;
        s.cascade = 0.6f;
        s.evolve = 1.0f;
        s.driftRate = 4.0f;
        s.arc = 1.0f;
        s.phraseBars = 4;
        cases.push_back({ "evolve, everything moving", s, true });
    }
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
    Settings toned = wet;  // and a tone filter on every slot, velocity shaping the sound
    for (auto& sl : toned.slots) {
        sl.cutoff = 0.6f;
        sl.reso = 0.5f;
        sl.ftype = 1;
    }
    toned.velTone = 1.0f;
    toned.accent = 1.0f;
    toned.contour = 1.0f;
    cases.push_back({ "the same, tone filters, dynamics", toned, true });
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

    test("grown rhythm: bars change, but each stays close to the one before", [] {
        GrowSettings g;
        g.growth = 2.0f;
        g.gravity = 0.3f;
        double sim = 0.0;
        std::vector<Leaves> seen;
        for (int b = 20; b < 60; ++b) {
            const Leaves now = grownLeaves(g, b), next = grownLeaves(g, b + 1);
            sim += similarity(now, next);
            if (std::find(seen.begin(), seen.end(), now) == seen.end()) seen.push_back(now);
        }
        sim /= 40.0;
        std::printf("      neighbour similarity %.2f, %zu different bars of 40\n", sim, seen.size());
        CHECK(sim > 0.5);
        CHECK(seen.size() >= 20);
    });

    test("grown rhythm: gravity keeps it near the theme, no gravity wanders off", [] {
        GrowSettings g;
        g.growth = 3.0f;
        const Leaves theme = grownLeaves(GrowSettings{}, 0);
        auto nearTheme = [&](float gravity) {
            g.gravity = gravity;
            double sim = 0.0;
            for (int b = 40; b < 80; ++b) sim += similarity(grownLeaves(g, b), theme);
            return sim / 40.0;
        };
        const double home = nearTheme(1.0f), away = nearTheme(0.0f);
        std::printf("      like the theme: gravity 1 %.2f, gravity 0 %.2f\n", home, away);
        CHECK(home > away + 0.15);
        CHECK(home > 0.4);
    });

    test("grown rhythm: off-grid 0 stays on 32nds; off-grid 1 leaves the grid", [] {
        GrowSettings g;
        g.growth = 3.0f;
        g.offGrid = 0.0f;
        bool onGrid = true;
        for (int b = 0; b < 40; ++b)
            for (const auto& l : grownLeaves(g, b)) onGrid = onGrid && std::get<0>(l) % 480 == 0;
        CHECK(onGrid);
        g.offGrid = 1.0f;
        int off = 0;
        for (int b = 0; b < 40; ++b)
            for (const auto& l : grownLeaves(g, b)) off += std::get<0>(l) % 240 != 0;
        CHECK(off > 20);
    });

    test("grown rhythm: anchors hold; density fills or thins", [] {
        GrowSettings g;
        g.growth = 4.0f;
        g.gravity = 0.0f;
        bool anchors = true;
        for (int b = 0; b < 40; ++b) {
            const Leaves v = grownLeaves(g, b);
            auto has = [&](long at, int bit) {
                for (const auto& l : v)
                    if (std::get<0>(l) == at && (std::get<1>(l) & bit)) return true;
                return false;
            };
            anchors = anchors && has(0, CELL_KICK) && has(4 * 960, CELL_SNARE) && has(12 * 960, CELL_SNARE);
        }
        CHECK(anchors);
        auto hits = [&](float density) {
            g.density = density;
            size_t n = 0;
            for (int b = 0; b < 40; ++b) n += grownLeaves(g, b).size();
            return n;
        };
        CHECK(hits(1.0f) > hits(0.0f) + 40);
    });

    test("grown rhythm in the engine: Lock loops the bars just heard", [] {
        Settings s;
        s.growth = 2.0f;
        s.kick.chance = s.snare.chance = 1.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        run(e, r, 5 * kBar + kBar / 2, clock);  // into bar 6 (index 5)
        s.lockBars = 2;
        e.set(s);  // loops bars 5 and 6 (index 4, 5)
        run(e, r, 4 * kBar + kBar / 2, clock);
        auto base = [&](int bar) {
            auto v = barHits(r, bar);
            v.erase(std::remove_if(v.begin(), v.end(), [](const auto& h) { return std::get<1>(h) == HIT_FRACTAL; }), v.end());
            return v;
        };
        CHECK(!base(6).empty());
        CHECK(base(6) == base(4));
        CHECK(base(7) == base(5));
        CHECK(base(8) == base(4));
        CHECK(base(4) != base(5) || base(3) != base(4));
    });

    test("grown rhythm: kick and snare land off the 16th grid with off-grid", [] {
        Settings s;
        s.growth = 3.0f;
        s.offGrid = 1.0f;
        s.kick.chance = s.snare.chance = 1.0f;
        s.kick.driftMs = s.snare.driftMs = 0.0f;
        const Rec r = play(s, 16 * kBar);
        int off = 0, all = 0;
        for (const auto& h : r.hits) {
            if (h.h.kind == HIT_FRACTAL) continue;
            ++all;
            off += std::abs(std::fmod(double(h.at), kStep)) > 1.0;
        }
        std::printf("      %d of %d base hits off the 16th grid\n", off, all);
        CHECK(off > all / 10);
    });

    test("clusters: no beat skeleton, about the asked number of hits, clumpy", [] {
        Settings s;
        s.form = FORM_CLUSTERS;
        s.spawn = SPAWN_GATE;  // base hits only
        s.kick.driftMs = s.snare.driftMs = 0.0f;
        s.clusterRate = 8.0f;
        const int bars = 32;
        auto ioiSpread = [&](float clump, double* perBar, double* onOne) {
            s.clump = clump;
            const Rec r = play(s, bars * kBar);
            std::vector<long long> t;
            int one = 0, kicks = 0;
            for (const auto& h : r.hits) {
                t.push_back(h.at);
                if (h.h.kind == HIT_KICK) {
                    ++kicks;
                    one += h.at % kBar < 600;  // on the bar line
                }
            }
            std::sort(t.begin(), t.end());
            *perBar = double(t.size()) / bars;
            *onOne = kicks ? double(one) / bars : 0.0;
            double m = 0.0, v = 0.0;
            const size_t k = t.size() > 1 ? t.size() - 1 : 1;
            for (size_t i = 1; i < t.size(); ++i) m += double(t[i] - t[i - 1]);
            m /= double(k);
            for (size_t i = 1; i < t.size(); ++i) v += (double(t[i] - t[i - 1]) - m) * (double(t[i] - t[i - 1]) - m);
            return std::sqrt(v / double(k)) / m;  // coefficient of variation of the gaps
        };
        double perBar = 0, onOne = 0, perBar2 = 0, onOne2 = 0;
        const double scattered = ioiSpread(0.0f, &perBar, &onOne), clumped = ioiSpread(1.0f, &perBar2, &onOne2);
        std::printf("      hits per bar %.1f / %.1f, bars with a kick on 1: %.0f%%, gap spread %.2f -> %.2f\n", perBar,
                    perBar2, 100.0 * onOne2, scattered, clumped);
        CHECK(perBar > 5.0 && perBar < 11.0);
        CHECK(perBar2 > 5.0 && perBar2 < 11.0);
        CHECK(clumped > scattered + 0.3);
        CHECK(onOne2 < 0.5);
    });

    test("clusters loop under lock", [] {
        Settings s;
        s.form = FORM_CLUSTERS;
        s.lockBars = 1;
        const Rec r = play(s, 4 * kBar);
        CHECK(!barHits(r, 2).empty());
        CHECK(barHits(r, 2) == barHits(r, 3));
    });

    test("gestures: one voice per burst, hits at least 30 ms apart, a bounce speeds up", [] {
        for (Shape sh : { SHAPE_BOUNCE, SHAPE_STUTTER, SHAPE_SCATTER, SHAPE_RUSH, SHAPE_FALL }) {
            Settings s;
            s.shape = sh;
            s.kick.hits = 1;
            s.snare.hits = 0;
            s.snare.anchor = false;
            s.kick.chance = 1.0f;
            s.branch = 1.0f;
            s.jitterMs = 0.0f;
            s.span = 8.0f;
            s.kick.driftMs = 0.0f;  // no early kick from the next bar
            const Rec r = play(s, kBar - 600);
            std::vector<long long> t;
            std::vector<int> slots;
            for (const auto& h : r.hits)
                if (h.h.kind == HIT_FRACTAL) {
                    t.push_back(h.at);
                    slots.push_back(h.h.slot);
                }
            CHECK(t.size() >= 3);
            bool spaced = true, oneSlot = true;
            for (size_t i = 1; i < t.size(); ++i) spaced = spaced && t[i] - t[i - 1] >= kSr * 30 / 1000 - 1;
            for (int sl : slots) oneSlot = oneSlot && sl == slots[0];
            CHECK(spaced);
            CHECK(oneSlot);
            if (sh == SHAPE_BOUNCE && t.size() >= 4) CHECK(t[1] - t[0] > t[t.size() - 1] - t[t.size() - 2]);
            if (sh == SHAPE_FALL && t.size() >= 4) CHECK(t[1] - t[0] < t[t.size() - 1] - t[t.size() - 2]);
        }
    });

    test("cascades: off changes nothing, on adds later generations, capped by Generations", [] {
        Settings s;
        const Rec a = play(s, 8 * kBar);
        Settings z = s;
        z.energy = 1.0f;
        z.generations = 4;  // cascade 0: the pool and the cap must not matter
        const Rec b = play(z, 8 * kBar);
        CHECK(a.hits.size() == b.hits.size());
        bool same = a.hits.size() == b.hits.size();
        for (size_t i = 0; same && i < a.hits.size(); ++i) same = a.hits[i].at == b.hits[i].at && a.hits[i].h.slot == b.hits[i].h.slot;
        CHECK(same);
        for (int g : { 2, 3 }) {
            Settings c = s;
            c.cascade = 1.0f;
            c.energy = 1.0f;
            c.refill = 1.0f;
            c.generations = g;
            const Rec r = play(c, 8 * kBar);
            int maxGen = 0;
            for (const auto& h : r.hits)
                if (h.h.kind == HIT_FRACTAL) maxGen = std::max(maxGen, int(h.h.gen));
            std::printf("    generations %d: %d fractal hits (without: %d), deepest %d\n", g, count(r, HIT_FRACTAL),
                        count(a, HIT_FRACTAL), maxGen);
            CHECK(count(r, HIT_FRACTAL) > count(a, HIT_FRACTAL));
            CHECK(maxGen == g - 1);
        }
    });

    test("cascades: the pool limits activity; without refill it runs dry", [] {
        Settings s;
        s.cascade = 1.0f;
        s.generations = 4;
        auto cascaded = [](const Rec& r, int fromBar, int toBar) {
            int n = 0;
            for (const auto& h : r.hits)
                if (h.h.kind == HIT_FRACTAL && h.h.gen > 0 && h.at >= (long long)fromBar * kBar && h.at < (long long)toBar * kBar) ++n;
            return n;
        };
        s.energy = 0.0f;
        s.refill = 0.0f;
        const Rec dry = play(s, 16 * kBar);
        s.energy = 1.0f;
        s.refill = 0.0f;
        const Rec once = play(s, 16 * kBar);
        s.refill = 1.0f;
        const Rec full = play(s, 16 * kBar);
        std::printf("    later generations, bars 8-16: dry %d, one pool %d, refilled %d (first bars of one pool: %d)\n",
                    cascaded(dry, 8, 16), cascaded(once, 8, 16), cascaded(full, 8, 16), cascaded(once, 0, 2));
        CHECK(cascaded(dry, 0, 16) <= 8);           // 8 hits is all the smallest pool has
        CHECK(cascaded(once, 0, 2) > 0);
        CHECK(cascaded(once, 8, 16) == 0);          // spent, never refilled
        CHECK(cascaded(full, 8, 16) > 0);
    });

    test("inheritance: Mutation 0 keeps a lineage on one voice and colour, 1 lets it wander", [] {
        auto voices = [](float mutation) {
            Settings s;
            s.kick.hits = 1;
            s.snare.hits = 0;
            s.snare.anchor = false;
            s.kick.chance = 1.0f;
            s.kick.driftMs = 0.0f;
            s.branch = 1.0f;
            s.depth = 4;
            s.mutation = mutation;
            s.cascade = 1.0f;
            s.energy = 1.0f;
            const Rec r = play(s, kBar - 600);
            std::vector<int> seen;
            for (const auto& h : r.hits)
                if (h.h.kind == HIT_FRACTAL && std::find(seen.begin(), seen.end(), int(h.h.slot)) == seen.end()) seen.push_back(h.h.slot);
            return int(seen.size());
        };
        const int v0 = voices(0.0f), v1 = voices(1.0f), vh = voices(0.4f);
        std::printf("    voices in one lineage: mutation 0 -> %d, 0.4 -> %d, 1 -> %d\n", v0, vh, v1);
        CHECK(v0 == 1);
        CHECK(v1 > v0);
        CHECK(vh >= v0);
    });

    test("cascades repeat under Lock", [] {
        Settings s;
        s.cascade = 0.8f;
        s.generations = 4;
        s.energy = 0.4f;
        s.refill = 0.3f;
        s.form = FORM_CLUSTERS;
        s.shape = SHAPE_MIXED;
        s.mutation = 0.5f;
        s.lockBars = 2;
        const Rec r = play(s, 7 * kBar);
        auto bars = [&](int b) {
            auto x = barHits(r, b);
            auto y = barHits(r, b + 1);
            for (auto& h : y) std::get<0>(h) += kBar;
            x.insert(x.end(), y.begin(), y.end());
            return x;
        };
        int later = 0;
        for (const auto& h : r.hits) later += h.h.gen > 0;
        CHECK(later > 0);
        CHECK(!bars(2).empty());
        CHECK(bars(2) == bars(4));
    });

    test("evolve 0 changes nothing, whatever drift rate, phrase and arc say", [] {
        Settings s;
        s.cascade = 0.5f;
        const Rec a = play(s, 16 * kBar);
        s.driftRate = 4.0f;
        s.phraseBars = 4;
        s.arc = 1.0f;
        const Rec b = play(s, 16 * kBar);
        bool same = a.hits.size() == b.hits.size();
        for (size_t i = 0; same && i < a.hits.size(); ++i) same = a.hits[i].at == b.hits[i].at && a.hits[i].h.slot == b.hits[i].h.slot;
        CHECK(same);
    });

    // one evolved setting per bar, read at the bar line
    struct EvoBar {
        Settings s;
        Engine::Phase p;
        int kicks = 0, snares = 0, fractal = 0;
    };
    auto evolveRun = [](const Settings& s, int bars, int lockAt = -1, int lockBars = 0, int unlockAt = -1) {
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        std::vector<EvoBar> v;
        long long clock = 0;
        for (int b = 0; b < bars; ++b) {
            Settings t = s;
            t.lockBars = (lockAt >= 0 && b >= lockAt && (unlockAt < 0 || b < unlockAt)) ? lockBars : 0;
            e.set(t);
            Rec rec;
            run(e, rec, kBar / 2, clock);  // the bar's settings are planned by now
            EvoBar eb{ e.evolved(), e.phase() };
            run(e, rec, kBar - kBar / 2, clock);
            eb.kicks = count(rec, HIT_KICK);
            eb.snares = count(rec, HIT_SNARE);
            eb.fractal = count(rec, HIT_FRACTAL);
            v.push_back(eb);
        }
        return v;
    };

    test("drift: slow walks around the knobs, within range, centred", [&] {
        Settings s;
        s.evolve = 1.0f;
        s.arc = 0.0f;  // drift alone
        s.span = 4.0f;
        s.growth = 2.0f;
        const auto v = evolveRun(s, 256);
        double lo = 99, hi = -99, mean = 0, maxStep = 0, glo = 99, ghi = -99;
        for (size_t i = 0; i < v.size(); ++i) {
            const double sp = std::log2(double(v[i].s.span) / 4.0);
            lo = std::min(lo, sp);
            hi = std::max(hi, sp);
            mean += sp / double(v.size());
            glo = std::min(glo, double(v[i].s.growth));
            ghi = std::max(ghi, double(v[i].s.growth));
            if (i) maxStep = std::max(maxStep, std::fabs(double(v[i].s.growth - v[i - 1].s.growth)));
        }
        std::printf("    span %.2f..%.2f octaves (mean %+.2f), growth %.2f..%.2f, biggest step per bar %.2f\n", lo, hi, mean, glo, ghi, maxStep);
        CHECK(hi - lo > 1.0);           // it moves
        CHECK(lo >= -1.51 && hi <= 1.51); // by up to Evolve x its range
        CHECK(std::fabs(mean) < 0.6);   // around the knob
        CHECK(ghi - glo > 1.5);
        CHECK(maxStep < 1.0);           // slowly: no jumps from bar to bar
        Settings h = s;
        h.evolve = 0.25f;
        const auto w = evolveRun(h, 256);
        double whi = -99, wlo = 99;
        for (const auto& b : w) {
            whi = std::max(whi, double(b.s.growth));
            wlo = std::min(wlo, double(b.s.growth));
        }
        CHECK(whi - wlo < ghi - glo);   // less Evolve, smaller walks
    });

    test("phrases: breakdowns thin the floor, fills cascade, the kick sometimes goes", [&] {
        Settings s;
        s.evolve = 1.0f;
        s.arc = 1.0f;
        s.phraseBars = 8;
        s.driftRate = 0.25f;
        s.cascade = 0.2f;
        const auto v = evolveRun(s, 160);
        double floorPeak = 0, floorBreak = 0, fracFill = 0, fracRest = 0;
        int nPeak = 0, nBreak = 0, nFill = 0, nRest = 0, kickOut = 0, kickOutKicks = 0;
        for (const auto& b : v) {
            const int floor = b.kicks + b.snares;
            if (b.p.breakdown) {
                floorBreak += floor;
                ++nBreak;
                if (b.p.kickOut) {
                    ++kickOut;
                    kickOutKicks += b.kicks;
                }
            } else if (b.p.intensity > 0.6f && !b.p.fill) {
                floorPeak += floor;
                ++nPeak;
            }
            if (b.p.fill) {
                fracFill += b.fractal;
                ++nFill;
            } else {
                fracRest += b.fractal;
                ++nRest;
            }
        }
        std::printf("    kick+snare per bar: peaks %.1f, breakdowns %.1f; burst hits: fills %.1f, other bars %.1f; %d kickless bars\n",
                    floorPeak / nPeak, floorBreak / std::max(1, nBreak), fracFill / std::max(1, nFill), fracRest / nRest, kickOut);
        CHECK(nBreak > 0 && nFill > 0 && nPeak > 0);
        CHECK(floorBreak / nBreak < 0.6 * floorPeak / nPeak);
        CHECK(fracFill / nFill > fracRest / nRest);
        CHECK(kickOut > 0);
        CHECK(kickOutKicks <= kickOut);  // at most a drifted kick from the bar before
        // the phrase position steps through the phrase
        CHECK(v[0].p.phraseBar == 0 && v[7].p.phraseBar == 7 && v[8].p.phraseBar == 0);
    });

    test("Lock freezes Evolve: the loop repeats, the clock stands, unlocking carries on", [&] {
        Settings s;
        s.evolve = 1.0f;
        s.arc = 1.0f;
        s.driftRate = 4.0f;
        s.phraseBars = 4;
        s.cascade = 0.5f;
        s.form = FORM_CLUSTERS;
        s.shape = SHAPE_MIXED;
        const auto v = evolveRun(s, 30, 10, 2, 20);
        bool repeats = true;
        for (int b = 13; b < 20; ++b) repeats = repeats && v[size_t(b)].p.evoBar == v[size_t(b - 2)].p.evoBar &&
                                                v[size_t(b)].s.span == v[size_t(b - 2)].s.span;
        std::printf("    evolve bars: 8..11 %lld %lld %lld %lld, locked 18 19 %lld %lld, unlocked 20 21 %lld %lld\n",
                    (long long)v[8].p.evoBar, (long long)v[9].p.evoBar, (long long)v[10].p.evoBar, (long long)v[11].p.evoBar,
                    (long long)v[18].p.evoBar, (long long)v[19].p.evoBar, (long long)v[20].p.evoBar, (long long)v[21].p.evoBar);
        CHECK(repeats);
        // the loop is the bars just heard (bar 10 was planned before the lock came)
        CHECK(v[11].p.evoBar < 10 && v[13].p.evoBar == v[11].p.evoBar);
        // unlocked, it goes on from the loop, one bar per bar, and did not run on while locked
        CHECK(v[22].p.evoBar == v[21].p.evoBar + 1 && v[23].p.evoBar == v[22].p.evoBar + 1);
        CHECK(v[25].p.evoBar < 20);
    });

    test("Evolve under Lock: the hits repeat exactly", [] {
        Settings s;
        s.evolve = 1.0f;
        s.arc = 1.0f;
        s.driftRate = 4.0f;
        s.phraseBars = 4;
        s.cascade = 0.6f;
        s.form = FORM_CLUSTERS;
        s.shape = SHAPE_MIXED;
        s.lockBars = 4;
        const Rec r = play(s, 13 * kBar);
        auto bars = [&](int b) {
            std::vector<std::tuple<long long, int, int, int>> x;
            for (int i = 0; i < 4; ++i) {
                auto y = barHits(r, b + i);
                for (auto& h : y) std::get<0>(h) += (long long)i * kBar;
                x.insert(x.end(), y.begin(), y.end());
            }
            return x;
        };
        CHECK(!bars(4).empty());
        CHECK(bars(4) == bars(8));
    });

    test("played from outside, stopped: the pool refills, Evolve moves on, a fill cascades", [] {
        auto later = [](const Rec& r, long long from, long long to) {
            int n = 0;
            for (const auto& h : r.hits)
                if (h.h.kind == HIT_FRACTAL && h.h.gen > 0 && h.at >= from && h.at < to) ++n;
            return n;
        };
        Settings s;
        s.pattern = false;  // Triggers mode
        s.cascade = 1.0f;
        s.energy = 0.3f;
        s.refill = 0.5f;
        s.generations = 4;
        s.shape = SHAPE_MIXED;
        s.evolve = 1.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);  // not running: Teletype only sends triggers
        Rec r;
        long long clock = 0;
        for (int i = 0; i < 32; ++i) {  // a snare every half bar for 16 bars
            e.fireSnare(1.0f);
            run(e, r, kBar / 2, clock);
        }
        const long long evo = e.phase().evoBar;
        std::printf("    cascade hits: bars 0-4 %d, bars 12-16 %d; evolve bar %lld after 16 bars\n",
                    later(r, 0, 4LL * kBar), later(r, 12LL * kBar, 16LL * kBar), (long long)evo);
        CHECK(later(r, 12LL * kBar, 16LL * kBar) > 0);  // still cascading: the pool refilled
        CHECK(evo >= 14 && evo <= 16);
        // a fill: one trigger, much more cascading than a plain burst
        Settings f = s;
        f.cascade = 0.1f;
        f.evolve = 0.0f;
        auto one = [&](bool fill) {
            Engine x;
            x.prepare(float(kSr));
            x.set(f);
            x.setSamplesPerStep(kStep);
            Rec q;
            long long c = 0;
            run(x, q, 1000, c);
            if (fill) x.fillNow(1.0f);
            else x.spawnNow(1.0f);
            run(x, q, kBar, c);
            return later(q, 0, kBar);
        };
        const int plain = one(false), filled = one(true);
        std::printf("    later generations from one burst: %d, from a fill: %d\n", plain, filled);
        CHECK(filled > plain + 2);
    });

    test("Triggers mode, running: outside hits answer with bursts and cascades, Evolve runs", [&] {
        Settings s;
        s.pattern = false;
        s.cascade = 0.8f;
        s.evolve = 1.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(s);
        e.setSamplesPerStep(kStep);
        e.setRunning(true);
        Rec r;
        long long clock = 0;
        for (int i = 0; i < 16; ++i) {
            e.fireKick(0.9f);
            run(e, r, kBar, clock);
        }
        int gen0 = 0, gens = 0;
        for (const auto& h : r.hits)
            if (h.h.kind == HIT_FRACTAL) (h.h.gen ? gens : gen0)++;
        CHECK(count(r, HIT_KICK) == 16);  // only the outside kicks: the pattern rests
        CHECK(count(r, HIT_SNARE) == 0);
        CHECK(gen0 > 0 && gens > 0);
        CHECK(e.phase().evoBar >= 14);
    });

    test("macros: 0.5 changes nothing; down calms, up runs wild; themes set the groove", [] {
        Settings s;
        s.growth = 2.0f;
        s.cascade = 0.3f;
        s.evolve = 0.4f;
        Settings n = s;
        applyMacros(n, Macros{});
        bool same = n.growth == s.growth && n.gravity == s.gravity && n.branch == s.branch && n.depth == s.depth &&
                    n.span == s.span && n.cascade == s.cascade && n.generations == s.generations &&
                    n.mutation == s.mutation && n.crush == s.crush && n.evolve == s.evolve &&
                    n.driftRate == s.driftRate && n.rotateBars == s.rotateBars && n.kick.chance == s.kick.chance &&
                    n.kick.hits == s.kick.hits && n.clusterRate == s.clusterRate && n.form == s.form &&
                    n.accent == s.accent && n.velTone == s.velTone && n.kick.velRange == s.kick.velRange;
        CHECK(same);
        Macros lo, hi;
        for (float* f : { &lo.density, &lo.wander, &lo.sway, &lo.bloom, &lo.contagion, &lo.mutation, &lo.rust, &lo.weather, &lo.room, &lo.dynamics })
            *f = 0.0f;
        for (float* f : { &hi.density, &hi.wander, &hi.sway, &hi.bloom, &hi.contagion, &hi.mutation, &hi.rust, &hi.weather, &hi.room, &hi.dynamics })
            *f = 1.0f;
        Settings c = s, w = s;
        applyMacros(c, lo);
        applyMacros(w, hi);
        CHECK(c.growth == 0.0f && w.growth == 8.0f);
        CHECK(c.cascade == 0.0f && w.cascade == 1.0f && w.generations == 4);
        CHECK(c.depth == 1 && w.depth == 6 && c.span == 1.0f && std::fabs(w.span - 16.0f) < 0.01f);
        CHECK(c.evolve == 0.0f && w.evolve == 1.0f);
        CHECK(c.crush == 0.0f && c.crushChance == 0.0f && w.crush == 1.0f);
        CHECK(c.rotateBars == 16 && w.rotateBars == 1);
        CHECK(c.accent == 0.0f && c.kick.velRange == 0.0f && w.accent == 1.0f && w.velTone == 1.0f && w.contour == 1.0f);
        Macros t;
        t.wander = 0.75f;  // half way up: half way to the wild end
        Settings h = s;
        applyMacros(h, t);
        CHECK(std::fabs(h.growth - 5.0f) < 1e-4f);
        t = Macros{};
        t.theme = THEME_HALF_TIME;
        Settings ht = s;
        applyMacros(ht, t);
        CHECK(ht.kick.hits == 2 && ht.snare.hits == 1 && ht.snare.rotate == 8 && !ht.snare.anchor);
        t.theme = THEME_CLUSTERS;
        Settings cl = s;
        applyMacros(cl, t);
        CHECK(cl.form == FORM_CLUSTERS);
    });

    test("mutate rolls a new base seed only when asked; the undo text keeps it", [] {
        Genome g;
        g.seed = 5;
        g.baseSeed = 7;
        const Genome a = mutate(g, 0.3f, 99, false), b = mutate(g, 0.3f, 99, true);
        CHECK(a.baseSeed == 7 && b.baseSeed != 7 && a.seed == b.seed && a.branch == b.branch);
        UndoStack u;
        u.push(b);
        UndoStack v;
        v.deserialise(u.serialise());
        Genome back;
        CHECK(v.pop(back) && back.seed == b.seed && back.baseSeed == b.baseSeed && std::fabs(back.branch - b.branch) < 1e-3f);
        UndoStack old;  // saved before the base seed was kept
        old.deserialise("12,3,4,0.6000,0.0000,3.0000,0.2500,0.1500,0.2500,0.5000;");
        CHECK(old.pop(back) && back.seed == 12 && back.baseSeed == 0);
    });

    test("drawing rows: a cascade grows on above the hit that seeded it", [] {
        Settings s;
        s.cascade = 1.0f;
        s.energy = 1.0f;
        s.generations = 4;
        const Rec r = play(s, 4 * kBar);
        bool treeRows = true;
        int above = 0, cascaded = 0;
        for (const auto& h : r.hits) {
            if (h.h.kind != HIT_FRACTAL) continue;
            treeRows = treeRows && h.h.row == h.h.parentRow + 1 && h.h.row >= h.h.level;
            if (h.h.gen > 0) {
                ++cascaded;
                above += h.h.row > h.h.level;
            }
        }
        CHECK(treeRows);
        CHECK(cascaded > 0 && above == cascaded);
    });

    test("tone filter: a closed cutoff darkens the slot, Tune and Tone move the whole kit", [] {
        auto kickEnergy = [](float cutoff, int type, float tone) {
            Settings s;
            s.kick.hits = 0;
            s.snare.hits = 0;
            s.snare.anchor = false;
            s.kick.anchor = false;
            s.slots[0].cutoff = cutoff;
            s.slots[0].ftype = type;
            s.kitTone = tone;
            Engine e;
            e.prepare(float(kSr));
            e.set(s);
            e.setSamplesPerStep(kStep);
            e.fireKick(1.0f);
            Rec r;
            long long c = 0;
            run(e, r, kSr / 2, c);
            const auto& k = r.out[OUT_KICK];
            double all = 0, hf = 0;
            for (size_t i = 1; i < k.size(); ++i) {
                all += double(k[i]) * k[i];
                hf += double(k[i] - k[i - 1]) * (k[i] - k[i - 1]);
            }
            return std::make_pair(all, hf);
        };
        const auto open = kickEnergy(1.0f, 0, 0.0f), dark = kickEnergy(0.25f, 0, 0.0f), hp = kickEnergy(0.55f, 2, 0.0f);
        const auto toned = kickEnergy(1.0f, 0, -1.0f);
        std::printf("    kick high end: open %.3g, cutoff 0.25 %.3g, kit Tone -1 %.3g; body: open %.3g, high-pass %.3g\n",
                    open.second, dark.second, toned.second, open.first, hp.first);
        CHECK(dark.second < 0.5 * open.second);
        CHECK(toned.second < 0.8 * open.second);
        CHECK(hp.first < 0.5 * open.first);
        Settings t;
        t.kitTune = 7.0f;
        Engine e;
        e.prepare(float(kSr));
        e.set(t);
        CHECK(std::fabs(e.evolved().slots[2].pitch - (t.slots[2].pitch + 7.0f)) < 1e-4f);
    });

    test("kit drift: slots wander in pitch and brightness, within range", [&] {
        Settings s;
        s.kitDrift = 1.0f;
        const auto v = evolveRun(s, 128);
        float lo = 99, hi = -99, clo = 99, chi = -99;
        for (const auto& b : v) {
            lo = std::min(lo, b.s.slots[3].pitch - s.slots[3].pitch);
            hi = std::max(hi, b.s.slots[3].pitch - s.slots[3].pitch);
            clo = std::min(clo, b.s.slots[3].cutoff);
            chi = std::max(chi, b.s.slots[3].cutoff);
        }
        std::printf("    slot 4 over 128 bars: pitch %+.2f .. %+.2f st, cutoff %.2f .. %.2f\n", lo, hi, clo, chi);
        CHECK(hi - lo > 1.5f && lo >= -3.01f && hi <= 3.01f);
        CHECK(chi - clo > 0.05f);
    });

    test("accents, ghosts: the floor gets louder and softer hits; Lock still repeats", [] {
        auto floorVels = [](float accent, float ghosts, int* ghostCount) {
            Settings s;
            s.accent = accent;
            s.ghosts = ghosts;
            s.kick.velRange = 0.0f;
            s.snare.velRange = 0.0f;
            const Rec r = play(s, 16 * kBar);
            std::vector<float> v;
            int g = 0;
            for (const auto& h : r.hits) {
                if (h.h.kind != HIT_KICK && h.h.kind != HIT_SNARE) continue;
                v.push_back(h.h.velocity);
                if (h.h.kind == HIT_SNARE && h.h.velocity < 0.32f) ++g;
            }
            if (ghostCount) *ghostCount = g;
            return v;
        };
        auto spread = [](const std::vector<float>& v) {
            float lo = 1, hi = 0;
            for (float x : v) lo = std::min(lo, x), hi = std::max(hi, x);
            return hi - lo;
        };
        int g0 = 0, g1 = 0;
        const auto flat = floorVels(0.0f, 0.0f, &g0), acc = floorVels(1.0f, 0.0f, nullptr), gh = floorVels(0.0f, 1.0f, &g1);
        std::printf("    floor velocity spread: flat %.2f, accented %.2f; ghost snares %d -> %d (hits %zu -> %zu)\n",
                    spread(flat), spread(acc), g0, g1, flat.size(), gh.size());
        CHECK(spread(flat) < 0.01f);
        CHECK(spread(acc) > 0.15f);
        CHECK(g0 == 0 && g1 > 10 && gh.size() > flat.size());
        Settings l;
        l.accent = 1.0f;
        l.ghosts = 1.0f;
        l.contour = 1.0f;
        l.velTone = 1.0f;
        l.lockBars = 1;
        const Rec r = play(l, 4 * kBar);
        CHECK(!barHits(r, 2).empty() && barHits(r, 2) == barHits(r, 3));
    });

    test("burst contours: some bursts now swell or end on an accent", [] {
        auto rising = [](float contour) {
            Settings s;
            s.contour = contour;
            s.shape = SHAPE_STUTTER;  // even hits: any rise is the contour's
            s.branch = 1.0f;
            const Rec r = play(s, 16 * kBar);
            // a burst = fractal hits between two base hits
            int bursts = 0, rises = 0;
            float first = -1, last = -1;
            for (const auto& h : r.hits) {
                if (h.h.kind != HIT_FRACTAL) {
                    if (first >= 0) {
                        ++bursts;
                        rises += last > first * 1.15f;
                    }
                    first = last = -1;
                    continue;
                }
                if (first < 0) first = h.h.velocity;
                last = h.h.velocity;
            }
            return std::make_pair(rises, bursts);
        };
        const auto off = rising(0.0f), on = rising(1.0f);
        std::printf("    bursts ending louder than they start: contour 0 %d of %d, contour 1 %d of %d\n", off.first,
                    off.second, on.first, on.second);
        CHECK(off.first == 0);
        CHECK(on.first > on.second / 8);
    });

    test("vel tone: soft hits get quieter and darker against loud ones", [] {
        auto ratio = [](float vt) {
            auto energy = [&](float vel) {
                Settings s;
                s.kick.hits = s.snare.hits = 0;
                s.kick.anchor = s.snare.anchor = false;
                s.velTone = vt;
                Engine e;
                e.prepare(float(kSr));
                e.set(s);
                e.setSamplesPerStep(kStep);
                e.fireSnare(vel);
                Rec r;
                long long c = 0;
                run(e, r, kSr / 2, c);
                double sum = 0;
                for (float x : r.out[OUT_SNARE]) sum += double(x) * x;
                return sum;
            };
            return energy(0.3f) / energy(1.0f);
        };
        const double flat = ratio(0.0f), shaped = ratio(1.0f);
        std::printf("    soft / loud snare energy: vel tone 0 %.3f, vel tone 1 %.3f\n", flat, shaped);
        CHECK(shaped < 0.7 * flat);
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
