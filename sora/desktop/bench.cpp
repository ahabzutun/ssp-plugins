// CPU bench for Sora's Spectral: runs the engine block by block like the SSP host (128 samples at
// 48 kHz, 256 at 96 kHz) and measures each block's thread CPU time (never wall time: on the SSP the
// shell shares a core with SYNTHOR). Prints the share of one core: average, 99.9th percentile and
// the worst block, for every size / overlap and four cases: all four channels live, two frozen,
// all frozen, all morphing (layers A and B captured from noise - the most partials - and the
// morph sweeping between them all the time).
//
//   sora-bench [seconds per case = 4] [48000 | 96000 | both = both] [size = all]
//
// Mac numbers say nothing about the SSP: cross-build (see desktop/CMakeLists.txt) and run it there.
#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "sora/Spectral.h"

namespace {

double threadSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}

struct Result {
    double avg, p999, worst;
};

Result bench(float sr, int block, int size, int overlap, int frozenChannels, bool morphing, double seconds) {
    sora::Spectral s;
    s.prepare(sr, { size, overlap });
    s.setFade(0.05f);
    s.setDrift(std::getenv("SORA_BENCH_DRIFT") ? float(std::atof(std::getenv("SORA_BENCH_DRIFT"))) : 0.2f);
    s.setFreezeCaptures(!morphing);
    s.setMorphGlide(0.0f);
    s.setFront(0.3f);
    s.setFlow(1.0f);
    if (const char* act = std::getenv("SORA_BENCH_ACTIVE"))  // channels patched (default 4)
        for (int c = std::atoi(act); c < 4; ++c) s.setActive(c, false);
    if (std::getenv("SORA_BENCH_ROOM")) {  // Room on: spread 0.8, rotating
        s.setRoom(true);
        s.setSpread(0.8f);
        s.setRotate(0.4f);
    }
    if (std::getenv("SORA_BENCH_SHAPE")) {  // all shapers on: tilt, thin, blur (live), shift (frozen)
        s.setTilt(0.3f);
        s.setThin(0.3f);
        s.setBlur(0.3f);
        s.setShift(3.0f);
    }
    std::vector<float> buf[4];
    for (auto& b : buf) b.assign(size_t(block), 0.0f);
    uint32_t seed = 1u;
    const int warm = int(2.0 * sr / block), blocks = int(seconds * sr / block);
    std::vector<double> times;
    times.reserve(size_t(blocks));
    for (int b = 0; b < warm + blocks; ++b) {
        for (auto& v : buf)
            for (auto& x : v) {
                seed = seed * 1664525u + 1013904223u;
                x = 0.3f * (float(seed >> 8) / 8388608.0f - 1.0f);
            }
        if (morphing) {
            if (b == warm / 4)
                for (int c = 0; c < 4; ++c) s.requestCapture(c, 0);
            if (b == warm / 2)
                for (int c = 0; c < 4; ++c) s.requestCapture(c, 1);
            const double t = double(b) * block / sr;
            s.setMorph(float(0.5 + 0.5 * std::sin(2.0 * 3.14159265358979 * 0.25 * t)));
        }
        for (int c = 0; c < 4; ++c) s.setFreeze(c, (morphing || c < frozenChannels) && b > warm * 3 / 4);
        float* io[4] = { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
        const double t0 = threadSeconds();
        s.process(io, block);
        const double t1 = threadSeconds();
        if (b >= warm) times.push_back(t1 - t0);
    }
    const double blockSec = double(block) / sr;
    if (std::getenv("SORA_BENCH_TOP")) {  // where the worst blocks are
        std::vector<std::pair<double, size_t>> top;
        for (size_t i = 0; i < times.size(); ++i) top.push_back({ times[i], i });
        std::sort(top.rbegin(), top.rend());
        std::printf("\n   worst blocks:");
        for (size_t i = 0; i < 6 && i < top.size(); ++i)
            std::printf(" #%zu (%.2f s) %.2f%%", top[i].second, double(top[i].second) * blockSec, 100.0 * top[i].first / blockSec);
        std::printf("\n");
    }
    double sum = 0.0;
    for (double t : times) sum += t;
    std::vector<double> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    const size_t i999 = std::min(sorted.size() - 1, size_t(double(sorted.size()) * 0.999));
    return { 100.0 * sum / double(times.size()) / blockSec, 100.0 * sorted[i999] / blockSec,
             100.0 * sorted.back() / blockSec };
}

}  // namespace

int main(int argc, char** argv) {
    const double seconds = argc > 1 ? std::atof(argv[1]) : 4.0;
    const std::string rates = argc > 2 ? argv[2] : "both";
    const int onlySize = argc > 3 ? std::atoi(argv[3]) : 0;
    std::vector<std::pair<float, int>> setups;
    if (rates == "both" || rates == "48000") setups.push_back({ 48000.0f, 128 });
    if (rates == "both" || rates == "96000") setups.push_back({ 96000.0f, 256 });
    const int sizes[] = { 2048, 4096, 8192, 16384 };
    const int overlaps[] = { 4, 8, 16 };

    std::printf("share of one core per 2.67 ms block: avg / 99.9%% / worst\n");
    std::printf("%-6s %-6s %-3s | %-24s | %-24s | %-24s | %-24s\n", "rate", "size", "ov", "4 live", "2 frozen",
                "4 frozen", "4 morphing");
    for (const auto& su : setups)
        for (int n : sizes) {
            if (onlySize && n != onlySize) continue;
            for (int o : overlaps) {
                std::printf("%-6d %-6d %-3d", int(su.first), n, o);
                for (int f : { 0, 2, 4, 5 }) {
                    const Result r = bench(su.first, su.second, n, o, f == 5 ? 4 : f, f == 5, seconds);
                    std::printf(" | %6.2f %6.2f %8.2f %%", r.avg, r.p999, r.worst);
                }
                std::printf("\n");
                std::fflush(stdout);
            }
        }
    return 0;
}
