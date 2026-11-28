// Turns a field recording into a seamless loop, once, at pack-making time (on the module's
// worker thread or in the desktop tool trip-pack). Playback then just wraps around.
//
//   1. resample to 48 kHz if needed
//   2. search the last searchSec before the end for the loop length L whose following xfade
//      seconds sound most like the first xfade seconds (level and brightness envelopes, 50 ms
//      blocks; when nothing matches within 2 dB, further back, up to 40 % of the recording),
//      then align it to the sample by cross-correlation
//   3. blend: loop[i] = a[i]·in(t) + a[L+i]·out(t) for the first X samples, a[i] after.
//      Playing loop[L-1] -> loop[0] is a[L-1] -> a[L] (exactly continuous), and over the next X
//      samples the sound moves from "after the end" to "the start".
//      The curve adapts to how alike the two ends are (correlation ρ): equal-power for unrelated
//      ends (most field recordings), equal-gain for correlated ones (hum, drones), so the seam
//      neither dips nor bumps.
//
// Allocates and works on whole recordings: never on the audio thread.
#pragma once

#include <cstdint>
#include <string>

#include "trip/Wav.h"

namespace trip {

constexpr int kRate = 48000;  // loops are always 48 kHz

struct LoopParams {
    double maxSec = 0.0;     // longest loop; 0 = as long as the recording allows
    double xfadeSec = 4.0;   // crossfade length (clamped to a third of the recording)
    double searchSec = 10.0; // how far before the end to look for the best loop point
};

struct LoopReport {
    int64_t length = 0;       // loop length in frames (48 kHz)
    int64_t xfade = 0;        // crossfade in frames
    float correlation = 0.0f; // ρ of the two ends, 0..1 (0 = unrelated)
    float levelDiffDb = 0.0f; // level of the tail minus level of the head, over the crossfade
    float movedSec = 0.0f;    // how far the search moved the end from the longest possible
};

// Resamples to 48 kHz (cubic), in place. No-op when already 48 kHz.
void resampleTo48k(Audio& a);

// Builds the loop from src (any rate; resampled first). False + error if src is too short (< 3 s).
bool buildLoop(Audio src, const LoopParams& params, Audio& loop, LoopReport& report, std::string& error);

}  // namespace trip
