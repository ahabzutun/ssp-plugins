// Where a frame's time goes (build with VEYA_PROFILE; see desktop/CMakeLists.txt).
//   veya-prof [seconds = 4] [z | - : flush denormals to zero (ARM)] [overlap 4 | 2] [peak floor dB = 70]
//     one lane at Normal on drum-like material with attraction 100 %, microseconds per frame by part
//   veya-prof x [seconds = 6] [name=value ...]  (att focus ring edge glide purity time energy warp speed lanes)
//     the engine at its extremes: 4 lanes, Tight, attraction 200 %, Focus 100 %, Ring 4 s, Edge,
//     a 4-point warp, glide, Purity / Time / Energy; per frame by part, and the engine's time per
//     128-sample block (average, and the slowest blocks: what the SSP's peak meter shows)
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <random>
#include <string>
#include <vector>

#include "veya/Engine.h"
#include "sora/Fft.h"
#include <time.h>
extern "C" int pffft_simd_size(void);

namespace veya {
extern double gProf[8];
}

namespace {

const char* kNames[] = { "window + FFT", "per bin", "peak search", "peak loop", "shaping + view", "inverse + OLA", "notes" };

double now() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}

std::vector<float> material(float sr, double seconds, unsigned seed) {
    std::vector<float> x(size_t(sr * seconds));
    std::mt19937 rng(seed);
    std::normal_distribution<float> g(0.0f, 1.0f);
    const int step = int(sr * 0.125f);
    for (size_t i = 0; i < x.size(); ++i) {
        const int hit = int(i) / step, t = int(i) % step;
        const float e = std::exp(-float(t) / (sr * (hit % 4 == 0 ? 0.25f : 0.05f)));
        const float f = hit % 3 == 0 ? 82.0f : hit % 3 == 1 ? 196.0f : 311.0f;
        x[i] = 0.4f * e * std::sin(2.0f * float(M_PI) * f * float(t) / sr) + 0.15f * e * g(rng) + 0.002f * g(rng);
    }
    return x;
}

void printParts(double frames, double peaks) {
    double total = 0;
    for (int i = 0; i < 7; ++i) total += veya::gProf[i];
    std::printf("%.0f frames, %.0f peaks per frame\n", frames, peaks / frames);
    for (int i = 0; i < 7; ++i)
        std::printf("%-16s %7.1f us  %4.0f %%\n", kNames[i], 1e6 * veya::gProf[i] / frames, 100.0 * veya::gProf[i] / total);
    std::printf("%-16s %7.1f us\n", "frame", 1e6 * total / frames);
}

