// Offline renderer: runs Thrum over a WAV (or a built-in quad test loop) and writes a 4-channel
// float WAV (FL FR RL RR) plus a GR summary, so engine changes can be heard without the module.
//
//   thrum-render <in.wav | synth> <out.wav> [key=value ...]
//
// Mono files go to all four channels, stereo files to FL/FR and RL/RR, 4-channel files as they are.
// Keys: bands x1 x2 x3 | thr1..4 ratio1..4 atk1..4 rel1..4 mk1..4 lift1..4 range1..4 byp1..4 solo1..4
//       (band 1 = lowest) | in out mix link=ind|fr|lr|all amt detect=peak|rms knee range (all bands)
//       thr (offset) autorel block seconds (synth)
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "thrum/Compressor.h"

using Channels = std::vector<std::vector<float>>;

static bool readWav(const std::string& path, Channels& out, int& sr) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    auto u16 = [&](size_t p) { return uint32_t(d[p] | (d[p + 1] << 8)); };
    auto u32 = [&](size_t p) { return u16(p) | (u16(p + 2) << 16); };
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) || std::memcmp(d.data() + 8, "WAVE", 4)) return false;
    int fmt = 0, chans = 0, bits = 0;
    size_t p = 12;
    while (p + 8 <= d.size()) {
        const uint32_t len = u32(p + 4);
        const size_t body = p + 8;
        if (!std::memcmp(d.data() + p, "fmt ", 4)) {
            fmt = int(u16(body));
            chans = int(u16(body + 2));
            sr = int(u32(body + 4));
            bits = int(u16(body + 14));
            if (fmt == 0xFFFE) fmt = int(u16(body + 24));  // WAVE_FORMAT_EXTENSIBLE: sub-format
        } else if (!std::memcmp(d.data() + p, "data", 4) && chans > 0) {
            const int bytes = bits / 8;
            const size_t frames = std::min<size_t>(len, d.size() - body) / size_t(bytes * chans);
            out.assign(size_t(chans), std::vector<float>(frames));
            for (size_t i = 0; i < frames; ++i)
                for (int c = 0; c < chans; ++c) {
                    const uint8_t* s = &d[body + (i * size_t(chans) + size_t(c)) * size_t(bytes)];
                    float v = 0;
                    if (fmt == 3 && bits == 32) std::memcpy(&v, s, 4);
                    else if (bits == 16) v = float(int16_t(s[0] | (s[1] << 8))) / 32768.0f;
                    else if (bits == 24) v = float(int32_t((s[0] << 8) | (s[1] << 16) | (s[2] << 24)) >> 8) / 8388608.0f;
                    else if (bits == 32) v = float(int32_t(s[0] | (s[1] << 8) | (s[2] << 16) | (uint32_t(s[3]) << 24))) / 2147483648.0f;
                    out[size_t(c)][i] = v;
                }
            return true;
        }
        p = body + len + (len & 1);
    }
    return false;
}

static void writeWav(const std::string& path, const Channels& ch, int sr) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint16_t n = uint16_t(ch.size());
    const uint32_t frames = uint32_t(ch[0].size()), bytes = frames * n * 4;
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(3); u16(n); u32(uint32_t(sr)); u32(uint32_t(sr) * n * 4); u16(uint16_t(n * 4)); u16(32);
    f.write("data", 4); u32(bytes);
    for (uint32_t i = 0; i < frames; ++i)
        for (const auto& c : ch) f.write(reinterpret_cast<const char*>(&c[i]), 4);
}

