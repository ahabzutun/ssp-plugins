// schwarm-equiv: renders fixed scenes to raw float files, to compare two builds of the engine bit
// for bit (performance work: old and new must give the same output).
//   schwarm-equiv <pack-folder> <out-prefix> [seconds=40]
// Writes <out-prefix>-<scene>.f32 (interleaved L R) and prints each scene's hit count.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "schwarm/Engine.h"

using namespace schwarm;

namespace {

struct Scene {
    const char* name;
    void (*setup)(Params&);
    float touches;   // per second (touch near random spots)
    float points;    // per second (touchPoint)
    bool clock;      // 16ths at 120 bpm
    int patternEvery;  // seconds; 0 = fixed
};

void run(const Pack& pack, const Scene& sc, float seconds, const std::string& prefix) {
    const int sr = 48000, block = 128;
    Engine e;
    e.prepare(float(sr));
    e.setPack(&pack);
    sc.setup(e.params);
    std::vector<float> L(block), R(block), out;
    out.reserve(size_t(seconds * sr * 2));
    kette::Rng rng;
    rng.seed(11);
    const int blocks = int(seconds * sr / block);
    const int touchEvery = sc.touches > 0 ? std::max(1, int(sr / sc.touches / block)) : 0;
    const int pointEvery = sc.points > 0 ? std::max(1, int(sr / sc.points / block)) : 0;
    for (int b = 0; b < blocks; ++b) {
        if (sc.clock && b % (sr / 8 / block) == 0) e.clockStep();
        if (touchEvery && b % touchEvery == 0) e.touch(rng.uniform(), rng.uniform(), 0.5f + 0.5f * rng.uniform(), float(int(rng.next() % 13) - 6));
        if (pointEvery && b % pointEvery == 0) {
            e.params.attrX = rng.uniform();
            e.params.attrY = rng.uniform();
            e.touchPoint(0.9f);
        }
        if (sc.patternEvery && b % (sc.patternEvery * sr / block) == 0) e.params.pattern = int(rng.next() % kPatterns);
        if (b == blocks * 3 / 4) e.stop();
        e.process(L.data(), R.data(), block);
        e.clearHits();
        for (int s = 0; s < block; ++s) {
            out.push_back(L[size_t(s)]);
            out.push_back(R[size_t(s)]);
        }
    }
    const std::string path = prefix + "-" + sc.name + ".f32";
    if (FILE* f = std::fopen(path.c_str(), "wb")) {
        std::fwrite(out.data(), sizeof(float), out.size(), f);
        std::fclose(f);
    }
    std::printf("%-10s hits %llu  voices at end %d\n", sc.name, (unsigned long long)e.totalHits(), e.activeVoices());
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: schwarm-equiv <pack-folder> <out-prefix> [seconds]\n");
        return 1;
    }
    std::string err;
    auto pack = loadPack(argv[1], err);
    if (!pack) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    const float seconds = argc > 3 ? float(std::atof(argv[3])) : 40.0f;
    const Scene scenes[] = {
        { "default", [](Params&) {}, 4, 0, false, 0 },
        { "stretched", [](Params& p) { p.stretch = 1, p.borrow = 0.6f, p.spread = 1; }, 6, 0, false, 0 },
        { "worst", [](Params& p) { p.stretch = 1, p.borrow = 1, p.spread = 1.5f, p.rest = 0.02f, p.grainMs = 20; }, 20, 0, false, 0 },
        { "chop", [](Params& p) { p.chopMs = 150, p.pitch = -7, p.borrow = 0.8f, p.mode = M_RING, p.stretch = 0.4f; }, 0, 5, false, 0 },
        { "high", [](Params& p) { p.pitch = 19, p.stretch = 0.7f, p.borrow = 0.9f, p.mode = M_PATH, p.grainSpread = 1; }, 2, 4, false, 0 },
        { "auto", [](Params& p) { p.autoOn = true, p.stretch = 0.5f, p.borrow = 0.5f, p.explore = 0.9f; }, 0, 0, true, 0 },
        { "patterns", [](Params& p) { p.motion = 1, p.depth = 1, p.pull = 0.8f, p.borrow = 0.7f, p.mode = M_POINT; }, 3, 3, false, 4 },
    };
    for (const auto& s : scenes) run(*pack, s, seconds, argv[2]);
    return 0;
}
