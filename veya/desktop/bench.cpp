// CPU bench for Veya's engine: runs it block by block like the SSP host (128 samples at 48 kHz,
// 256 at 96 kHz) and measures each block's thread CPU time (never wall time: on the SSP the shell
// shares a core with SYNTHOR). Prints the share of one core: average, 99.9th percentile and the
// worst block, for 1, 2 and 4 lanes at each speed. The signal is drum-like (noise bursts over
// decaying tones), with attraction at 100 % so every peak is worked on.
//
//   veya-bench [seconds per case = 4] [48000 | 96000 = 48000]
//   veya-bench switch [seconds = 8]       (speed switches while running)
//   veya-bench spread [seconds = 8]       (spread of block times, and what the slow ones carry)
//   veya-bench warp [seconds = 6]         (what the warp costs; building its table)
//   veya-bench shape [seconds = 6]        (what Purity, Time, Energy cost)
//
// Mac numbers say nothing about the SSP: cross-build (see desktop/CMakeLists.txt) and run it there.
#include <time.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "veya/Engine.h"

namespace {

double threadSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}

std::vector<float> drums(float sr, double seconds, unsigned seed) {
    std::vector<float> x(size_t(sr * seconds));
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0.0f, 1.0f);
    const int step = int(sr * 0.125f);  // 16ths at 120 bpm
    for (size_t i = 0; i < x.size(); ++i) {
        const int hit = int(i) / step, t = int(i) % step;
        const float e = std::exp(-float(t) / (sr * (hit % 4 == 0 ? 0.25f : 0.05f)));
        const float f = hit % 3 == 0 ? 82.0f : hit % 3 == 1 ? 196.0f : 311.0f;
        x[i] = 0.4f * e * std::sin(2.0f * float(M_PI) * f * float(t) / sr) + 0.15f * e * g(rng) + 0.002f * g(rng);
    }
    return x;
}

}  // namespace

// Speed switches while running: Normal -> Wide -> Tight -> Normal every 100 blocks, two lanes,
// focus 50 %. Prints the worst block around a switch and elsewhere.
int switching(float sr, double seconds) {
    const int block = 128;
    const double blockSec = double(block) / sr;
    veya::Engine e;
    e.prepare(sr);
    veya::Settings s;
    s.scale = 4;
    s.root = 9;
    s.attraction = 2.0f;
    s.focus = 0.5f;
    e.set(s);
    std::vector<std::vector<float>> src;
    for (int l = 0; l < veya::kLanes; ++l) src.push_back(drums(sr, seconds, unsigned(11 + l)));
    std::vector<std::vector<float>> buf(veya::kLanes, std::vector<float>(block));
    float* io[veya::kLanes];
    bool active[veya::kLanes] = { true, true, false, false };
    for (int l = 0; l < veya::kLanes; ++l) io[l] = buf[size_t(l)].data();
    double worstSwitch = 0, worstOther = 0;
    const veya::Speed order[] = { veya::kWide, veya::kTight, veya::kNormal };
    const size_t n = src[0].size() / size_t(block);
    for (size_t b = 0; b < n; ++b) {
        for (int l = 0; l < veya::kLanes; ++l)
            std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
        const bool sw = b % 100 == 50;
        if (sw) {
            s.speed = order[(b / 100) % 3];
        }
        const double t0 = threadSeconds();
        e.set(s);
        e.process(io, active, block);
        const double t = threadSeconds() - t0;
        if (sw)
            worstSwitch = std::max(worstSwitch, t);
        else
            worstOther = std::max(worstOther, t);
    }
    std::printf("speed switches, 2 lanes, focus 50 %%: worst block with a switch %.1f %%, worst other block %.1f %%\n",
                100.0 * worstSwitch / blockSec, 100.0 * worstOther / blockSec);
    return 0;
}

