// trip-bench: how much of one core the engine needs, measured as thread CPU time (not wall time:
// on the SSP the shell shares a core with the host). Run it on the module:
//   cmake -S desktop -B build-arm -DCMAKE_TOOLCHAIN_FILE=toolchain/xcSSP-appleclang.cmake
//   cmake --build build-arm --target trip-bench && scp -O build-arm/trip-bench root@ssp-wifi:/tmp/
//   ssh root@ssp-wifi /tmp/trip-bench
// Loops come from memory (synthetic), so this measures the audio thread only; the card has its
// own number in /tmp/trip-state.txt.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <memory>
#include <vector>

#include "trip/Engine.h"

static double threadSeconds() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

static trip::Audio noise(double seconds, uint32_t seed) {
    trip::Audio a;
    a.stereo = true;
    kette::Rng r;
    r.seed(seed);
    const size_t n = size_t(seconds * 48000);
    a.l.resize(n);
    a.r.resize(n);
    for (size_t i = 0; i < n; ++i) {
        a.l[i] = 0.2f * (r.uniform() * 2.0f - 1.0f);
        a.r[i] = 0.2f * (r.uniform() * 2.0f - 1.0f);
    }
    return a;
}

struct Case {
    const char* name;
    float spread, rear, wander, speed;
    bool filter;
    bool degrade = false;
};

int main() {
    const Case cases[] = {
        { "4 slots heard (spread 0), rear 0.3, filter", 0.0f, 0.3f, 0.0f, 1.0f, true },
        { "all 16 heard (spread 1), rear 0.3, filter", 1.0f, 0.3f, 0.0f, 1.0f, true },
        { "all 16, rear 1, wander 1, speed 2, filter", 1.0f, 1.0f, 1.0f, 2.0f, true },
        { "4 slots + degrade (codec .7, loss .8, 12k)", 0.0f, 0.3f, 0.0f, 1.0f, true, true },
    };
    const int block = 128, seconds = 10;
    std::printf("16 loops, %d s each case, 128-sample blocks at 48 kHz\n", seconds);
    for (const auto& c : cases) {
        trip::Engine e;
        e.prepare(48000.0f);
        for (int k = 0; k < trip::kSlots; ++k)
            e.offer(k, new trip::SlotStream(std::make_unique<trip::MemoryLoopSource>(noise(8.0, uint32_t(k + 1))),
                                            int64_t(k) * 7000));
        trip::Settings s;
        s.x = 0.4f;
        s.y = 0.6f;
        s.spread = c.spread;
        s.rear = c.rear;
        s.wander = c.wander;
        s.speed = c.speed;
        s.filterOn = c.filter;
        s.cutoff = 0.6f;
        s.res = 0.4f;
        s.rotate = 0.05f;
        s.degrade.on = c.degrade;
        s.degrade.codec = 0.7f;
        s.degrade.loss = 0.8f;
        s.degrade.rate = 3;
        e.set(s);
        std::vector<float> o[4];
        for (auto& v : o) v.assign(block, 0.0f);
        float* p[4] = { o[0].data(), o[1].data(), o[2].data(), o[3].data() };
        // warm up past the 2 s slot fade-in, filling the rings as the worker would
        for (int i = 0; i < 3 * 48000 / block; ++i) {
            e.render(p, block);
            e.service();
            e.collect();
        }
        double audio = 0.0;
        std::vector<double> all;
        double pos[4] = {}, posMax[4] = {};
        int posN[4] = {};
        for (int i = 0; i < seconds * 48000 / block; ++i) {
            const double t0 = threadSeconds();
            e.render(p, block);
            const double dt = threadSeconds() - t0;
            audio += dt;
            all.push_back(dt);
            pos[i % 4] += dt;  // Degrade's hop is 512 samples: 4 blocks
            posMax[i % 4] = std::max(posMax[i % 4], dt);
            ++posN[i % 4];
            e.service();  // not timed: the worker thread's job
            e.collect();
        }
        std::printf("  %-46s %5.1f %% of a core  (underruns %u)\n", c.name, 100.0 * audio / seconds, e.underruns());
        // the slowest blocks are what the meter's peak shows
        std::sort(all.begin(), all.end());
        const double bs = double(block) / 48000.0;
        auto pc = [&](double q) { return 100.0 * all[size_t(q * double(all.size() - 1))] / bs; };
        std::printf("      blocks: median %.0f %%  p90 %.0f %%  p99 %.0f %%  max %.0f %%   by position in 4 (avg / worst):",
                    pc(0.5), pc(0.9), pc(0.99), pc(1.0));
        for (int k = 0; k < 4; ++k) std::printf(" %.0f/%.0f", 100.0 * pos[k] / posN[k] / bs, 100.0 * posMax[k] / bs);
        std::printf("\n");
    }
    return 0;
}
