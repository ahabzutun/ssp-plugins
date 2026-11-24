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

bool writeWav24(const std::string& path, const std::vector<float>& left, const std::vector<float>& right,
                float sampleRate, std::string& error) {
    const std::string tmp = path + ".part";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) {
            error = "cannot write " + path;
            return false;
        }
        auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
        auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
        const uint32_t frames = uint32_t(std::min(left.size(), right.size()));
        const uint32_t sr = uint32_t(sampleRate + 0.5f), bytes = frames * 2 * 3;
        f.write("RIFF", 4);
        u32(36 + bytes);
        f.write("WAVE", 4);
        f.write("fmt ", 4);
        u32(16);
        u16(1);  // PCM
        u16(2);
        u32(sr);
        u32(sr * 6);
        u16(6);
        u16(24);
        f.write("data", 4);
        u32(bytes);
        std::vector<char> buf(size_t(frames) * 6);
        for (uint32_t i = 0; i < frames; ++i)
            for (int c = 0; c < 2; ++c) {
                const float v = std::clamp(c == 0 ? left[i] : right[i], -1.0f, 1.0f);
                const int32_t q = int32_t(std::lround(v * 8388607.0f));
                char* p = &buf[size_t(i) * 6 + size_t(c) * 3];
                p[0] = char(q & 0xff);
                p[1] = char((q >> 8) & 0xff);
                p[2] = char((q >> 16) & 0xff);
            }
        f.write(buf.data(), std::streamsize(buf.size()));
        if (!f) {
            error = "write failed: " + path;
            return false;
        }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {
        error = "cannot rename to " + path;
        return false;
    }
    return true;
}

}  // namespace spore