// Where the worst blocks come from: 2 lanes at Tight (exactly two frames per lane in every block),
// attraction 200 %, focus 50 %, ring 2 s. Times every block and prints the spread, and what the
// slowest 1 % of blocks had in them (peaks, sounding Focus notes) against the rest.
int spreadOfBlocks(float sr, double seconds) {
    const int block = 128;
    const double blockSec = double(block) / sr;
    veya::Engine e;
    e.prepare(sr);
    veya::Settings s;
    s.scale = 4;
    s.root = 9;
    s.attraction = 2.0f;
    s.focus = 0.5f;
    s.ring = 2.0f;
    s.speed = veya::kTight;
    e.set(s);
    std::vector<std::vector<float>> src;
    for (int l = 0; l < veya::kLanes; ++l) src.push_back(drums(sr, seconds, unsigned(11 + l)));
    std::vector<std::vector<float>> buf(veya::kLanes, std::vector<float>(block));
    float* io[veya::kLanes];
    bool active[veya::kLanes] = { true, true, false, false };
    for (int l = 0; l < veya::kLanes; ++l) io[l] = buf[size_t(l)].data();
    struct B { double t; int peaks, notes; };
    std::vector<B> bs;
    const size_t n = src[0].size() / size_t(block);
    for (size_t b = 0; b < n; ++b) {
        for (int l = 0; l < veya::kLanes; ++l)
            std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
        const double t0 = threadSeconds();
        e.process(io, active, block);
        const double t = threadSeconds() - t0;
        if (b > 200) bs.push_back({ 100.0 * t / blockSec, e.lane(0).peaks() + e.lane(1).peaks(), e.lane(0).notesSounding() + e.lane(1).notesSounding() });
    }
    std::vector<B> sorted = bs;
    std::sort(sorted.begin(), sorted.end(), [](const B& a, const B& b) { return a.t < b.t; });
    auto pct = [&](double p) { return sorted[size_t(p * double(sorted.size() - 1))].t; };
    std::printf("2 lanes, tight, attraction 200 %%, focus 50 %%, ring 2 s: block %% of a core\n");
    std::printf("  min %.1f  p10 %.1f  p50 %.1f  p90 %.1f  p99 %.1f  p99.9 %.1f  max %.1f\n", pct(0), pct(0.1), pct(0.5), pct(0.9), pct(0.99), pct(0.999), sorted.back().t);
    const size_t top = sorted.size() / 100;
    double pk[2] = {}, nt[2] = {};
    for (size_t i = 0; i < sorted.size(); ++i) {
        const int g = i >= sorted.size() - top ? 1 : 0;
        pk[g] += sorted[i].peaks;
        nt[g] += sorted[i].notes;
    }
    std::printf("  slowest 1 %%: %.0f peaks, %.0f notes sounding;  the rest: %.0f peaks, %.0f notes\n",
                pk[1] / double(top), nt[1] / double(top), pk[0] / double(sorted.size() - top), nt[0] / double(sorted.size() - top));
    return 0;
}

// The warp's cost: 2 lanes at Normal, attraction 100 %, focus 50 %, with no warp / a Shift / a
// curve with Size bumps; and how long building the warp table takes (it runs in the audio thread
// whenever a curve setting moves).
int warpCost(float sr, double seconds) {
    const int block = 128;
    const double blockSec = double(block) / sr;
    veya::WarpSettings none, shift, curve;
    shift.shift = 7.0f;
    curve.count = 4;
    curve.points[0] = { 100.0f, 150.0f, 0.5f };
    curve.points[1] = { 500.0f, 400.0f, -0.6f };
    curve.points[2] = { 2000.0f, 3000.0f, 0.3f };
    curve.points[3] = { 6000.0f, 5000.0f, -1.0f };
    curve.bend = 0.3f;
    const veya::WarpSettings* cases[] = { &none, &shift, &curve };
    const char* names[] = { "no warp", "shift +7 st", "4 points, sizes, bend" };
    for (int c = 0; c < 3; ++c) {
        veya::Engine e;
        e.prepare(sr);
        veya::Settings s;
        s.scale = 4;
        s.root = 9;
        s.attraction = 1.0f;
        s.focus = 0.5f;
        s.warp = *cases[c];
        e.set(s);
        std::vector<std::vector<float>> src;
        for (int l = 0; l < veya::kLanes; ++l) src.push_back(drums(sr, seconds, unsigned(11 + l)));
        std::vector<std::vector<float>> buf(veya::kLanes, std::vector<float>(block));
        float* io[veya::kLanes];
        bool active[veya::kLanes] = { true, true, false, false };
        for (int l = 0; l < veya::kLanes; ++l) io[l] = buf[size_t(l)].data();
        double total = 0, worst = 0;
        const size_t n = src[0].size() / size_t(block);
        for (size_t b = 0; b < n; ++b) {
            for (int l = 0; l < veya::kLanes; ++l)
                std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
            const double t0 = threadSeconds();
            e.process(io, active, block);
            const double t = threadSeconds() - t0;
            total += t;
            if (b > 50) worst = std::max(worst, t);  // after the first blocks (memory warming up)
        }
        std::printf("%-24s 2 lanes: avg %.1f %%, worst block %.1f %%\n", names[c], 100.0 * total / (double(n) * blockSec),
                    100.0 * worst / blockSec);
    }
    veya::WarpTable table;
    table.prepare(sr / float(veya::kN), veya::kBins);
    veya::WarpSettings plain = curve;  // the same curve without Size bumps
    for (int i = 0; i < plain.count; ++i) plain.points[i].size = 0.0f;
    for (auto* w : { &plain, &curve }) {
        const double t0 = threadSeconds();
        for (int r = 0; r < 200; ++r) {
            w->shift = float(r % 7);  // a different table each time
            table.build(*w);
        }
        const double us = 1e6 * (threadSeconds() - t0) / 200.0;
        std::printf("building the warp table (4 points, %s): %.0f us = %.1f %% of one block\n",
                    w == &plain ? "no sizes" : "with sizes", us, 100.0 * us * 1e-6 / blockSec);
    }
    return 0;
}

