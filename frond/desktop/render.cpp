// Offline renderer: runs the engine on an internal clock and writes WAVs, so engine changes can be
// heard without the module.
//   frond-render <seconds> <out.wav> [preset] [bpm] [seed]
// Writes <out.wav> (stereo fold) and <out>-quad.wav (4 channels: FL FR RL RR).
// Presets: default, sparse, dense, rush, drag, grid, leaves, wide, fast
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "frond/Engine.h"

static void writeWav(const std::string& path, const std::vector<std::vector<float>>& ch, int sr) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint16_t nc = uint16_t(ch.size());
    const uint32_t frames = uint32_t(ch[0].size()), bytes = frames * nc * 4;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(3); u16(nc); u32(uint32_t(sr)); u32(uint32_t(sr) * nc * 4); u16(uint16_t(nc * 4)); u16(32);
    f.write("data", 4); u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
        for (const auto& c : ch) f.write(reinterpret_cast<const char*>(&c[i]), 4);
}

static bool applyPreset(const std::string& p, frond::Settings& s) {
    using namespace frond;
    if (p == "default") return true;
    if (p == "sparse") { s.kick.hits = 2; s.kick.chance = 0.6f; s.snare.chance = 0.5f; s.branch = 0.45f; s.depth = 3; return true; }
    if (p == "dense") { s.kick.hits = 5; s.kick.chance = 0.9f; s.branch = 0.85f; s.depth = 6; s.decay = 0.85f; s.span = 2.0f; return true; }
    if (p == "rush") { s.lean = 0.9f; s.split = SPLIT_2; s.branch = 0.9f; s.depth = 6; s.span = 8.0f; s.decay = 0.85f; return true; }
    if (p == "drag") { s.lean = -0.9f; s.split = SPLIT_3; s.branch = 0.8f; s.depth = 5; s.span = 4.0f; return true; }
    if (p == "grid") { s.spawn = SPAWN_GRID; s.span = 2.0f; s.kick.chance = 0.5f; s.voiceMap = MAP_SCATTER; return true; }
    if (p == "leaves") { s.leavesOnly = true; s.depth = 5; s.branch = 0.7f; s.split = SPLIT_2; s.jitterMs = 8.0f; return true; }
    if (p == "wide") { s.spread = 1.0f; s.distance = 1.0f; s.rotateBars = 2; s.depth = 5; s.branch = 0.75f; return true; }
    if (p == "fast") { s.speedStep = 7; s.speedFractalOnly = true; s.depth = 5; s.branch = 0.7f; return true; }
    return false;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: frond-render <seconds> <out.wav> [preset] [bpm] [seed]\n";
        return 1;
    }
    const int sr = 48000;
    const double seconds = std::atof(argv[1]);
    const std::string out = argv[2];
    const std::string preset = argc > 3 ? argv[3] : "default";
    const double bpm = argc > 4 ? std::atof(argv[4]) : 120.0;
    frond::Settings s;
    if (!applyPreset(preset, s)) {
        std::cerr << "unknown preset " << preset << "\n";
        return 1;
    }
    if (argc > 5) s.seed = uint32_t(std::atoi(argv[5]));

    frond::Engine e;
    e.prepare(float(sr));
    e.set(s);
    e.setSamplesPerStep(sr * 60.0 / bpm / 4.0);
    e.setRunning(true);

    const int frames = int(seconds * sr), block = 128;
    std::vector<std::vector<float>> quad(4, std::vector<float>(static_cast<size_t>(frames)));
    std::array<std::vector<float>, frond::OUT_COUNT> buf;
    for (auto& b : buf) b.resize(block);
    float* ptrs[frond::OUT_COUNT];
    for (int o = 0; o < frond::OUT_COUNT; ++o) ptrs[o] = buf[size_t(o)].data();
    float peak = 0.0f;
    // FROND_HITS=<file.csv>: every hit, for drawing previews of the screen
    std::ofstream hitLog;
    if (const char* hp = std::getenv("FROND_HITS")) {
        hitLog.open(hp);
        hitLog << "pos,nodePos,parentPos,kind,level,velocity,fx,angle,dist\n";
    }
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min(block, frames - pos);
        e.render(ptrs, n);
        if (hitLog.is_open())
            for (int h = 0; h < e.hitCount(); ++h) {
                const auto& x = e.hits()[h];
                hitLog << x.pos << ',' << x.nodePos << ',' << x.parentPos << ',' << int(x.kind) << ','
                       << int(x.level) << ',' << x.velocity << ',' << int(x.fx) << ',' << x.angle << ','
                       << x.dist << '\n';
            }
        for (int c = 0; c < 4; ++c)
            for (int i = 0; i < n; ++i) {
                quad[size_t(c)][size_t(pos + i)] = buf[size_t(frond::OUT_MIX_FL + c)][size_t(i)];
                peak = std::max(peak, std::fabs(buf[size_t(frond::OUT_MIX_FL + c)][size_t(i)]));
            }
    }
    std::vector<std::vector<float>> stereo(2, std::vector<float>(static_cast<size_t>(frames)));
    for (size_t i = 0; i < size_t(frames); ++i) {
        stereo[0][i] = (quad[0][i] + quad[2][i]) * 0.70710678f;
        stereo[1][i] = (quad[1][i] + quad[3][i]) * 0.70710678f;
    }
    writeWav(out, stereo, sr);
    std::string q = out;
    const auto dot = q.rfind(".wav");
    q = (dot == std::string::npos ? q : q.substr(0, dot)) + "-quad.wav";
    writeWav(q, quad, sr);
    std::cout << "wrote " << out << " + " << q << " (" << preset << ", " << seconds << " s, kick "
              << e.totalHits(frond::HIT_KICK) << ", snare " << e.totalHits(frond::HIT_SNARE) << ", fractal "
              << e.totalHits(frond::HIT_FRACTAL) << ", peak " << peak << ")\n";
    return 0;
}
