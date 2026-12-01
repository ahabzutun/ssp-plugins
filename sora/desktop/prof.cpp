// Where the CPU goes: runs Max's settings (Dec 1 2026) on music-like input - live, then frozen and
// morphing between two captured layers - and prints each part of the work as a share of one core
// and its cost per call (thread CPU time; run it on the SSP).
//   sora-prof [size = 16384] [overlap = 16] [channels = 2] [seconds = 4]
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sora/Spectral.h"

using P = sora::Spectral::Profile;

int main(int argc, char** argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 16384;
    const int overlap = argc > 2 ? std::atoi(argv[2]) : 16;
    const int channels = argc > 3 ? std::atoi(argv[3]) : 2;
    const double seconds = argc > 4 ? std::atof(argv[4]) : 4.0;
    const int sr = 48000, block = 128;

    sora::Spectral s;
    if (!s.prepare(float(sr), { size, overlap })) return 1;
    for (int c = channels; c < 4; ++c) s.setActive(c, false);
    // Max's settings
    s.setMorph(0.45f);
    s.setFront(0.55f);
    s.setFlow(0.70f);
    s.setMorphGlide(0.4f);
    s.setBlur(0.0f);
    s.setThin(std::getenv("THIN") ? float(std::atof(std::getenv("THIN"))) : 0.75f);
    s.setTilt(0.65f);
    s.setShift(std::getenv("SHIFT") ? float(std::atof(std::getenv("SHIFT"))) : 6.0f);
    s.setFade(0.01f);
    s.setDrift(0.0f);
    s.setCapture(16.0f);
    s.setMix(1.0f);
    s.setFreezeCaptures(false);
    if (std::getenv("SHAPE_FROZEN")) s.setShapeLive(false);
    if (std::getenv("ROOM")) {  // Room on: spread 0.8, rotating
        s.setRoom(true);
        s.setSpread(0.8f);
        s.setRotate(0.4f);
    }

    // music-like input: a few drifting tones, their harmonics, some noise
    std::vector<float> buf[4];
    for (auto& b : buf) b.assign(size_t(block), 0.0f);
    uint32_t seed = 7u;
    double t = 0.0;
    auto fill = [&](double base) {
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < block; ++i) {
                const double x = t + double(i) / sr;
                double v = 0.0;
                for (int h = 1; h <= 6; ++h)
                    for (int k = 0; k < 3; ++k)
                        v += 0.04 / h * std::sin(2 * 3.14159265 * base * (1 + 0.26 * k + 0.03 * c) * h * x);
                seed = seed * 1664525u + 1013904223u;
                v += 0.02 * (double(seed >> 8) / 8388608.0 - 1.0);
                buf[c][size_t(i)] = float(v);
            }
        t += double(block) / sr;
    };
    auto run = [&](double secs, double base, int freezeFrom, P* prof) {
        s.setProfile(prof);
        const int blocks = int(secs * sr / block);
        for (int b = 0; b < blocks; ++b) {
            fill(base);
            for (int c = 0; c < 4; ++c) s.setFreeze(c, freezeFrom >= 0 && b >= freezeFrom);
            float* io[4] = { buf[0].data(), buf[1].data(), buf[2].data(), buf[3].data() };
            s.process(io, block);
        }
        s.setProfile(nullptr);
    };

    const char* names[P::kParts] = { "per-sample (rings, mix)", "FFT step total",  "  forward FFT",
                                     "analysis",                "frozen render",   "compose step total",
                                     "  display bands",         "inverse FFT",     "overlap-add" };
    auto report = [&](const char* title, const P& p, double secs) {
        std::printf("%s (N %d / %d, %d ch): share of one core, cost per call\n", title, size, overlap, channels);
        double total = 0.0;
        for (int k = 0; k < P::kParts; ++k)
            if (k != P::FftForward && k != P::Bands && k != P::Render) total += p.seconds[k];
        // the FFT step total includes the forward FFT (and render when frozen); compose includes render and bands
        for (int k = 0; k < P::kParts; ++k) {
            if (p.count[k] == 0) continue;
            std::printf("  %-26s %6.2f %%  %8.1f us x %llu\n", names[k], 100.0 * p.seconds[k] / secs,
                        1e6 * p.seconds[k] / double(p.count[k]), (unsigned long long)p.count[k]);
        }
        std::printf("  %-26s %6.2f %%\n\n", "TOTAL", 100.0 * total / secs);
    };

    run(2.0, 220.0, -1, nullptr);  // warm up
    if (!std::getenv("FROZEN_ONLY")) {
        P live;
        run(seconds, 220.0, -1, &live);
        report("live, shaping on", live, seconds);
    }

    // two layers (different chords), then frozen and morphing at 0.45 (front / flow move partials)
    for (int c = 0; c < 4; ++c) s.requestCapture(c, 0);
    run(1.0, 220.0, -1, nullptr);
    for (int c = 0; c < 4; ++c) s.requestCapture(c, 1);
    run(1.0, 330.0, -1, nullptr);
    run(1.0, 330.0, 0, nullptr);  // freeze, settle
    P frozen;
    run(seconds, 330.0, 0, &frozen);
    std::printf("partials A %d B %d\n", s.layerPartials(0, 0), s.layerPartials(0, 1));
    report("frozen, morph 0.45, shaping on", frozen, seconds);
    return 0;
}
