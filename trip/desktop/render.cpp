// trip-render: plays a pack through the engine offline and writes the four room channels (and a
// stereo fold-down), so engine changes can be heard without the module.
//
//   trip-render <pack-dir> <seconds> <out.wav> [options]
//     --path circle|walk|sweep|still   how the cursor moves (default circle: once around the grid)
//     --x v --y v                      cursor for --path still
//     --spread v --glide s --speed v --drift v --wander v --level v
//     --rotate hz --width v --rear v
//     --mode v --cutoff v --res v --drive v --nofilter
//     --seed n
//   trip-render <pack-dir> --seam <slot> <out.wav>   that slot alone, 8 s either side of its loop point
//
// Writes out.wav (4 channels: FL FR RL RR) and out-stereo.wav. The card is simulated as fast
// (the rings are filled every block), so this checks the sound, not the card.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "trip/Engine.h"
#include "trip/Pack.h"

static void usage() {
    std::cerr << "usage: trip-render <pack-dir> <seconds> <out.wav> [--path circle|walk|sweep|still] [--x v --y v]\n"
                 "         [--spread v] [--glide s] [--speed v] [--drift v] [--wander v] [--level v]\n"
                 "         [--rotate hz] [--width v] [--rear v] [--mode v] [--cutoff v] [--res v] [--drive v]\n"
                 "         [--nofilter] [--seed n]\n"
                 "         [--codec v] [--loss v] [--rate 0-4 (48/24/16/12/8k)] [--dmix v] [--degrade]\n"
                 "       trip-render <pack-dir> --seam <slot 1-16> <out.wav>\n";
}

