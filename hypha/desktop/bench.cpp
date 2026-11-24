// schwarm-bench: how much CPU the engine needs, in a busy and a worst-case setting.
//   schwarm-bench <pack-folder> [seconds=20]
// Renders in 128-sample blocks (the SSP's block size) and reports, per setting:
// load = render time / audio time (100 % = one full core), the slowest block, and voices.
#include <algorithm>
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "schwarm/Engine.h"

using namespace schwarm;
// this thread's CPU time: other programs on the same core don't count
double cpuNow() {
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

namespace {

struct Setting {
    const char* name;
    float stretch, borrow, spread, rest, grainMs;
    bool autoOn;
    float touchesPerSecond;
};

void run(const Pack& pack, const Setting& s, float seconds) {
    const int sr = 48000, block = 128;
    Engine e;
    e.prepare(float(sr));
    e.setPack(&pack);
    e.params.stretch = s.stretch;
    e.params.borrow = s.borrow;
    e.params.spread = s.spread;
    e.params.rest = s.rest;
    e.params.grainMs = s.grainMs;
    e.params.autoOn = s.autoOn;
    e.params.motion = 0.6f;
    e.params.swell = 0.5f;

    std::vector<float> L(block), R(block);
    const int blocks = int(seconds * sr / block);
    const int stepEvery = sr / 8 / block;  // 120 bpm 16ths, roughly
    const int touchEvery = s.touchesPerSecond > 0 ? std::max(1, int(sr / s.touchesPerSecond / block)) : 0;
    double total = 0, worst = 0;
    long voiceSum = 0;
    int voiceMax = 0;
    kette::Rng rng;
    rng.seed(7);
    for (int b = 0; b < blocks; ++b) {
        if (b % stepEvery == 0) e.clockStep();
        if (touchEvery && b % touchEvery == 0) e.touch(rng.uniform(), rng.uniform(), 0.9f);
        const double t0 = cpuNow();
        e.process(L.data(), R.data(), block);
        const double dt = cpuNow() - t0;
        e.clearHits();
        total += dt;
        worst = std::max(worst, dt);
        const int v = e.activeVoices();
        voiceSum += v;
        voiceMax = std::max(voiceMax, v);
    }
    const double audio = double(blocks) * block / sr;
    std::printf("%-10s load %5.1f %%   slowest block %5.1f %% of its time   voices avg %4.1f max %2d\n", s.name,
                100.0 * total / audio, 100.0 * worst / (double(block) / sr), double(voiceSum) / blocks, voiceMax);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: schwarm-bench <pack-folder> [seconds]\n");
        return 1;
    }
    std::string err;
    auto pack = loadPack(argv[1], err);
    if (!pack) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    const float seconds = argc > 2 ? float(std::atof(argv[2])) : 20.0f;
    std::printf("%s: %d fragments\n", pack->name.c_str(), int(pack->fragments.size()));
    const Setting settings[] = {
        { "default", 0.0f, 0.3f, 0.8f, 0.15f, 60.0f, false, 4.0f },
        { "auto", 0.3f, 0.3f, 0.8f, 0.15f, 60.0f, true, 0.0f },
        { "stretched", 1.0f, 0.6f, 1.0f, 0.15f, 60.0f, false, 6.0f },
        { "worst", 1.0f, 1.0f, 1.5f, 0.02f, 20.0f, false, 20.0f },
    };
    for (const auto& s : settings) run(*pack, s, seconds);
    return 0;
}
