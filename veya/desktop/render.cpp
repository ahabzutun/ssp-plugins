// Offline render through Veya's engine, the way the plugin runs it (128-sample blocks).
//
//   veya-render <in.wav> <out.wav> [attraction 0..2 = 1] [scale = 0] [root 0..11 = 0] [speed 0..2 = 1] [mix = 1] [overlap 4|2 = 4] [peak floor dB = 70] [focus 0..1 = 0] [ring s = 0.2]
//
// Up to four channels, one lane each (a stereo file uses two lanes). Writes 32-bit float.
// scale: index into the built-in list (veya-render --scales prints it).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "veya/Engine.h"

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "--scales") == 0) {
        for (int i = 0; i < veya::builtinCount(); ++i) std::printf("%2d  %s\n", i, veya::builtinName(i));
        return 0;
    }
    if (argc < 3) {
        std::fprintf(stderr, "usage: veya-render in.wav out.wav [attraction=1] [scale=0] [root=0] [speed=1] [mix=1] [overlap=4] [floor=70] [focus=0] [ring=0.2] [edge=1] [sensitivity=0.5] [hold ms=6] [fade ms=25]\n"
                             "       veya-render --scales\n");
        return 2;
    }
    std::vector<std::vector<float>> ch;
    int sr = 0;
    std::string err;
    if (!ahz::loadWav(argv[1], ch, sr, err, 0.0, 0.0, veya::kLanes)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    veya::Settings s;
    s.attraction = argc > 3 ? float(std::atof(argv[3])) : 1.0f;
    s.scale = argc > 4 ? std::atoi(argv[4]) : 0;
    s.root = argc > 5 ? std::atoi(argv[5]) : 0;
    s.speed = veya::Speed(argc > 6 ? std::atoi(argv[6]) : 1);
    s.mix = argc > 7 ? float(std::atof(argv[7])) : 1.0f;
    s.overlap = argc > 8 ? std::atoi(argv[8]) : 4;
    s.peakFloorDb = argc > 9 ? float(std::atof(argv[9])) : 70.0f;
    s.focus = argc > 10 ? float(std::atof(argv[10])) : 0.0f;
    s.ring = argc > 11 ? float(std::atof(argv[11])) : 0.2f;
    s.edge = argc > 12 ? float(std::atof(argv[12])) : 1.0f;
    s.sensitivity = argc > 13 ? float(std::atof(argv[13])) : 0.5f;
    s.hold = argc > 14 ? float(std::atof(argv[14])) / 1000.0f : 0.006f;
    s.fade = argc > 15 ? float(std::atof(argv[15])) / 1000.0f : 0.025f;

    veya::Engine e;
    e.prepare(float(sr));
    e.set(s);
    const size_t frames = ch[0].size();
    bool active[veya::kLanes] = {};
    float* io[veya::kLanes];
    std::vector<float> spare(128);
    for (int l = 0; l < veya::kLanes; ++l) active[l] = l < int(ch.size());
    for (size_t i = 0; i < frames; i += 128) {
        const int n = int(std::min<size_t>(128, frames - i));
        for (int l = 0; l < veya::kLanes; ++l) io[l] = active[l] ? ch[size_t(l)].data() + i : spare.data();
        e.process(io, active, n);
    }
    if (!ahz::writeWav(argv[2], ch, sr, ahz::WavFormat::Float32, err)) {
        std::fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    std::printf("%s -> %s: %zu ch, %.1f s, %s root %d, attraction %.0f %%, delay %d samples (%.1f ms)\n", argv[1], argv[2],
                ch.size(), double(frames) / sr, veya::builtinName(s.scale), s.root, double(s.attraction * 100),
                e.latency(), 1000.0 * e.latency() / sr);
    return 0;
}
