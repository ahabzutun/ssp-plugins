// Frond kits: folders of WAVs, the same format as Surge (kette::loadKit): a file whose name starts
// with 1-8 goes to that slot. Frond's slots: 1 kick, 2 snare, 3-8 fractal sources.
//
// Reads and writes files and allocates: worker threads only, never the audio thread.
#pragma once

#include <array>
#include <functional>
#include <string>
#include <vector>

#include "frond/Engine.h"

namespace frond {

// Surge's kit maker sorts hits as 1 kick 2 rim 3 snare 4 clap 5 perc 6 tom 7 hat 8 open hat.
// Frond slot i takes Surge box kFromSurgeBox[i]: kick and snare first, the rest in Surge's order.
constexpr int kFromSurgeBox[kSlots] = { 0, 2, 1, 3, 4, 5, 6, 7 };

struct CopyPlan {
    std::string from;  // file name in the Surge kit
    std::string to;    // file name in the Frond kit ("<slot>-<rest of the name>")
};
// Which files to copy, and under which names, to turn a Surge kit into a Frond kit.
std::vector<CopyPlan> planSurgeImport(const std::vector<std::string>& surgeFileNames);

// "Chop to micro": cuts very short hits (5..60 ms) from the attacks in the given WAVs and writes
// them as slots 3-8 of outDir: slot 3 the longest and loudest, slot 8 the shortest (deeper burst
// levels play the higher slots, so they get the smaller grains). Few attacks: the rest come from
// evenly spaced loud places.
constexpr int kMicroHits = kFractalSlots;
struct MicroResult {
    bool ok = false;
    std::string error;
    int hits = 0;
    std::array<std::string, kMicroHits> names;  // file names written (slots 3..8)
    int candidates = 0;
};
using KitProgress = std::function<void(float, const std::string&)>;
MicroResult microChop(const std::vector<std::string>& files, const std::string& outDir,
                      const KitProgress& progress = {});
float microLengthMs(int i);  // i = 0..5 -> 60 .. 5 ms

// Small file helpers (no std::filesystem: not in every SSP toolchain).
bool makeDirs(const std::string& dir);
bool writeWav(const std::string& path, const std::vector<float>& mono, float sampleRate);
bool copyFile(const std::string& from, const std::string& to);

}  // namespace frond