int extreme(double seconds, int argc, char** argv) {
    const float sr = 48000.0f;
    const int block = 128;
    veya::Engine e;
    e.prepare(sr);
    veya::Settings s;
    s.speed = veya::kTight;
    s.scale = 4;
    s.root = 9;
    s.attraction = 2.0f;
    s.focus = 1.0f;
    s.ring = 4.0f;
    s.edge = 0.6f;
    s.glide = 0.05f;
    s.purity = 0.5f;
    s.time = 0.5f;
    s.energy = 0.5f;
    s.warp.count = 4;
    s.warp.points[0] = { 100.0f, 150.0f, 0.5f };
    s.warp.points[1] = { 500.0f, 400.0f, -0.6f };
    s.warp.points[2] = { 2000.0f, 3000.0f, 0.3f };
    s.warp.points[3] = { 6000.0f, 5000.0f, -1.0f };
    s.warp.bend = 0.3f;
    int lanes = 4;
    for (int a = 0; a < argc; ++a) {
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) continue;
        const std::string k(argv[a], size_t(eq - argv[a]));
        const float v = float(std::atof(eq + 1));
        if (k == "att") s.attraction = v;
        else if (k == "focus") s.focus = v;
        else if (k == "ring") s.ring = v;
        else if (k == "edge") s.edge = v;
        else if (k == "glide") s.glide = v;
        else if (k == "purity") s.purity = v;
        else if (k == "time") s.time = v;
        else if (k == "energy") s.energy = v;
        else if (k == "warp") s.warp.count = v > 0.0f ? 4 : 0, s.warp.bend = v > 0.0f ? 0.3f : 0.0f;
        else if (k == "speed") s.speed = veya::Speed(int(v));
        else if (k == "lanes") lanes = int(v);
    }
    e.set(s);
    std::vector<std::vector<float>> src, buf(veya::kLanes, std::vector<float>(block));
    for (int l = 0; l < veya::kLanes; ++l) src.push_back(material(sr, seconds, unsigned(11 + l)));
    float* io[veya::kLanes];
    bool active[veya::kLanes];
    for (int l = 0; l < veya::kLanes; ++l) active[l] = l < lanes;
    for (int l = 0; l < veya::kLanes; ++l) io[l] = buf[size_t(l)].data();
    std::memset(veya::gProf, 0, sizeof veya::gProf);
    const size_t n = src[0].size() / size_t(block);
    std::vector<double> t(n);
    double peaks = 0;
    uint32_t seen = 0;
    for (size_t b = 0; b < n; ++b) {
        for (int l = 0; l < veya::kLanes; ++l)
            std::copy_n(src[size_t(l)].data() + b * size_t(block), block, buf[size_t(l)].data());
        const double t0 = now();
        e.process(io, active, block);
        t[b] = now() - t0;
        if (e.lane(0).frames() != seen) {
            seen = e.lane(0).frames();
            peaks += e.lane(0).peaks();
        }
    }
    const double frames = veya::gProf[7];
    std::printf("%d lanes, speed %d (timers add some cost)\n", lanes, int(s.speed));
    printParts(frames, peaks * frames / std::max(1.0, double(seen)));
    double sum = 0;
    for (double v : t) sum += v;
    const double blockSec = double(block) / sr;
    std::vector<double> sorted(t.begin() + ptrdiff_t(n / 10), t.end());  // past the start
    std::sort(sorted.begin(), sorted.end());
    const double frameSum = [] { double a = 0; for (int i = 0; i < 7; ++i) a += veya::gProf[i]; return a; }();
    std::printf("engine per block: avg %.1f %%, 99 %% %.1f %%, max %.1f %%; outside the frames %.1f %%\n",
                100.0 * sum / (double(n) * blockSec), 100.0 * sorted[sorted.size() * 99 / 100] / blockSec,
                100.0 * sorted.back() / blockSec, 100.0 * (sum - frameSum) / (double(n) * blockSec));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && argv[1][0] == 'x') return extreme(argc > 2 ? std::atof(argv[2]) : 6.0, argc - 3, argv + 3);
    const double seconds = argc > 1 ? std::atof(argv[1]) : 4.0;
#if defined(__arm__)
    if (argc > 2 && argv[2][0] == 'z') {  // flush denormals to zero (FPSCR.FZ), as an audio host may
        unsigned r;
        asm volatile("vmrs %0, fpscr" : "=r"(r));
        r |= 1u << 24;
        asm volatile("vmsr fpscr, %0" : : "r"(r));
        std::printf("flush to zero on\n");
    }
#endif
    const float sr = 48000.0f;
    auto x = material(sr, seconds, 11);
    veya::Lane lane;
    lane.prepare(sr);
    const int overlap = argc > 3 ? std::atoi(argv[3]) : 4;
    const float floorDb = argc > 4 ? float(std::atof(argv[4])) : 70.0f;
    lane.setEconomy(overlap, floorDb);
    std::printf("overlap %d, peak floor %.0f dB\n", overlap, double(floorDb));
    const auto tun = veya::builtin(4, 9);
    veya::LaneSettings s;
    s.tuning = &tun;
    long peaks = 0;
    uint32_t seen = 0;
    for (size_t i = 0; i + 128 <= x.size(); i += 128) {
        lane.process(x.data() + i, x.data() + i, 128, s);
        if (lane.frames() != seen) {
            seen = lane.frames();
            peaks += lane.peaks();
        }
    }
    {  // the FFT alone
        sora::Fft f;
        f.init(veya::kN);
        float* a = sora::Fft::allocFloats(veya::kN);
        float* b = sora::Fft::allocFloats(veya::kN);
        for (int i = 0; i < veya::kN; ++i) a[i] = std::sin(0.01f * float(i));
        const double t0 = now();
        for (int r = 0; r < 2000; ++r) {
            f.forward(a, b);
            f.inverse(b, a);
            for (int i = 0; i < 4; ++i) a[i] *= 1.0f / float(veya::kN);
        }
        const double us = 1e6 * (now() - t0) / 4000.0;
        std::printf("pffft simd size %d: %.1f us per 2048-point real FFT\n", pffft_simd_size(), us);
        sora::Fft::freeFloats(a);
        sora::Fft::freeFloats(b);
    }
    const double n = veya::gProf[7];
    printParts(n, double(peaks));
    double total = 0;
    for (int i = 0; i < 7; ++i) total += veya::gProf[i];
    std::printf("= %.1f %% of a core at %d frames/s\n", 100.0 * total / n * sr / lane.hop(), int(sr / lane.hop()));
    return 0;
}
