// trip-pack: builds a Trip pack from field recordings on the desktop, with the same code as the
// module's MAKE view (core/PackMaker), so both make identical loops.
//
//   trip-pack <pack-dir> <recording.wav>... [--max <s>] [--xfade <s>] [--seed <n>]
//
// Up to 16 recordings, in grid order (row by row, top left first). Writes
// <pack-dir>/loops/NN.wav and <pack-dir>/pack.trip; copy the folder to /media/BOOT/trip/packs/
// (scripts/deploy-packs.sh does that).
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "trip/PackMaker.h"

int main(int argc, char** argv) {
    std::string dir;
    std::vector<std::string> files;
    trip::MakeOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--max" && i + 1 < argc) options.loop.maxSec = std::atof(argv[++i]);
        else if (a == "--xfade" && i + 1 < argc) options.loop.xfadeSec = std::atof(argv[++i]);
        else if (a == "--seed" && i + 1 < argc) options.seed = uint32_t(std::atoi(argv[++i]));
        else if (dir.empty()) dir = a;
        else files.push_back(a);
    }
    if (dir.empty() || files.empty()) {
        std::cerr << "usage: trip-pack <pack-dir> <recording.wav>... [--max <s>] [--xfade <s>] [--seed <n>]\n"
                     "  up to 16 recordings, grid order row by row; --max 0 (default) keeps whole recordings\n";
        return 1;
    }
    if (files.size() > size_t(trip::kSlots)) std::cerr << "only 16 slots: using the first 16 recordings\n";
    const trip::MakeResult r = trip::makePack(dir, files, options);
    std::printf("slot  loop (min)  xfade  corr  tail-head dB  moved (s)  file\n");
    for (size_t k = 0; k < std::min(files.size(), size_t(trip::kSlots)); ++k) {
        const auto& rep = r.reports[k];
        if (rep.length > 0)
            std::printf("%4zu  %10.2f  %5.1f  %4.2f  %12.1f  %9.1f  %s\n", k + 1, double(rep.length) / trip::kRate / 60.0,
                        double(rep.xfade) / trip::kRate, double(rep.correlation), double(rep.levelDiffDb),
                        double(rep.movedSec), files[k].c_str());
        else
            std::printf("%4zu  skipped: %s\n", k + 1, r.slotLines[k].c_str());
    }
    if (!r.ok) {
        std::cerr << r.error << "\n";
        return 1;
    }
    std::printf("wrote %s/pack.trip (%d loops)\n", dir.c_str(), r.loops);
    return 0;
}
