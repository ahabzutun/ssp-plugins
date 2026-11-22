// Making a kit from audio files, on the SSP or the desktop.
//
//   - a short file (up to kOneShotSeconds) is one hit, used whole
//   - a longer file is chopped at its attacks (strong rises in 5 ms loudness); each hit runs to
//     the next attack, at most kMaxHitSeconds, and its quiet tail is trimmed
//   - with more than 8 hits, the 8 that differ most (brightness, noisiness, length, decay) are
//     kept, preferring loud ones
//   - box order: one-shots alone keep the order they were picked in; otherwise low to high
//     (spectral centroid), so box 1 tends to be the kick and box 8 the hat
//   - written as 1-<name>.wav .. 8-<name>.wav (48 kHz float, each hit peaking at -1 dB)
//
// Reads and writes files and allocates: run it on a worker thread, never on the audio thread.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace kette {

constexpr float kOneShotSeconds = 1.5f;
constexpr float kMaxHitSeconds = 2.0f;
constexpr float kKitMakerMaxFileSeconds = 120.0f;  // longer files are read up to here
constexpr int kKitMakerMaxFiles = 32;

struct KitMakeResult {
    bool ok = false;
    std::string error;  // or, when ok, a note on skipped files
    int hits = 0;       // written (1..8)
    int candidates = 0; // found before choosing
    int sources = 0;    // files used
};

using KitMakeProgress = std::function<void(float, const std::string&)>;

KitMakeResult buildKit(const std::vector<std::string>& files, const std::string& outDir,
                       const KitMakeProgress& progress = {});

// Length of a WAV file in seconds from its header (0 if unreadable).
double wavFileSeconds(const std::string& path);

}  // namespace kette
