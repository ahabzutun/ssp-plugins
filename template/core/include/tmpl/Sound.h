// Tmpl's content: a "sound", one mono WAV under the module's sounds folder on the card. The
// template's example of what every module here has in some form (Surge kits, Hypha packs, Spore
// maps, Trip packs): content made on the module from WAVs, chosen in a browser, loaded on a worker
// thread and handed to the audio thread. Replace it with your module's own content.
//
// Plain C++17, no JUCE: the same code runs on the SSP and in the desktop tests.
#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tmpl {

constexpr float kSoundRate = 48000.0f;     // sounds are made at the SSP's rate
constexpr float kMaxSoundSeconds = 20.0f;  // longer sounds are cut (loading and making)
constexpr int kMakerMaxFiles = 16;

struct Sound {
    std::string name;  // file name without .wav
    std::string path;
    std::vector<float> audio;  // mono
    float sampleRate = kSoundRate;
    float seconds() const { return sampleRate > 0.0f ? float(audio.size()) / sampleRate : 0.0f; }
};

// Reads a WAV (any channel count, mixed to mono, at most kMaxSoundSeconds). Worker thread.
std::unique_ptr<Sound> loadSound(const std::string& path, std::string& error);

// Makes a sound from WAVs: each mixed to mono and resampled to kSoundRate, joined in order with
// 5 ms fades, cut at kMaxSoundSeconds, peak-normalised to -1 dBFS, written as 24-bit to outPath
// (atomically, the folder made if needed). Worker thread.
struct MakeResult {
    bool ok = false;
    std::string error;  // on failure; on success a note (files skipped, cut at 20 s) or empty
    int sources = 0;    // files used
    float seconds = 0;
};
using Progress = std::function<void(float done, const std::string& what)>;  // 0..1
MakeResult makeSound(const std::vector<std::string>& files, const std::string& outPath, const Progress& progress = {});

}  // namespace tmpl
