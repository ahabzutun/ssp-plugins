// A played scene, timed per block (thread CPU time; run it on the SSP): 2 channels live, a capture
// into each of the four layers, then frozen at a morph position, held. Prints each second's
// average and slowest block, the engine's counters, the frozen part per position in the hop and per
// part of the work (worst call), and what a frozen frame's render costs and does.
//   sora-scene [size = 16384] [overlap = 16] [morph = 3]
// Environment: SECS (30), MAX=1 (Max's patch of Dec 8 2026: Drift 0.85, Room, Thin, Tilt, ...),
// DRIFT, ROOM=1, SET_DRIFT / SET_TILT / SET_SHIFT / SET_FLOW / SET_THIN, MOVE=hops (frames while moving), SET_BLUR / SET_SPREAD / SET_ROTATE, NOW=1 (Max's live
// Room state at the dropouts), LIVE=1 (never frozen), NOROOM=1, ONECH=1 (one channel),
// DENSE=1 / FLAT=1 (many partials), THINJUMP=1 (Thin 0.75 -> 0 -> 0.75 at 10 / 12 s),
// MORPHJUMP=1 (frozen on layer A, at 10 s the morph glides to `morph`), ONSET=1 (profile the second a freeze starts, and what its slow
// blocks held), OUT=file (channels 0, 1 as raw floats, to compare builds), PROFILE=1 (a sampling
// profile to /tmp/scene-pcs.txt, with the library map; look it up with addr2line). On Linux the
// frozen part also reads the hardware counters (cycles, instructions, cache and TLB misses).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <vector>

#include "sora/Spectral.h"

#if defined(__linux__)
#include <linux/perf_event.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>
// hardware counters of this thread (the SSP's kernel has perf_event_open; there is no perf binary)
struct Counter {
    int fd = -1;
    Counter(uint32_t type, uint64_t config) {
        perf_event_attr a{};
        a.size = sizeof(a);
        a.type = type;
        a.config = config;
        a.disabled = 1;
        a.exclude_kernel = 1;
        fd = int(syscall(__NR_perf_event_open, &a, 0, -1, -1, 0));
    }
    void on() { if (fd >= 0) ioctl(fd, PERF_EVENT_IOC_ENABLE, 0); }
    void off() { if (fd >= 0) ioctl(fd, PERF_EVENT_IOC_DISABLE, 0); }
    long long get() const { long long v = 0; if (fd >= 0 && read(fd, &v, 8) != 8) v = -1; return v; }
};
#define SCENE_COUNTERS 1
#include <csignal>
#include <sys/time.h>
#include <ucontext.h>
// PROFILE=1: a sampling profiler - SIGPROF 1000 times per CPU second records where the program is
// (the frozen seconds only); the addresses go to /tmp/scene-pcs.txt, to look up with addr2line
static volatile bool gSampling = false;
static uintptr_t gPcs[1 << 20];
static volatile int gNPcs = 0;
static void onProf(int, siginfo_t*, void* ctx) {
    if (!gSampling || gNPcs >= (1 << 20)) return;
    gPcs[gNPcs++] = uintptr_t(static_cast<ucontext_t*>(ctx)->uc_mcontext.arm_pc);
}
#endif

static double threadSeconds() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}

