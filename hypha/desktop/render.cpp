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

#include "ahz/Wav.h"
#include "schwarm/Engine.h"
#include "schwarm/Pack.h"

using namespace schwarm;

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
    std::vector<int16_t> q(outL.size() * 2);  // 16-bit, x 32000 rounded, as always
    for (size_t i = 0; i < outL.size(); ++i) {
        q[2 * i] = int16_t(std::lround(outL[i] * 32000.0f));
        q[2 * i + 1] = int16_t(std::lround(outR[i] * 32000.0f));
    }
    std::string werr;
    if (!ahz::writeWavPcm16(out, q.data(), outL.size(), 2, sr, werr)) std::cerr << werr << "\n";
    std::cerr << "wrote " << out << " (" << seconds << " s, " << e.totalHits() << " hits)\n";
    return 0;
}
