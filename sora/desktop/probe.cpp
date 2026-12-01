// Scratch probe for the morph: A = 440 Hz, B = 660 Hz, flow 1, whole-spectrum front, position p.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sora/Spectral.h"

static double tone(const std::vector<float>& v, double hz, int from, int to) {
    const double w = 2.0 * 3.14159265358979 * hz / 48000.0, c = 2.0 * std::cos(w);
    double s1 = 0, s2 = 0;
    for (int i = from; i < to; ++i) {
        const double s0 = v[size_t(i)] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos(w), im = s2 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / (to - from);
}

int main(int argc, char** argv) {
    const float pos = argc > 1 ? float(std::atof(argv[1])) : 0.5f;
    const int frames = 48000 * 5;
    sora::Spectral s;
    s.prepare(48000.0f, { 8192, 8 });
    s.setDrift(0.0f);
    s.setFade(0.05f);
    s.setFront(1.0f);
    s.setFlow(1.0f);
    s.setMorphGlide(argc > 2 ? float(std::atof(argv[2])) : 0.0f);
    if (argc > 3) s.setFront(float(std::atof(argv[3])));
    if (std::getenv("NOLOOP")) s.setAutoLevel(false);
    s.setFreezeCaptures(false);
    std::vector<float> ch[4];
    for (auto& v : ch) v.assign(static_cast<size_t>(frames), 0.0f);
    for (int i = 0; i < frames; ++i)
        ch[0][size_t(i)] = 0.3f * float(std::sin(2.0 * 3.14159265358979 * (i < 48000 ? 440.0 : 660.0) * i / 48000.0));
    for (int at = 0; at < frames; at += 128) {
        if (at == 46080) s.requestCapture(0, 0);
        if (at == 94208) s.requestCapture(0, 1);
        s.setFreeze(0, at >= 96000);
        if (at >= 120000) s.setMorph(pos);
        float* io[4] = { ch[0].data() + at, ch[1].data() + at, ch[2].data() + at, ch[3].data() + at };
        s.process(io, 128);
    }
    std::printf("partials A %d B %d, matches %llu\n", s.layerPartials(0, 0), s.layerPartials(0, 1),
                (unsigned long long)s.stats().matches);
    double e = 0;
    for (int i = 48000 * 3; i < frames; ++i) e += double(ch[0][size_t(i)]) * ch[0][size_t(i)];
    std::printf("rms %.4f (sine 0.2121)\n", std::sqrt(e / (frames - 48000 * 3)));
    for (double hz : { 440.0, 500.0, 542.45, 600.0, 660.0 })
        std::printf("  %7.2f Hz: %.4f\n", hz, tone(ch[0], hz, 48000 * 3, frames));
    if (argc > 4 && std::atof(argv[4]) < 0) {  // level trace, 100 ms steps from 2.4 s
        for (int i0 = int(2.4 * 48000); i0 + 4800 < frames; i0 += 4800) {
            double e = 0;
            for (int i = i0; i < i0 + 4800; ++i) e += double(ch[0][size_t(i)]) * ch[0][size_t(i)];
            std::printf("%.1f s %+.2f dB\n", i0 / 48000.0, 20 * std::log10(std::sqrt(e / 4800) / 0.2121));
        }
        return 0;
    }
    if (argc > 4) {  // window dump: from seconds, 2 ms steps
        const int a = int(std::atof(argv[4]) * 48000);
        for (int w = 0; w < 40; ++w) {
            const int i0 = a + w * 96;
            double e = 0, d2m = 0;
            for (int i = i0; i < i0 + 96; ++i) {
                e += double(ch[0][size_t(i)]) * ch[0][size_t(i)];
                d2m = std::max(d2m, std::fabs(double(ch[0][size_t(i + 1)]) - 2.0 * ch[0][size_t(i)] + ch[0][size_t(i - 1)]));
            }
            std::printf("%.3f s rms %.4f d2max %.5f\n", i0 / 48000.0, std::sqrt(e / 96), d2m);
        }
    }
    return 0;
}
