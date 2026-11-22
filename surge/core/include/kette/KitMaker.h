// Making a kit from audio files, on the SSP or the desktop.
//
//   - a short file (up to kOneShotSeconds) is one hit, used whole; so is a longer one whose first
//     attack is its loudest and every later one at least 12 dB quieter (a kick with a long tail)
//   - other long files are chopped at their attacks (strong rises in 5 ms loudness); each hit
//     runs to the next attack, at most kMaxHitSeconds, and its quiet tail is trimmed
//   - every hit is measured (energy per band, noisiness, tonality, decay, bursts) and scored
//     against a drum role per box, as on a General MIDI kit (Surge's default notes):
//       1 kick  2 rim  3 snare  4 clap  5 perc  6 tom  7 closed hat  8 open hat / cymbal
//     each role takes the hit that sounds most like it (loud hits first); with 8 or more hits
//     every box is filled with the closest one left, and box 5 takes the hit least like the rest
//   - written as "<box>-<role> <name>.wav" (48 kHz float, each hit peaking at -1 dB)
//
// Reads and writes files and allocates: run it on a worker thread, never on the audio thread.
#pragma once

#include <array>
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
    std::array<std::string, 8> boxes;  // file name per box (without .wav), "" = empty
    int candidates = 0; // found before choosing
    int sources = 0;    // files used
};

using KitMakeProgress = std::function<void(float, const std::string&)>;

KitMakeResult buildKit(const std::vector<std::string>& files, const std::string& outDir,
                       const KitMakeProgress& progress = {});

// Length of a WAV file in seconds from its header (0 if unreadable).
double wavFileSeconds(const std::string& path);

}  // namespace kette