int main(int argc, char** argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 16384;
    const int overlap = argc > 2 ? std::atoi(argv[2]) : 16;
    const float morph = argc > 3 ? float(std::atof(argv[3])) : 3.0f;
    const int sr = 48000, block = 128;
    sora::Spectral s;
    if (!s.prepare(float(sr), { size, overlap })) return 1;
    s.setActive(2, false);
    s.setActive(3, false);
    if (std::getenv("ONECH")) s.setActive(1, false);
    s.setFreezeCaptures(false);
    if (std::getenv("DRIFT")) s.setDrift(float(std::atof(std::getenv("DRIFT"))));  // > 0.15: frames every hop
    if (std::getenv("MAX")) {  // Max's patch, Dec 8 2026 (from Sora's state dump)
        s.setDrift(0.85f);
        s.setFront(0.4f);
        s.setFlow(1.0f);
        s.setMorphGlide(1.2f);
        s.setFade(0.01f);
        s.setCapture(16.0f);
        s.setThin(0.75f);
        s.setTilt(0.9f);
        s.setShift(1.0f);
        s.setRoom(true);
        s.setSpread(0.8f);
        s.setRotate(0.7f);
    }
    if (const char* v = std::getenv("SET_DRIFT")) s.setDrift(float(std::atof(v)));
    if (const char* v = std::getenv("SET_TILT")) s.setTilt(float(std::atof(v)));
    if (const char* v = std::getenv("SET_SHIFT")) s.setShift(float(std::atof(v)));
    if (const char* v = std::getenv("SET_FLOW")) s.setFlow(float(std::atof(v)));
    if (const char* v = std::getenv("SET_THIN")) s.setThin(float(std::atof(v)));
    if (const char* v = std::getenv("MOVE")) s.setMoveEvery(std::atoi(v));  // hops between frames while moving
    if (const char* v = std::getenv("SET_BLUR")) s.setBlur(float(std::atof(v)));
    if (const char* v = std::getenv("SET_SPREAD")) s.setSpread(float(std::atof(v)));
    if (const char* v = std::getenv("SET_ROTATE")) s.setRotate(float(std::atof(v)));
    if (std::getenv("NOW")) {  // Max's Sora at the dropouts (Dec 8 2026, state dump): live, Room
        s.setDrift(0.7f); s.setFront(0.4f); s.setFlow(1.0f); s.setMorphGlide(1.2f); s.setFade(0.01f);
        s.setCapture(16.0f); s.setBlur(0.05f); s.setThin(0.25f); s.setTilt(0.7f); s.setShift(1.0f);
        s.setRoom(true); s.setSpread(0.65f); s.setRotate(0.7f);
    }
    if (std::getenv("NOROOM")) s.setRoom(false);
    if (std::getenv("ROOM")) {
        s.setRoom(true);
        s.setSpread(0.8f);
        s.setRotate(0.4f);
    }
    std::vector<float> buf[4];
    for (auto& b : buf) b.assign(size_t(block), 0.0f);
    uint32_t seed = 9u;
    long t = 0;
#ifdef SCENE_COUNTERS
    const bool sampling = std::getenv("PROFILE") != nullptr;
    if (sampling) {
        struct sigaction sa{};
        sa.sa_sigaction = onProf;
        sa.sa_flags = SA_SIGINFO | SA_RESTART;
        sigaction(SIGPROF, &sa, nullptr);
        itimerval it{};
        it.it_interval.tv_usec = 1000;
        it.it_value.tv_usec = 1000;
        setitimer(ITIMER_PROF, &it, nullptr);
    }
#endif
    FILE* outFile = std::getenv("OUT") ? std::fopen(std::getenv("OUT"), "wb") : nullptr;  // channels 0, 1 interleaved
    double secSum = 0.0, secMax = 0.0;
    int secN = 0;
    sora::Spectral::Profile prof;
    const bool dense = std::getenv("DENSE") != nullptr;  // many partials (noisy, inharmonic, 60 harmonics)
    const bool flat = std::getenv("FLAT") != nullptr;    // many partials of about equal strength (400)
    sora::Spectral::Stats at8{};
#ifdef SCENE_COUNTERS
    Counter cyc(PERF_TYPE_HARDWARE, PERF_COUNT_HW_CPU_CYCLES), ins(PERF_TYPE_HARDWARE, PERF_COUNT_HW_INSTRUCTIONS);
    Counter l1(PERF_TYPE_HW_CACHE, PERF_COUNT_HW_CACHE_L1D | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16));
    Counter ll(PERF_TYPE_HW_CACHE, PERF_COUNT_HW_CACHE_LL | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16));
    Counter br(PERF_TYPE_HW_CACHE, PERF_COUNT_HW_CACHE_DTLB | (PERF_COUNT_HW_CACHE_OP_READ << 8) | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16));
