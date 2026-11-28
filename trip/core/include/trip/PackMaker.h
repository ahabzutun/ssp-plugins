// Making a pack from recordings: the same code on the module (the MAKE view, on its own thread)
// and on the desktop (trip-pack), so both make identical loops.
//
//   <dir>/loops/NN.wav   one built loop per recording, in grid order (row by row)
//   <dir>/pack.trip      slots with default room positions (see Pack.h)
//
// Allocates and does file I/O: never on the audio thread. No std::filesystem (the SSP's
// compiler, GCC 8, keeps it in a separate library).
#pragma once

#include <array>
#include <atomic>
#include <string>
#include <vector>

#include "trip/LoopBuilder.h"
#include "trip/Pack.h"

namespace trip {

struct MakeResult {
    bool ok = false;      // pack.trip written and at least one loop
    int loops = 0;
    std::string error;    // why nothing was made
    std::array<std::string, kSlots> slotLines;  // per slot: what happened (for the screen / the CLI)
    std::array<LoopReport, kSlots> reports{};
};

struct MakeOptions {
    LoopParams loop;
    double maxReadSec = 0.0;  // read at most this much of each recording (0 = all); the module
                              // reads 8 minutes at most, so a long take can't fill the RAM
    uint32_t seed = 1;
};

// progress: 0..1 while working (any thread may read it); cancel: set to stop after the current loop.
MakeResult makePack(const std::string& dir, const std::vector<std::string>& recordings, const MakeOptions& options,
                    std::atomic<float>* progress = nullptr, std::atomic<bool>* cancel = nullptr);

// mkdir -p for one or two levels (no std::filesystem)
bool makeDirs(const std::string& path);

}  // namespace trip