// A quad test loop at 120 bpm: kick everywhere, a chord in front, hats and a clap in the rear.
static Channels synth(double seconds, int sr) {
    const size_t n = size_t(seconds * sr);
    Channels c(4, std::vector<float>(n, 0.0f));
    uint32_t r = 7;
    const double beat = 0.5;
    for (size_t i = 0; i < n; ++i) {
        const double t = double(i) / sr, tb = std::fmod(t, beat), t8 = std::fmod(t, beat / 2);
        r = r * 1664525u + 1013904223u;
        const float noise = float(r >> 8) / 8388608.0f - 1.0f;
        const float kick = float(0.9 * std::exp(-tb * 18) * std::sin(2 * M_PI * (45 * tb + 120 * (1 - std::exp(-tb * 30)) / 30)));
        const float hat = float(0.25 * std::exp(-t8 * 60)) * noise;
        const double tc = std::fmod(t + beat, 2 * beat);
        const float clap = tc < 0.2 ? float(0.4 * std::exp(-tc * 25)) * noise : 0.0f;
        const float chord = float(0.12 * (std::sin(2 * M_PI * 220 * t) + std::sin(2 * M_PI * 277.2 * t) + std::sin(2 * M_PI * 329.6 * t)));
        c[0][i] = kick + chord;
        c[1][i] = kick + 0.8f * chord;
        c[2][i] = kick * 0.7f + hat + clap;
        c[3][i] = kick * 0.7f + hat * 0.8f + clap;
    }
    return c;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: thrum-render <in.wav|synth> <out.wav> [key=value ...]\n";
        return 1;
    }
    thrum::Settings s;
    int block = 128;
    double seconds = 8.0;
    for (int a = 3; a < argc; ++a) {
        const std::string kv = argv[a];
        const size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        std::string k = kv.substr(0, eq);
        const std::string v = kv.substr(eq + 1);
        const float x = float(std::atof(v.c_str()));
        int band = -1;
        if (!k.empty() && k.back() >= '1' && k.back() <= '4' && k[0] != 'x') {
            band = k.back() - '1';
            k.pop_back();
        }
        auto& b = s.band[size_t(std::max(band, 0))];
        if (k == "bands") s.bands = int(x);
        else if (k == "x1" || k == "x2" || k == "x3") s.xover[size_t(k[1] - '1')] = x;
        else if (band >= 0 && k == "thr") b.thresholdDb = x;
        else if (k == "ratio") b.ratio = x;
        else if (k == "atk") b.attackMs = x;
        else if (k == "rel") b.releaseMs = x;
        else if (k == "mk") b.makeupDb = x;
        else if (k == "byp") b.bypass = x > 0.5f;
        else if (k == "solo") b.solo = x > 0.5f;
        else if (k == "lift") b.liftDb = x;
        else if (band >= 0 && k == "range") b.rangeDb = x;
        else if (k == "autorel") s.autoRelease = x;
        else if (k == "thr") s.thresholdOffsetDb = x;
        else if (k == "in") s.inputDb = x;
        else if (k == "out") s.outputDb = x;
        else if (k == "mix") s.mix = x;
        else if (k == "amt") s.linkAmount = x;
        else if (k == "knee") s.kneeDb = x;
        else if (k == "range") s.rangeDb = x;
        else if (k == "block") block = std::clamp(int(x), 1, 4096);
        else if (k == "seconds") seconds = x;
        else if (k == "detect") s.detect = v == "rms" ? thrum::Detect::Rms : thrum::Detect::Peak;
        else if (k == "link")
            s.link = v == "ind" ? thrum::Link::Independent
                   : v == "lr"  ? thrum::Link::LeftRight
                   : v == "all" ? thrum::Link::All
                                : thrum::Link::FrontRear;
        else std::cerr << "unknown key " << k << "\n";
    }

    Channels in;
    int sr = 48000;
    if (std::string(argv[1]) == "synth") {
        in = synth(seconds, sr);
    } else if (!readWav(argv[1], in, sr)) {
        std::cerr << "can't read " << argv[1] << " (PCM 16/24/32 or float WAV)\n";
        return 1;
    }
    Channels q(4);
    for (size_t c = 0; c < 4; ++c) q[c] = in[in.size() == 1 ? 0 : in.size() == 2 ? c % 2 : std::min(c, in.size() - 1)];

    thrum::Compressor comp;
    comp.prepare(float(sr));
    comp.set(s);
    const size_t n = q[0].size();
    double grSum[4] = {}, grMax[4] = {};
    size_t ticks = 0;
    for (size_t pos = 0; pos < n; pos += size_t(block)) {
        const int m = int(std::min(size_t(block), n - pos));
        float* ch[4] = { &q[0][pos], &q[1][pos], &q[2][pos], &q[3][pos] };
        comp.process(ch, m);
        for (int k = 0; k < comp.settings().bands; ++k) {
            const auto& g = comp.meters().grDb[size_t(k)];
            const double mx = *std::max_element(g.begin(), g.end());
            grSum[k] += mx;
            grMax[k] = std::max(grMax[k], mx);
        }
        ++ticks;
    }
    writeWav(argv[2], q, sr);
    std::printf("wrote %s (%.1f s, %d Hz, %d bands, tick %d samples)\n", argv[2], double(n) / sr, sr,
                comp.settings().bands, comp.tickLength());
    for (int k = 0; k < comp.settings().bands; ++k)
        std::printf("  band %d: GR mean %.1f dB, max %.1f dB\n", k + 1, grSum[k] / double(ticks), grMax[k]);
    return 0;
}
