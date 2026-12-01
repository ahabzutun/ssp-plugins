// Frozen-vs-live loudness check: freezes different sources at 2 s (input keeps running) and prints
// frozen level minus live level for windows right after the fade and much later.
//   sora-levels [size] [overlap]
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sora/Spectral.h"

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kSr = 48000;

double rms(const std::vector<float>& v, double a, double b) {
    double e = 0.0;
    const int i0 = int(a * kSr), i1 = int(b * kSr);
    for (int i = i0; i < i1; ++i) e += double(v[size_t(i)]) * v[size_t(i)];
    return std::sqrt(e / (i1 - i0));
}
}  // namespace

int main(int argc, char** argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 8192;
    const int overlap = argc > 2 ? std::atoi(argv[2]) : 8;
    const int frames = kSr * 14;
    const char* names[] = { "sine 440", "chord", "chord+vibrato", "noise", "noise lowpassed" };
    std::printf("N %d overlap %d: frozen minus live, dB (input continues)\n", size, overlap);
    std::printf("%-16s %-6s %8s %8s %8s\n", "source", "drift", "3-4 s", "6-7 s", "12-13 s");
    for (int src = 0; src < 5; ++src)
        for (float drift : { 0.0f, 0.3f, 1.0f }) {
            std::vector<float> x(static_cast<size_t>(frames));
            uint32_t seed = 7u;
            float lp = 0.0f;
            for (int i = 0; i < frames; ++i) {
                const double t = double(i) / kSr;
                double v = 0.0;
                if (src == 0) v = 0.3 * std::sin(2 * kPi * 440 * t);
                if (src == 1 || src == 2) {
                    const double f[3] = { 220.0, 277.18, 329.63 };
                    for (int k = 0; k < 3; ++k) {
                        const double vib = src == 2 ? 0.004 * std::sin(2 * kPi * 5.0 * t + k) : 0.0;
                        v += 0.12 * std::sin(2 * kPi * f[k] * t + 50.0 * vib);
                    }
                }
                if (src >= 3) {
                    seed = seed * 1664525u + 1013904223u;
                    const float n = float(seed >> 8) / 8388608.0f - 1.0f;
                    lp += 0.05f * (n - lp);
                    v = src == 3 ? 0.2 * n : 1.0 * lp;
                }
                x[size_t(i)] = float(v);
            }
            sora::Spectral s;
            s.prepare(float(kSr), { size, overlap });
            s.setDrift(drift);
            s.setFade(0.1f);
            std::vector<float> live = x, frozen = x, z(static_cast<size_t>(frames), 0.0f);
            for (int at = 0; at < frames; at += 128) {
                s.setFreeze(0, at >= 2 * kSr);
                float* io[4] = { frozen.data() + at, live.data() + at, z.data() + at, z.data() + at };
                s.process(io, 128);
            }
            // channel 1 stayed live; compare against it
            std::printf("%-16s %-6.1f %8.2f %8.2f %8.2f\n", names[src], drift,
                        20 * std::log10(rms(frozen, 3, 4) / rms(live, 3, 4)),
                        20 * std::log10(rms(frozen, 6, 7) / rms(live, 6, 7)),
                        20 * std::log10(rms(frozen, 12, 13) / rms(live, 12, 13)));
        }
    return 0;
}
