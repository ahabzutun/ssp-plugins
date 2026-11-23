// Offline renderer: runs the engine on an internal clock and writes a stereo float WAV, so you can
// listen to engine changes without the module.
//   tmpl-render <seconds> <out.wav> [bpm] [seed] [chance]
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "tmpl/Engine.h"

static void writeWav(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t frames = uint32_t(l.size()), bytes = frames * 2 * 4;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(3); u16(2); u32(uint32_t(sr)); u32(uint32_t(sr) * 8); u16(8); u16(32);
    f.write("data", 4); u32(bytes);
    for (uint32_t i = 0; i < frames; ++i) {
        f.write(reinterpret_cast<const char*>(&l[i]), 4);
        f.write(reinterpret_cast<const char*>(&r[i]), 4);
    }
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: tmpl-render <seconds> <out.wav> [bpm] [seed] [chance]\n";
        return 1;
    }
    const int sr = 48000;
    const double seconds = std::atof(argv[1]);
    const double bpm = argc > 3 ? std::atof(argv[3]) : 120.0;
    tmpl::Settings s;
    if (argc > 4) s.seed = uint32_t(std::atoi(argv[4]));
    if (argc > 5) s.chance = float(std::atof(argv[5]));

    tmpl::Engine e;
    e.prepare(float(sr));
    e.set(s);

    const int frames = int(seconds * sr), block = 128;
    const double samplesPerStep = sr * 60.0 / bpm / 4.0;
    std::vector<float> outL(static_cast<size_t>(frames)), outR(static_cast<size_t>(frames));
    double nextStep = 0.0;
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min(block, frames - pos);
        int done = 0;
        while (done < n) {  // sample-accurate steps, as the plugin does
            const int until = nextStep < pos + n ? std::max(done, int(nextStep) - pos) : n;
            if (until > done) e.render(&outL[size_t(pos + done)], &outR[size_t(pos + done)], until - done);
            done = until;
            if (done < n) {
                e.step();
                nextStep += samplesPerStep;
            }
        }
    }
    writeWav(argv[2], outL, outR, sr);
    std::cout << "wrote " << argv[2] << " (" << seconds << " s, " << e.hits() << " pings)\n";
    return 0;
}