#endif
    struct Osc { double re = 0, im = 0, cw = 1, sw = 0; };
    std::vector<Osc> osc[4];
    std::vector<double> posSum(64, 0.0), posMax(64, 0.0);
    std::vector<int> posN(64, 0);
    const int secs = std::getenv("SECS") ? std::atoi(std::getenv("SECS")) : 30;
    for (int sec = 0; sec < secs; ++sec) {
        s.setProfile((std::getenv("ONSET") ? sec == 6 : sec >= 8) ? &prof : nullptr);
        if (sec == 8) at8 = s.stats();
        if (sec >= 1 && sec <= 4)
            for (int c = 0; c < 2; ++c) s.requestCapture(c, sec - 1);
        const bool frozen = sec >= 6 && !std::getenv("LIVE");  // LIVE=1: never frozen
        // THINJUMP=1: Thin 0.75 -> 0 at 10 s and back at 12 s (as when Max turned it in the tour)
        if (std::getenv("THINJUMP") && (sec == 10 || sec == 12)) s.setThin(sec == 10 ? 0.0f : 0.75f);
        // MORPHJUMP=1: frozen at layer A until 10 s, then the target jumps to `morph` (gliding, Max's 1.2 s)
        s.setMorph(frozen ? (std::getenv("MORPHJUMP") && sec < 10 ? 0.0f : morph) : 0.0f);
        for (int b = 0; b < sr / block; ++b) {
            if (flat) {  // 400 phasors per channel, turned per sample (sin() per partial is too slow here)
                for (int c = 0; c < 4; ++c) {
                    auto& ph = osc[size_t(c)];
                    if (ph.empty() || b == 0) {  // the second's frequencies
                        ph.resize(400);
                        for (int h = 1; h <= 400; ++h) {
                            const double w = 2 * 3.14159265 * (110.0 + 30.0 * sec) * (1 + 0.5 * c) * h * (1.0 + 0.0037 * h) / sr;
                            auto& o = ph[size_t(h - 1)];
                            if (o.re == 0 && o.im == 0) o.re = 1;
                            o.cw = std::cos(std::fmod(w, 2 * 3.14159265));
                            o.sw = std::sin(std::fmod(w, 2 * 3.14159265));
                        }
                    }
                    for (int i = 0; i < block; ++i) {
                        double v = 0.0;
                        for (auto& o : ph) {
                            if (o.cw == 1.0 && o.sw == 0.0) continue;
                            const double r = o.re * o.cw - o.im * o.sw;
                            o.im = o.re * o.sw + o.im * o.cw;
                            o.re = r;
                            v += 0.004 * o.im;
                        }
                        seed = seed * 1664525u + 1013904223u;
                        buf[c][size_t(i)] = float(v + 0.005 * (double(seed >> 8) / 8388608.0 - 1.0));
                    }
                    for (auto& o : ph) {  // keep them on the unit circle
                        const double m = 1.0 / std::sqrt(o.re * o.re + o.im * o.im);
                        o.re *= m;
                        o.im *= m;
                    }
                }
            } else
            for (int c = 0; c < 4; ++c)
                for (int i = 0; i < block; ++i) {
                    const double x = double(t + i) / sr;
                    double v = 0.0;
                    const int harm = flat ? 400 : dense ? 60 : 6;
                    for (int h = 1; h <= harm; ++h)
                        v += (flat ? 0.004 : 0.05 / h) * std::sin(2 * 3.14159265 * (110.0 + 30.0 * sec) * (1 + 0.5 * c) * h * x * (dense || flat ? 1.0 + 0.0037 * h : 1.0));
                    seed = seed * 1664525u + 1013904223u;
                    buf[c][size_t(i)] = float(v + (dense ? 0.15 : flat ? 0.005 : 0.02) * (double(seed >> 8) / 8388608.0 - 1.0));
                }
            for (int c = 0; c < 4; ++c) s.setFreeze(c, frozen);
            float* io[4] = { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
            const sora::Spectral::Profile before = prof;
#ifdef SCENE_COUNTERS
            if (sec >= 8) { cyc.on(); ins.on(); l1.on(); ll.on(); br.on(); gSampling = sampling; }
#endif
            const double t0 = threadSeconds();
            if (std::getenv("SPLIT")) {  // SPLIT=1: each block in two pieces of random length (as a host may)
                seed = seed * 1664525u + 1013904223u;
                const int k = int(seed >> 24) % block;
                if (k > 0) s.process(io, k);
                float* io2[4] = { io[0] + k, io[1] + k, io[2] + k, io[3] + k };
                if (k < block) s.process(io2, block - k);
            } else
                s.process(io, block);
            const double dt = threadSeconds() - t0;
#ifdef SCENE_COUNTERS
            if (sec >= 8) { cyc.off(); ins.off(); l1.off(); ll.off(); br.off(); gSampling = false; }
#endif
            if (std::getenv("ONSET") && sec == 6 && dt > 0.35 * double(block) / sr) {  // what a slow block held
                static const char* nm[] = { "samples", "fwd", "fft", "analysis", "render", "compose", "bands",
                                            "ifft", "ola", "capture", "match", "rsetup" };
                std::printf("  block %d (in hop %d) %.0f %%:", b, int((t % s.hop()) / block), 100.0 * dt / (double(block) / sr));
                for (int k = 0; k < sora::Spectral::Profile::kParts; ++k)
                    if (prof.count[k] != before.count[k])
                        std::printf(" %s %llux %.0fus", nm[k], (unsigned long long)(prof.count[k] - before.count[k]),
                                    1e6 * (prof.seconds[k] - before.seconds[k]));
                std::printf("\n");
            }
            if (sec >= 8) {
                const int k = int((t % s.hop()) / block) % 64;
                posSum[size_t(k)] += dt;
                posMax[size_t(k)] = std::max(posMax[size_t(k)], dt);
                ++posN[size_t(k)];
            }
            if (outFile)
                for (int i = 0; i < block; ++i) {
                    std::fwrite(&buf[0][size_t(i)], 4, 1, outFile);
                    std::fwrite(&buf[1][size_t(i)], 4, 1, outFile);
                }
            secSum += dt;
            secMax = std::max(secMax, dt);
            ++secN;
            t += block;
        }
        const double bs = double(block) / sr;
        const auto& st = s.stats();
        std::printf("%2d s %s  avg %5.1f %%  slowest block %5.1f %%  fwd %llu skipped %llu inv %llu captures %llu matches %llu  freeze %.2f %.2f\n", sec,
                    frozen ? "frozen" : "live  ", 100.0 * secSum / secN / bs, 100.0 * secMax / bs,
                    (unsigned long long)st.forwardJobs, (unsigned long long)st.forwardSkipped,
                    (unsigned long long)st.inverseJobs, (unsigned long long)st.captures, (unsigned long long)st.matches,
                    s.freezeAmount(0), s.freezeAmount(1));
        secSum = secMax = 0.0;
        secN = 0;
    }
    const char* names[] = { "per-sample", "FFT step", "forward FFT", "analysis", "frozen render", "compose",
                            "display bands", "inverse FFT", "overlap-add", "capture", "match", "render set-up" };
    {
        const auto& st = s.stats();
        const double fr = double(st.renderFrames - at8.renderFrames);
        const double us = 1e6 * (prof.seconds[sora::Spectral::Profile::Render]) / std::max(1.0, fr);
        std::printf("render per frame: %.0f us, %.0f partials, %.0f bins (layer partials %d %d %d %d)\n", us,
                    double(st.renderPartials - at8.renderPartials) / std::max(1.0, fr),
                    double(st.renderBins - at8.renderBins) / std::max(1.0, fr), s.layerPartials(0, 0),
                    s.layerPartials(0, 1), s.layerPartials(0, 2), s.layerPartials(0, 3));
    }
    if (outFile) std::fclose(outFile);
#ifdef SCENE_COUNTERS
    if (sampling) {
        FILE* f = std::fopen("/tmp/scene-pcs.txt", "w");
        std::fprintf(f, "main %lx\n", (unsigned long)(uintptr_t)&main);
        if (FILE* m = std::fopen("/proc/self/maps", "r")) {  // where the libraries are
            char line[512];
            while (std::fgets(line, sizeof(line), m))
                if (std::strstr(line, "r-xp")) std::fprintf(f, "map %s", line);
            std::fclose(m);
        }
        for (int k = 0; k < gNPcs; ++k) std::fprintf(f, "%lx\n", (unsigned long)gPcs[k]);
        std::fclose(f);
        std::printf("%d samples in /tmp/scene-pcs.txt\n", int(gNPcs));
    }
#endif
#ifdef SCENE_COUNTERS
    {
        const double fr = double(s.stats().renderFrames - at8.renderFrames);
        std::printf("counters per frozen frame rendered (whole process): cycles %.0f  instructions %.0f (IPC %.2f)  L1D misses %.0f  LL misses %.0f  dTLB misses %.0f\n",
                    cyc.get() / fr, ins.get() / fr, double(ins.get()) / double(cyc.get()), l1.get() / fr, ll.get() / fr, br.get() / fr);
    }
#endif
    std::printf("frozen, by block in the hop (average / worst %%):");
    for (int k = 0; k < 64; ++k)
        if (posN[size_t(k)])
            std::printf(" %d:%.0f/%.0f", k, 100.0 * posSum[size_t(k)] / posN[size_t(k)] / (double(block) / sr),
                        100.0 * posMax[size_t(k)] / (double(block) / sr));
    std::printf("\n");
    std::printf("frozen, 22 s: part, us per call, calls, worst call\n");
    for (int k = 0; k < sora::Spectral::Profile::kParts; ++k)
        if (prof.count[k])
            std::printf("  %-16s %8.1f us x %6llu  worst %6.0f us\n", names[k], 1e6 * prof.seconds[k] / double(prof.count[k]),
                        (unsigned long long)prof.count[k], 1e6 * prof.worst[k]);
    return 0;
}
