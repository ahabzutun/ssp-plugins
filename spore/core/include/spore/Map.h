// Partial maps: what Spore plays. A map is up to 64 lanes x N frames; each frame holds per lane a
// frequency (Hz, as analysed), an amplitude (0..1, normalised so the loudest point of the map is 1)
// and a bandwidth / noisiness (0..1, Loris-style: 0 = pure sine, 1 = noise band).
//
// Maps come from .utu files (Vutu's export format, JSON: "p0".."pN" tracks, each with time / amp /
// freq / bw / phase breakpoint arrays, plus "fundamental"). Vutu tracks start and stop over time;
// loading packs them into 64 lanes (a track takes a lane that is free at its start time), then sorts
// the lanes low to high by their average frequency, so lane 0 is the lowest partial.
//
// Loading allocates and parses: never on the audio thread. The engine only reads a finished Map.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace spore {

constexpr int kLanes = 64;
constexpr float kMapFrameRate = 200.0f;  // frames per second after loading

struct Map {
    std::string name;
    float fundamental = 110.0f;  // Hz, the map's home pitch (Vutu "fundamental")
    int frames = 0;              // >= 2 once loaded
    int lanes = 0;               // lanes that carry anything (<= kLanes)
    int tracksDropped = 0;       // tracks that found no free lane (more than 64 at once)
    // frame-major: value(frame, lane) = v[frame * kLanes + lane]
    std::vector<float> freq, amp, bw;

    float duration() const { return frames > 1 ? float(frames - 1) / kMapFrameRate : 0.0f; }
    float f(int frame, int lane) const { return freq[size_t(frame) * kLanes + size_t(lane)]; }
    float a(int frame, int lane) const { return amp[size_t(frame) * kLanes + size_t(lane)]; }
    float b(int frame, int lane) const { return bw[size_t(frame) * kLanes + size_t(lane)]; }
};

// One partial track as breakpoints (seconds, Hz, linear amplitude, bandwidth 0..1).
struct Track {
    std::vector<float> time, freq, amp, bw;
};

// Packs tracks into lanes and resamples them to kMapFrameRate. Amplitudes are normalised to a peak
// of 1. Returns false (with error) when there is nothing to play.
bool buildMap(const std::vector<Track>& tracks, float fundamental, const std::string& name, Map& out,
              std::string& error);

// Parses .utu text (JSON) into a map.
bool parseUtu(const std::string& text, const std::string& name, Map& out, std::string& error);

// Reads and parses a .utu file; the map's name is the file name without folder and extension.
bool loadUtu(const std::string& path, Map& out, std::string& error);

// A built-in map so Spore sounds without a card: `partials` harmonics of `fundamental` with
// amplitudes 1/n, slowly breathing, a little noise on the upper ones, `seconds` long.
Map makeHarmonicMap(float fundamental = 110.0f, int partials = 48, float seconds = 4.0f);

}  // namespace spore
