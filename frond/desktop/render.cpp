// Offline renderer: runs the engine on an internal clock and writes WAVs, so engine changes can be
// heard without the module.
//   frond-render <seconds> <out.wav> [preset] [bpm] [seed]
// Writes <out.wav> (stereo fold) and <out>-quad.wav (4 channels: FL FR RL RR).
// Presets: default, sparse, dense, rush, drag, grid, leaves, wide, fast; grown, wander, wild, homing; clusters, clumps, strewn, storm, sparse2;
// contagion, lineage, swarm; seasons, weather, squall; dynamic, tuned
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

#include "ahz/Wav.h"
#include "frond/Engine.h"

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
    // grown rhythm (Frond 2, milestone 1)
    if (p == "grown") { s.growth = 2.0f; s.gravity = 0.4f; s.offGrid = 0.3f; return true; }
    if (p == "wander") { s.growth = 3.0f; s.gravity = 0.1f; s.offGrid = 0.6f; s.density = 0.6f; return true; }
    if (p == "wild") { s.growth = 6.0f; s.gravity = 0.0f; s.offGrid = 1.0f; s.density = 0.7f; s.branch = 0.7f; return true; }
    // clusters and gestures (Frond 2)
    if (p == "clusters") { s.form = FORM_CLUSTERS; s.clusterRate = 8.0f; s.clump = 0.5f; s.shape = SHAPE_MIXED; return true; }
    if (p == "clumps") { s.form = FORM_CLUSTERS; s.clusterRate = 10.0f; s.clump = 0.9f; s.shape = SHAPE_BOUNCE; s.span = 6.0f; return true; }
    if (p == "strewn") { s.form = FORM_CLUSTERS; s.clusterRate = 6.0f; s.clump = 0.1f; s.offGrid = 1.0f; s.shape = SHAPE_SCATTER; return true; }
    if (p == "storm") { s.form = FORM_CLUSTERS; s.clusterRate = 16.0f; s.clump = 0.7f; s.shape = SHAPE_MIXED; s.depth = 5; s.span = 3.0f; return true; }
    // cascades: bursts seeding bursts, paid from the pool
    if (p == "contagion") { s.form = FORM_CLUSTERS; s.clusterRate = 6.0f; s.clump = 0.5f; s.shape = SHAPE_MIXED; s.span = 6.0f; s.cascade = 0.7f; s.energy = 0.5f; s.refill = 0.25f; s.generations = 3; s.mutation = 0.6f; return true; }
    if (p == "lineage") { s.form = FORM_CLUSTERS; s.clusterRate = 5.0f; s.clump = 0.4f; s.shape = SHAPE_TREE; s.span = 8.0f; s.cascade = 0.5f; s.energy = 0.6f; s.refill = 0.4f; s.generations = 3; s.mutation = 0.1f; return true; }
    if (p == "swarm") { s.form = FORM_CLUSTERS; s.clusterRate = 10.0f; s.clump = 0.7f; s.shape = SHAPE_MIXED; s.span = 4.0f; s.cascade = 1.0f; s.energy = 1.0f; s.refill = 0.15f; s.generations = 4; s.mutation = 0.3f; return true; }
    // evolve: drift and phrases (render 128 s = 64 bars at 120)
    if (p == "seasons") { s.growth = 2.0f; s.gravity = 0.4f; s.offGrid = 0.4f; s.shape = SHAPE_MIXED; s.span = 6.0f; s.cascade = 0.3f; s.mutation = 0.3f; s.evolve = 0.4f; s.arc = 0.9f; s.phraseBars = 16; return true; }
    if (p == "weather") { s.form = FORM_CLUSTERS; s.clusterRate = 7.0f; s.clump = 0.5f; s.shape = SHAPE_MIXED; s.span = 6.0f; s.cascade = 0.4f; s.refill = 0.3f; s.mutation = 0.4f; s.evolve = 0.6f; s.arc = 0.7f; s.phraseBars = 8; return true; }
    if (p == "squall") { s.form = FORM_CLUSTERS; s.clusterRate = 10.0f; s.clump = 0.7f; s.shape = SHAPE_MIXED; s.span = 4.0f; s.cascade = 0.5f; s.mutation = 0.5f; s.evolve = 1.0f; s.driftRate = 2.0f; s.arc = 1.0f; s.phraseBars = 4; return true; }
    // dynamics and the kit
    if (p == "dynamic") { s.growth = 2.0f; s.offGrid = 0.4f; s.shape = SHAPE_MIXED; s.span = 6.0f; s.cascade = 0.3f; s.accent = 1.0f; s.ghosts = 0.5f; s.contour = 1.0f; s.velTone = 0.8f; s.kick.velRange = 0.3f; s.snare.velRange = 0.3f; return true; }
    if (p == "tuned") { s.form = FORM_CLUSTERS; s.clusterRate = 7.0f; s.shape = SHAPE_MIXED; s.span = 6.0f; s.cascade = 0.4f; s.mutation = 0.4f; s.accent = 0.8f; s.contour = 0.8f; s.velTone = 0.7f; s.kitTune = -3.0f; s.kitDrift = 0.8f; s.evolve = 0.4f; s.slots[0].cutoff = 0.55f; s.slots[1].cutoff = 0.75f; s.slots[1].reso = 0.35f; s.slots[3].ftype = 1; s.slots[3].cutoff = 0.6f; s.slots[3].reso = 0.6f; s.slots[4].ftype = 2; s.slots[4].cutoff = 0.65f; return true; }
    if (p == "sparse2") { s.form = FORM_CLUSTERS; s.clusterRate = 4.0f; s.clump = 0.6f; s.shape = SHAPE_MIXED; s.span = 8.0f; s.offGrid = 0.7f; return true; }
    if (p == "homing") { s.growth = 4.0f; s.gravity = 0.85f; s.offGrid = 0.4f; return true; }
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
    std::string werr;
    ahz::writeWav(out, stereo, sr, ahz::WavFormat::Float32, werr);
    std::string q = out;
    const auto dot = q.rfind(".wav");
    q = (dot == std::string::npos ? q : q.substr(0, dot)) + "-quad.wav";
    ahz::writeWav(q, quad, sr, ahz::WavFormat::Float32, werr);
    std::cout << "wrote " << out << " + " << q << " (" << preset << ", " << seconds << " s, kick "
              << e.totalHits(frond::HIT_KICK) << ", snare " << e.totalHits(frond::HIT_SNARE) << ", fractal "
              << e.totalHits(frond::HIT_FRACTAL) << ", peak " << peak << ")\n";
    return 0;
}
