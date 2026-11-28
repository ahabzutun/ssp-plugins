// trip-pack: builds a Trip pack from field recordings on the desktop (the same loop builder the
// module's pack maker will use, so both make identical loops).
//
//   trip-pack <pack-dir> <recording.wav>... [--max <s>] [--xfade <s>] [--seed <n>]
//
// Up to 16 recordings, in grid order (row by row, top left first). Writes
// <pack-dir>/loops/NN.wav and <pack-dir>/pack.trip; copy the folder to /media/BOOT/trip/packs/.
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#include "trip/LoopBuilder.h"
#include "trip/Pack.h"

namespace fs = std::filesystem;

int main(int argc, char** argv) {
    std::string dir;
    std::vector<std::string> files;
    trip::LoopParams params;
    uint32_t seed = 1;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--max" && i + 1 < argc) params.maxSec = std::atof(argv[++i]);
        else if (a == "--xfade" && i + 1 < argc) params.xfadeSec = std::atof(argv[++i]);
        else if (a == "--seed" && i + 1 < argc) seed = uint32_t(std::atoi(argv[++i]));
        else if (dir.empty()) dir = a;
        else files.push_back(a);
    }
    if (dir.empty() || files.empty()) {
        std::cerr << "usage: trip-pack <pack-dir> <recording.wav>... [--max <s>] [--xfade <s>] [--seed <n>]\n"
                     "  up to 16 recordings, grid order row by row; --max 0 (default) keeps whole recordings\n";
        return 1;
    }
    if (files.size() > size_t(trip::kSlots)) {
        std::cerr << "only 16 slots: using the first 16 recordings\n";
        files.resize(trip::kSlots);
    }
    std::error_code ec;
    fs::create_directories(fs::path(dir) / "loops", ec);
    if (ec) {
        std::cerr << "cannot create " << dir << "/loops: " << ec.message() << "\n";
        return 1;
    }

    trip::Pack pack;
    pack.seed = seed;
    for (int s = 0; s < trip::kSlots; ++s) pack.slots[size_t(s)].angle = trip::defaultAngle(s);

    std::printf("slot  loop (min)  xfade  corr  tail-head dB  moved (s)  file\n");
    int built = 0;
    for (size_t k = 0; k < files.size(); ++k) {
        std::string error;
        trip::Audio src, loop;
        if (!trip::loadWavFile(files[k], src, error)) {
            std::printf("%4zu  skipped: %s (%s)\n", k + 1, error.c_str(), files[k].c_str());
            continue;
        }
        trip::LoopReport rep;
        if (!trip::buildLoop(std::move(src), params, loop, rep, error)) {
            std::printf("%4zu  skipped: %s (%s)\n", k + 1, error.c_str(), files[k].c_str());
            continue;
        }
        char name[32];
        std::snprintf(name, sizeof name, "loops/%02zu.wav", k + 1);
        if (!trip::writeWav16((fs::path(dir) / name).string(), loop, error)) {
            std::cerr << error << "\n";
            return 1;
        }
        trip::PackSlot& slot = pack.slots[k];
        slot.loop = name;
        slot.source = fs::absolute(files[k]).string();
        slot.length = params.maxSec;
        slot.xfade = double(rep.xfade) / trip::kRate;
        std::printf("%4zu  %10.2f  %5.1f  %4.2f  %12.1f  %9.1f  %s\n", k + 1, double(rep.length) / trip::kRate / 60.0,
                    double(rep.xfade) / trip::kRate, double(rep.correlation), double(rep.levelDiffDb),
                    double(rep.movedSec), fs::path(files[k]).filename().string().c_str());
        ++built;
    }
    std::string error;
    if (!trip::writePack(dir, pack, error)) {
        std::cerr << error << "\n";
        return 1;
    }
    std::printf("wrote %s/pack.trip (%d loops)\n", dir.c_str(), built);
    return built > 0 ? 0 : 1;
}
