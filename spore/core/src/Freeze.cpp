#include "spore/Freeze.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <memory>

namespace spore {

std::vector<Track> frozenTracks(const float* freq, const float* amp, const float* bw, float seconds) {
    std::vector<Track> tracks;
    for (int l = 0; l < kLanes; ++l) {
        if (!(amp[l] > 0.0f) || !(freq[l] > 0.0f)) continue;
        Track t;
        t.time = { 0.0f, seconds };
        t.freq = { freq[l], freq[l] };
        t.amp = { amp[l], amp[l] };
        t.bw = { bw[l], bw[l] };
        tracks.push_back(std::move(t));
    }
    return tracks;
}

void renderSteady(const Map& map, Settings s, float seconds, float tail, float sampleRate, std::vector<float>& left,
                  std::vector<float>& right) {
    s.hold = false;
    s.pulses = false;
    s.loop = Loop::On;
    s.quad = false;
    s.level = 0.4f;  // well below the clipper; normalised below
    s.drive = 0.0f;
    auto e = std::make_unique<Engine>();  // ~80 KB: not on the stack
    e->prepare(sampleRate);
    e->set(s);
    e->setMap(&map);
    const int total = int((seconds + tail) * sampleRate), gateOff = int(seconds * sampleRate), block = 256;
    left.assign(size_t(total), 0.0f);
    right.assign(size_t(total), 0.0f);
    std::vector<float> r3(block), r4(block);
    for (int pos = 0; pos < total; pos += block) {
        const int n = std::min(block, total - pos);
        e->gate(pos < gateOff);
        float* out[4] = { &left[size_t(pos)], &right[size_t(pos)], r3.data(), r4.data() };
        e->render(out, n);
    }
    float peak = 0.0f;
    for (size_t i = 0; i < left.size(); ++i) peak = std::max({ peak, std::fabs(left[i]), std::fabs(right[i]) });
    if (peak > 1e-6f) {
        const float g = 0.89f / peak;
        for (size_t i = 0; i < left.size(); ++i) {
            left[i] *= g;
            right[i] *= g;
        }
    }
}

}  // namespace spore
