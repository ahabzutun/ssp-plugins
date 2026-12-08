// schwarm-prof: where the engine's time goes, part by part (for performance work).
//   schwarm-prof <pack-folder> [setting=default|stretched|worst]
// Warms an engine up like schwarm-bench, then times each part on its own, many times over, and
// prints microseconds per call and what that costs per second of audio at its own rate.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

#define private public  // reach the engine's parts
#include "schwarm/Engine.h"
#undef private

using namespace schwarm;

static double cpuNow() {
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

template <class F>
static double timeUs(int reps, F f) {
    const double t0 = cpuNow();
    for (int i = 0; i < reps; ++i) f();
    return (cpuNow() - t0) * 1e6 / reps;
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: schwarm-prof <pack-folder> [default|stretched|worst]\n");
        return 1;
    }
    std::string err;
    auto pack = loadPack(argv[1], err);
    if (!pack) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    const char* setting = argc > 2 ? argv[2] : "default";
    const int sr = 48000, block = 128;
    Engine e;
    e.prepare(float(sr));
    e.setPack(pack.get());
    float touches = 4.0f;
    e.params.motion = 0.6f;
    e.params.swell = 0.5f;
    if (!std::strcmp(setting, "stretched")) e.params.stretch = 1.0f, e.params.borrow = 0.6f, e.params.spread = 1.0f, touches = 6;
    if (!std::strcmp(setting, "worst"))
        e.params.stretch = 1.0f, e.params.borrow = 1.0f, e.params.spread = 1.5f, e.params.rest = 0.02f, e.params.grainMs = 20,
        touches = 20;
    std::vector<float> L(block), R(block);
    kette::Rng rng;
    rng.seed(7);
    const int touchEvery = std::max(1, int(sr / touches / block));
    double total = 0, worst = 0;
    const int blocks = 10 * sr / block;
    // blocks with and without a control tick, and how many hits they started
    double sum[2] = {}, mx[2] = {};
    int cnt[2] = {};
    struct Slow { double us; bool tick; int hits, voices; };
    std::vector<Slow> slow;
    for (int b = 0; b < blocks; ++b) {
        if (b % (sr / 8 / block) == 0) e.clockStep();
        if (b % touchEvery == 0) e.touch(rng.uniform(), rng.uniform(), 0.9f);
        const int ticks0 = e.ctlCount_;
        const uint64_t hits0 = e.totalHits();
        const double t0 = cpuNow();
        e.process(L.data(), R.data(), block);
        const double dt = cpuNow() - t0;
        const int tk = e.ctlCount_ != ticks0;
        sum[tk] += dt, mx[tk] = std::max(mx[tk], dt), ++cnt[tk];
        slow.push_back({ dt * 1e6, bool(tk), int(e.totalHits() - hits0), e.activeVoices() });
        total += dt, worst = std::max(worst, dt);
        e.clearHits();
    }
    const double blockUs = 1e6 * block / sr;
    for (int k = 0; k < 2; ++k)
        std::printf("blocks %s a control tick: %d, avg %.1f us, slowest %.1f us\n", k ? "with" : "without", cnt[k],
                    sum[k] * 1e6 / std::max(1, cnt[k]), mx[k] * 1e6);
    std::sort(slow.begin(), slow.end(), [](const Slow& a, const Slow& b) { return a.us > b.us; });
    std::printf("slowest blocks:");
    for (int k = 0; k < 6; ++k)
        std::printf("  %.0f us (%s, %d hits, %d voices)", slow[size_t(k)].us, slow[size_t(k)].tick ? "tick" : "no tick",
                    slow[size_t(k)].hits, slow[size_t(k)].voices);
    std::printf("\n");
    std::printf("%s, %s: %d fragments, voices now %d\n", pack->name.c_str(), setting, e.n_, e.activeVoices());
    std::printf("process: avg %.1f us per block (%.1f %%), slowest %.1f us (%.1f %%)\n", total * 1e6 / blocks,
                100.0 * total * 1e6 / blocks / blockUs, worst * 1e6, 100.0 * worst * 1e6 / blockUs);

    const int reps = 2000;
    const float dt = 1.0f / 120.0f;
    Engine c = e;  // parts that change state run on a copy
    const int n = e.n_;
    auto line = [&](const char* what, double us, double perSecond) {
        std::printf("  %-28s %8.1f us/call  x %6.0f/s = %5.2f %% of a core\n", what, us, perSecond, us * perSecond / 1e4);
    };
    line("controlTick (all)", timeUs(reps, [&] { c.controlTick(); }), 120);
    c = e;
    line("  stepMotion (settings)", timeUs(reps, [&] { c.stepMotion(dt); }), 120);
    line("moveParticles (all)", timeUs(reps, [&] { c.moveParticles(0, n); }), 120);
    line("updateLinks (n/4)", timeUs(reps, [&] { c.updateLinks(0, n / 4); }), 120);
    c = e;
    line("controlSlice (per chunk)", timeUs(reps, [&] { c.motionCursor_ = 0, c.linkCursor_ = 0, c.linkEnd_ = n / 4; c.controlSlice(); }), 1500);
    line("  decayMemory (n/30)", timeUs(reps, [&] { c.decayMemory(0, n / 30 + 1); }), 120);
    c = e;
    line("  updateAuto", timeUs(reps, [&] { c.updateAuto(dt); }), 120);
    Snapshot s;
    line("snapshot", timeUs(reps, [&] { e.snapshot(s); }), 375);
    c = e;
    line("chunkStart (w/o control)", timeUs(reps, [&] { c.ctlAcc_ = 0; c.chunkStart(); }), 1500);
    c = e;
    line("touchPoint (network)", timeUs(200, [&] { c.touchPoint(0.8f); }), 1);
    c = e;
    line("startVoice", timeUs(200, [&] { c.startVoice(int(rng.next() % unsigned(n)), 0.8f, 0, false); }), 1);
    {
        float buf[2][kChunk];
        Engine d = e;
        int on = 0;
        for (auto& v : d.voices_) on += v.on;
        double us = 0;
        if (on) {
            const double t0 = cpuNow();
            for (int r = 0; r < 200; ++r) {
                Engine w = e;
                for (auto& v : w.voices_)
                    if (v.on) w.renderVoice(v, buf[0], buf[1], kChunk);
            }
            us = (cpuNow() - t0) * 1e6 / 200;
            // minus the copy
            const double t1 = cpuNow();
            for (int r = 0; r < 200; ++r) {
                Engine w = e;
                (void)w;
            }
            us -= (cpuNow() - t1) * 1e6 / 200;
        }
        char what[64];
        std::snprintf(what, sizeof what, "render %d voices, 32 smp", on);
        line(what, us, 1500);
        // the same chunk again with its audio already in the cache: the difference is memory
        double warm = 0;
        for (int r = 0; r < 200; ++r) {
            Engine w = e;
            for (auto& v : w.voices_)
                if (v.on) w.renderVoice(v, buf[0], buf[1], kChunk);
            Engine w2 = e;
            const double t0 = cpuNow();
            for (auto& v : w2.voices_)
                if (v.on) w2.renderVoice(v, buf[0], buf[1], kChunk);
            warm += cpuNow() - t0;
        }
        line("  same, audio in cache", warm * 1e6 / 200, 1500);
    }
    return 0;
}
