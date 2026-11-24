// Saving a frozen spectrum (the SAVE button): as a map, to load again from the maps browser, and as
// a WAV, to use in Spore's map maker or any other module (Hypha, Surge, GRID ...).
// Allocates and does file I/O: never on the audio thread.
#pragma once

#include <string>
#include <vector>

#include "spore/Engine.h"
#include "spore/Map.h"

namespace spore {

// The captured partials (64 each, from Engine::frozenSpectrum) as steady tracks `seconds` long.
std::vector<Track> frozenTracks(const float* freq, const float* amp, const float* bw, float seconds);

// Plays a (steady) map with these settings for `seconds` with the gate held, then lets it ring out
// for `tail` seconds. Stereo; the space, filter and modulation are heard as set, pulses and FREEZE
// are left out. The result is normalised to a peak of 0.89 (-1 dBFS).
void renderSteady(const Map& map, Settings settings, float seconds, float tail, float sampleRate,
                  std::vector<float>& left, std::vector<float>& right);

// 24-bit PCM stereo WAV. Written to <path>.part, then renamed.
bool writeWav24(const std::string& path, const std::vector<float>& left, const std::vector<float>& right,
                float sampleRate, std::string& error);

}  // namespace spore
