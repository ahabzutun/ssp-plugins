// A pack: fragments of audio, made by tools/schwarm-pack.py or on the module (PackMaker.h).
//
//   <pack>/audio.wav       all fragments back to back, mono (any rate / bit depth kette can read)
//   <pack>/fragments.txt   one line per fragment:
//                          start length source loud bright noisy len pitch homeX homeY
//                          (start, length in frames of audio.wav; features and home in 0..1)
//   <pack>/pack.txt        "name <text>", "source <file>" lines (informational)
//
// Loading allocates and reads files: never on the audio thread.
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace schwarm {

constexpr int kMaxFragments = 128;
constexpr int kFeatures = 5;  // loudness, brightness, noisiness, length, pitch
constexpr float kMaxPackSeconds = 180.0f;

struct Fragment {
    uint32_t start = 0;
    uint32_t length = 0;
    int source = 0;
    std::array<float, kFeatures> feat{};
    float homeX = 0.5f, homeY = 0.5f;
};

struct Pack {
    std::string name;
    std::string path;
    std::vector<float> audio;  // mono
    float sampleRate = 48000.0f;
    std::vector<Fragment> fragments;  // at most kMaxFragments
    std::vector<std::string> sources;
};

// Parses fragments.txt. Lines that do not fit the audio are skipped; returns false only
// when nothing usable is left.
bool parseFragments(const std::string& text, uint32_t audioFrames, std::vector<Fragment>& out, std::string& error);

std::unique_ptr<Pack> loadPack(const std::string& dir, std::string& error);

}  // namespace schwarm