// What shaping costs: 2 lanes at Normal, attraction 100 %, focus 50 %, each control alone and all.
int shapeCost(float sr, double seconds) {
    const int block = 128;
    const double blockSec = double(block) / sr;
    struct Case { const char* name; float purity, time, energy; };
    const Case cases[] = { { "no shaping", 0, 0, 0 },       { "purity +50 %", 0.5f, 0, 0 },
                           { "time +50 %", 0, 0.5f, 0 },     { "time -50 %", 0, -0.5f, 0 },
                           { "energy +50 %", 0, 0, 0.5f },   { "all three", 0.5f, 0.5f, 0.5f } };
    for (const auto& c : cases) {
        veya::Engine e;
        e.prepare(sr);
        veya::Settings s;
        s.scale = 4;
        s.root = 9;
        s.attraction = 1.0f;
        s.focus = 0.5f;
        s.purity = c.purity;
        s.time = c.time;
        s.energy = c.energy;
        e.set(s);
        std::vector<std::vector<float>> src;
        for (int l = 0; l < veya::kLanes; ++l) src.push_back(drums(sr, seconds, unsigned(11 + l)));
        std::vector<std::vector<float>> buf(veya::kLanes, std::vector<float>(block));
        float* io[veya::kLanes];
        bool active[veya::kLanes] = { true, true, false, false };
        for (int l = 0; l < veya::kLanes; ++l) io[l] = buf[size_t(l)].data();
        double total = 0;
        const size_t n = src[0].size() / size_t(block);
        for (size_t b = 0; b < n; ++b) {
            for (int l = 0; l < veya::kLanes; ++l)
                std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
            const double t0 = threadSeconds();
            e.process(io, active, block);
            total += threadSeconds() - t0;
        }
        std::printf("%-14s 2 lanes: avg %.1f %%\n", c.name, 100.0 * total / (double(n) * blockSec));
    }
    return 0;
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "shape") return shapeCost(48000.0f, argc > 2 ? std::atof(argv[2]) : 6.0);
    if (argc > 1 && std::string(argv[1]) == "warp") return warpCost(48000.0f, argc > 2 ? std::atof(argv[2]) : 6.0);
    if (argc > 1 && std::string(argv[1]) == "spread") return spreadOfBlocks(48000.0f, argc > 2 ? std::atof(argv[2]) : 8.0);
    if (argc > 1 && std::string(argv[1]) == "switch") return switching(48000.0f, argc > 2 ? std::atof(argv[2]) : 8.0);
    const double seconds = argc > 1 ? std::atof(argv[1]) : 4.0;
    const float sr = argc > 2 ? float(std::atof(argv[2])) : 48000.0f;
    const int block = sr > 60000 ? 256 : 128;
    const double blockSec = double(block) / sr;
    std::printf("veya-bench: %.0f Hz, blocks of %d, %.0f s per case; %% of one core\n", double(sr), block, seconds);
    std::printf("%-8s %5s %8s %8s %8s\n", "speed", "lanes", "avg", "p99.9", "worst");
    const char* names[] = { "tight", "normal", "wide" };
    for (int sp = 0; sp < 3; ++sp) {
        for (int lanes : { 1, 2, 4 }) {
            veya::Engine e;
            e.prepare(sr);
            veya::Settings s;
            s.speed = veya::Speed(sp);
            s.scale = 4;
            s.root = 9;
            e.set(s);
            std::vector<std::vector<float>> src;
            for (int l = 0; l < veya::kLanes; ++l) src.push_back(drums(sr, seconds, unsigned(11 + l)));
            std::vector<std::vector<float>> buf(veya::kLanes, std::vector<float>(size_t(block)));
            float* io[veya::kLanes];
            bool active[veya::kLanes];
            for (int l = 0; l < veya::kLanes; ++l) {
                io[l] = buf[size_t(l)].data();
                active[l] = l < lanes;
            }
            std::vector<double> t;
            const size_t n = src[0].size() / size_t(block);
            for (size_t b = 0; b < n; ++b) {
                for (int l = 0; l < veya::kLanes; ++l)
                    std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
                const double t0 = threadSeconds();
                e.process(io, active, block);
                t.push_back(threadSeconds() - t0);
            }
            double sum = 0;
            for (double v : t) sum += v;
            std::vector<double> sorted = t;
            std::sort(sorted.begin(), sorted.end());
            const double p999 = sorted[std::min(sorted.size() - 1, size_t(double(sorted.size()) * 0.999))];
            std::printf("%-8s %5d %7.2f%% %7.2f%% %7.2f%%\n", names[sp], lanes, 100.0 * sum / double(t.size()) / blockSec,
                        100.0 * p999 / blockSec, 100.0 * sorted.back() / blockSec);
        }
    }
    return 0;
}
