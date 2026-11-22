// Making a pack from audio files, on the SSP or the desktop (same steps as tools/schwarm-pack.py):
//   chop each file at strong rises in 5 ms loudness (fragments shared out by file length),
//   measure loudness, brightness, noisiness, length and pitch, place each fragment in the field
//   (brightness left -> right, noisiness bottom -> top), write audio.wav, fragments.txt, pack.txt.
//
// Reads and writes files and allocates a lot: run it on a worker thread, never on the audio thread.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace schwarm {

constexpr float kMakerMaxFileSeconds = 300.0f;  // longer files are read up to here
constexpr int kMakerMaxFiles = 32;

struct MakeSettings {
    int fragments = 128;  // 2..kMaxFragments (MYCEL: 128 chops)
    std::string name;    // shown on the SSP; empty = folder name
};

struct MakeResult {
    bool ok = false;
    std::string error;  // or, when ok, a note on skipped files
    int fragments = 0;
    float seconds = 0.0f;
    int sources = 0;
};

// progress: (0..1, what is happening). Called from the calling thread.
using MakeProgress = std::function<void(float, const std::string&)>;

MakeResult buildPack(const std::vector<std::string>& files, const std::string& outDir, const MakeSettings& settings,
                     const MakeProgress& progress = {});

// Length of a WAV file in seconds from its header (0 if unreadable). Reads only chunk headers.
double wavSeconds(const std::string& path);

}  // namespace schwarm