int main(int argc, char** argv) {
    if (argc < 4) {
        usage();
        return 1;
    }
    const std::string dir = argv[1];
    trip::Pack pack;
    std::string error;
    if (!trip::readPack(dir, pack, error)) {
        std::cerr << error << "\n";
        return 1;
    }

    trip::Settings s;
    std::string path = "circle", out;
    double seconds = 0.0;
    int seam = 0;
    int i = 2;
    if (std::string(argv[2]) == "--seam") {
        seam = std::atoi(argv[3]);
        if (argc < 5 || seam < 1 || seam > trip::kSlots || pack.slots[size_t(seam - 1)].empty()) {
            std::cerr << "--seam needs a filled slot 1-16 and an output file\n";
            return 1;
        }
        out = argv[4];
        i = 5;
    } else {
        seconds = std::atof(argv[2]);
        out = argv[3];
        i = 4;
    }
    for (; i < argc; ++i) {
        const std::string a = argv[i];
        auto val = [&] { return i + 1 < argc ? float(std::atof(argv[++i])) : 0.0f; };
        if (a == "--path" && i + 1 < argc) path = argv[++i];
        else if (a == "--x") s.x = val();
        else if (a == "--y") s.y = val();
        else if (a == "--spread") s.spread = val();
        else if (a == "--glide") s.glide = val();
        else if (a == "--speed") s.speed = val();
        else if (a == "--drift") s.drift = val();
        else if (a == "--wander") s.wander = val();
        else if (a == "--level") s.level = val();
        else if (a == "--rotate") s.rotate = val();
        else if (a == "--width") s.width = val();
        else if (a == "--rear") s.rear = val();
        else if (a == "--mode") s.mode = val();
        else if (a == "--cutoff") s.cutoff = val();
        else if (a == "--res") s.res = val();
        else if (a == "--drive") s.drive = val();
        else if (a == "--nofilter") s.filterOn = false;
        else if (a == "--codec") s.degrade.on = true, s.degrade.codec = val();
        else if (a == "--loss") s.degrade.on = true, s.degrade.loss = val();
        else if (a == "--rate") s.degrade.on = true, s.degrade.rate = int(val());
        else if (a == "--dmix") s.degrade.on = true, s.degrade.mix = val();
        else if (a == "--degrade") s.degrade.on = true;
        else if (a == "--seed") s.seed = uint32_t(val());
        else {
            std::cerr << "unknown option " << a << "\n";
            usage();
            return 1;
        }
    }

    const int sr = 48000;
    trip::Engine e;
    e.prepare(float(sr));
    kette::Rng dice;
    dice.seed(pack.seed);

    double seamAt = 0.0;
    for (int k = 0; k < trip::kSlots; ++k) {
        const trip::PackSlot& slot = pack.slots[size_t(k)];
        if (slot.empty() || (seam && k != seam - 1)) continue;
        // start each loop somewhere else; for --seam 10 s before the loop point
        trip::FileLoopSource probe;
        if (!probe.open(dir + "/" + slot.loop, error)) {
            std::cerr << "slot " << k + 1 << ": " << error << "\n";
            continue;
        }
        const int64_t len = probe.frames();
        int64_t start = int64_t(dice.next() % uint32_t(len));
        if (seam) {
            start = std::max<int64_t>(0, len - 10 * sr);
            seamAt = double(len - start) / sr;
        }
        auto stream = trip::openSlot(dir, slot, start, error);
        if (!stream) {
            std::cerr << "slot " << k + 1 << ": " << error << "\n";
            continue;
        }
        e.offer(k, stream.release());
    }
    if (seam) {
        s.x = float((seam - 1) % 4) / 3.0f;
        s.y = float((seam - 1) / 4) / 3.0f;
        s.spread = 0.0f;
        s.glide = 0.0f;
        s.wander = 0.0f;
        s.drift = 0.0f;
        s.speed = 1.0f;
        path = "still";
        seconds = seamAt + 8.0;
    }

    const int frames = int(seconds * sr), block = 128;
    std::vector<std::vector<float>> outs(4, std::vector<float>(size_t(frames)));
    float* ptr[4];
    const auto t0 = std::chrono::steady_clock::now();
    double engineSec = 0.0;
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min(block, frames - pos);
        const double t = double(pos) / frames;  // 0..1 through the render
        if (path == "circle") {
            s.x = float(0.5 + 0.5 * std::cos(2.0 * M_PI * t));
            s.y = float(0.5 + 0.5 * std::sin(2.0 * M_PI * t));
        } else if (path == "sweep") {
            s.x = s.y = float(t);
        } else if (path == "walk") {  // snake through the cells, a stop at each
            const int cell = std::min(15, int(t * 16.0));
            const int row = cell / 4, col = row % 2 ? 3 - cell % 4 : cell % 4;
            s.x = float(col) / 3.0f;
            s.y = float(row) / 3.0f;
        }
        e.set(s);
        for (int c = 0; c < 4; ++c) ptr[c] = outs[size_t(c)].data() + pos;
        const auto a = std::chrono::steady_clock::now();
        e.render(ptr, n);
        engineSec += std::chrono::duration<double>(std::chrono::steady_clock::now() - a).count();
        e.service();
        e.collect();
    }
    const double wall = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    if (!ahz::writeWav(out, outs, sr, ahz::WavFormat::Float32, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    std::vector<std::vector<float>> stereo(2, std::vector<float>(size_t(frames)));
    float peak = 0.0f;
    for (int k = 0; k < frames; ++k) {
        stereo[0][size_t(k)] = 0.7071f * (outs[0][size_t(k)] + outs[2][size_t(k)]);
        stereo[1][size_t(k)] = 0.7071f * (outs[1][size_t(k)] + outs[3][size_t(k)]);
        for (int c = 0; c < 4; ++c) peak = std::max(peak, std::fabs(outs[size_t(c)][size_t(k)]));
    }
    std::string stereoPath = out;
    const size_t dot = stereoPath.rfind(".wav");
    stereoPath = (dot == std::string::npos ? stereoPath : stereoPath.substr(0, dot)) + "-stereo.wav";
    ahz::writeWav(stereoPath, stereo, sr, ahz::WavFormat::Float32, error);

    std::printf("wrote %s (4 ch) and %s, %.1f s, peak %.2f, underruns %u\n", out.c_str(), stereoPath.c_str(),
                seconds, double(peak), e.underruns());
    if (seam) std::printf("loop point at %.2f s\n", seamAt);
    std::printf("engine: %.1f %% of real time on this machine (wall %.1f s incl. card reads)\n",
                100.0 * engineSec / std::max(1e-9, seconds), wall);
    return 0;
}
