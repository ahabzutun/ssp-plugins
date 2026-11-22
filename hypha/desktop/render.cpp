// schwarm-render: plays a pack offline and writes a stereo WAV.
//
//   schwarm-render <pack-folder> <seconds> <out.wav> [auto|touch] [key=value ...]
//
// auto : autonomous mode on a 120 BPM clock (default)
// touch: touches the attractor twice a second, attractor wandering slowly
// keys : stretch borrow spread motion rate swell pattern reach likeness rest delay pitch seed
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "schwarm/Engine.h"
#include "schwarm/Pack.h"

using namespace schwarm;

static void writeWav(const std::string& path, const std::vector<float>& l, const std::vector<float>& r, int sr) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = uint32_t(l.size() * 4);
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(2); u32(uint32_t(sr)); u32(uint32_t(sr) * 4); u16(4); u16(16);
    f.write("data", 4); u32(bytes);
    for (size_t i = 0; i < l.size(); ++i) {
        u16(uint16_t(int16_t(std::lround(l[i] * 32000.0f))));
        u16(uint16_t(int16_t(std::lround(r[i] * 32000.0f))));
    }
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::cerr << "usage: schwarm-render <pack-folder> <seconds> <out.wav> [auto|touch] [key=value ...]\n";
        return 2;
    }
    std::string err;
    auto pack = loadPack(argv[1], err);
    if (!pack) {
        std::cerr << argv[1] << ": " << err << "\n";
        return 1;
    }
    const float seconds = float(std::atof(argv[2]));
    const std::string out = argv[3];
    bool autoMode = true;
    const int sr = 48000;

    Engine e;
    e.prepare(float(sr));
    e.setPack(pack.get());
    for (int a = 4; a < argc; ++a) {
        const std::string arg = argv[a];
        if (arg == "auto") { autoMode = true; continue; }
        if (arg == "touch") { autoMode = false; continue; }
        const auto eq = arg.find('=');
        if (eq == std::string::npos) continue;
        const std::string k = arg.substr(0, eq);
        const float v = float(std::atof(arg.c_str() + eq + 1));
        auto& p = e.params;
        if (k == "stretch") p.stretch = v;
        else if (k == "borrow") p.borrow = v;
        else if (k == "spread") p.spread = v;
        else if (k == "motion") p.motion = v;
        else if (k == "rate") p.rate = v;
        else if (k == "swell") p.swell = v;
        else if (k == "pattern") p.pattern = int(v);
        else if (k == "reach") p.reach = int(v);
        else if (k == "likeness") p.likeness = v;
        else if (k == "rest") p.rest = v;
        else if (k == "delay") p.delay = v;
        else if (k == "pitch") p.pitch = v;
        else if (k == "seed") e.restoreAuto(uint32_t(v), 1);
        else std::cerr << "unknown key " << k << "\n";
    }
    e.params.autoOn = autoMode;
    std::cerr << pack->name << ": " << pack->fragments.size() << " fragments, " << (autoMode ? "auto" : "touch")
              << ", pattern " << patternName(e.params.pattern) << "\n";

    const int block = 64, stepLen = sr * 60 / 120 / 4, touchLen = sr / 2;
    std::vector<float> L(block), R(block), outL, outR;
    State last = e.state();
    for (int s = 0; s < int(seconds * float(sr)); s += block) {
        if (s % stepLen < block) e.clockStep();
        if (!autoMode) {
            const float t = float(s) / float(sr);
            e.params.attrX = 0.5f + 0.35f * std::sin(t * 0.21f);
            e.params.attrY = 0.5f + 0.35f * std::sin(t * 0.13f + 1.0f);
            if (s % touchLen < block) e.touch(e.params.attrX, e.params.attrY, 0.9f);
        }
        e.process(L.data(), R.data(), block);
        e.clearHits();
        outL.insert(outL.end(), L.begin(), L.end());
        outR.insert(outR.end(), R.begin(), R.end());
        if (e.state() != last) {
            last = e.state();
            std::fprintf(stderr, "%6.1f s  %s (energy %.2f)\n", double(s) / sr, stateName(last), double(e.energy()));
        }
    }
    writeWav(out, outL, outR, sr);
    std::cerr << "wrote " << out << " (" << seconds << " s, " << e.totalHits() << " hits)\n";
    return 0;
}
