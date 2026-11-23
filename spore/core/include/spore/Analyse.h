// Analysis: a sound -> partial tracks -> a .utu file (the format Vutu writes, so Sumu and Spore
// both read it). Used by the map maker on the module and by the desktop tool spore-analyse, so
// both make the same maps.
//
// Method (sinusoidal modelling, McAulay-Quatieri style, simplified):
//   1. STFT with a Hann window; its length follows Resolution (closer partials need a longer
//      window), hop 256 samples at 48 kHz (~5 ms).
//   2. Peaks: local maxima above the floor (dB below the loudest peak of the whole sound),
//      frequency and amplitude refined by parabolic interpolation; at most 64 per frame, at
//      least Resolution Hz apart (loudest first).
//   3. Tracks: each peak continues the nearest track of the previous frame if it is close enough
//      (Drift), else starts a new one; tracks shorter than Min length are dropped. Each track
//      fades in and out over one hop.
//   4. Noisiness (bandwidth, 0..1): how much more energy sits around a peak than a pure sine of
//      the same amplitude would put there, smoothed along the track.
//   5. Fundamental: the mean pitch of the lowest track that carries at least 10 % of the
//      energy of the strongest one.
//
// Allocates and does file I/O: never on the audio thread.
#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

#include "spore/Map.h"

namespace spore {

struct AnalyseSettings {
    float resolution = 40.0f;      // Hz: partials closer than this are merged (sets the window)
    float floorDb = -60.0f;        // peaks quieter than this below the loudest are ignored
    float loCut = 30.0f;           // Hz
    float hiCut = 16000.0f;        // Hz
    float minTrackSeconds = 0.03f; // shorter tracks are dropped
    float maxSeconds = 30.0f;      // longer sounds are cut
    int maxPartials = 56;          // per frame; below 64 so fading tracks still fit in the lanes
};

struct Analysis {
    std::vector<Track> tracks;
    float fundamental = 110.0f;
    float seconds = 0.0f;
    float sampleRate = 48000.0f;
};

// progress(0..1) may return false to cancel (then analyse returns false with error "cancelled").
using Progress = std::function<bool(float)>;

bool analyse(const float* samples, size_t count, float sampleRate, const AnalyseSettings& settings, Analysis& out,
             std::string& error, const Progress& progress = {});

// Reads a WAV (any channel count, mixed to mono) and analyses it.
bool analyseWav(const std::string& path, const AnalyseSettings& settings, Analysis& out, std::string& error,
                const Progress& progress = {});

// .utu text of an analysis (JSON: "p0".."pN" with time / amp / freq / bw / phase arrays).
std::string utuText(const Analysis& a, const std::string& source, const AnalyseSettings& settings);
bool writeUtu(const std::string& path, const Analysis& a, const std::string& source, const AnalyseSettings& settings,
              std::string& error);

}  // namespace spore
