// surge-render: runs a preset for N bars and writes a hit log (stdout) and a WAV.
// The sounds are throwaway test voices (sine kick, noise snare/hats, blips),
// just enough to hear what the chains do. Real samples come with kits (milestone 6).
//
// usage: surge-render <preset.kette> [bars=8] [bpm=170] [out.wav] [kit-folder]
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "kette/Engine.h"
#include "kette/Kit.h"
#include "kette/Preset.h"
#include "kette/TestVoices.h"

using namespace kette;

namespace {

constexpr int kRate = 48000;

void writeWav(const std::string& path, const std::vector<float>& mono) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = uint32_t(mono.size() * 2);
    f.write("RIFF", 4); u32(36 + bytes); f.write("WAVE", 4);
    f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(kRate); u32(kRate * 2); u16(2); u16(16);
    f.write("data", 4); u32(bytes);
    for (float s : mono) {
        const float c = std::tanh(s * 0.8f);
        u16(uint16_t(int16_t(c * 32000.0f)));
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: surge-render <preset.kette> [bars=8] [bpm=170] [out.wav] [kit-folder]\n";
        return 2;
    }
    std::ifstream pf(argv[1]);
    if (!pf) { std::cerr << "cannot open " << argv[1] << "\n"; return 1; }
    std::stringstream text;
    text << pf.rdbuf();

    Engine engine;
    if (auto err = parsePreset(text.str(), engine.graph, engine.globals); err.line) {
        std::cerr << argv[1] << ":" << err.line << ": " << err.message << "\n";
        return 1;
    }
    const int bars = argc > 2 ? std::atoi(argv[2]) : 8;
    const float bpm = argc > 3 ? std::atof(argv[3]) : 170.0f;
    const std::string wavPath = argc > 4 ? argv[4] : "";

    const int samplesPerStep = int(kRate * 60.0f / bpm / 4.0f);
    std::vector<float> mix;
    KitPlayer kit;
    kit.setSampleRate(float(kRate));
    std::unique_ptr<Kit> samples;
    if (argc > 5) {
        std::vector<std::string> names;
        for (const auto& e : std::filesystem::directory_iterator(argv[5]))
            if (e.is_regular_file()) names.push_back(e.path().filename().string());
        std::string log;
        samples = loadKit(argv[5], names, log);
        std::cerr << log;
        for (int b = 0; b < kBoxes; ++b)
            std::cerr << "box " << b + 1 << ": " << (samples->samples[b].empty() ? "(test sound)" : samples->samples[b].name) << "\n";
        kit.setKit(samples.get());
    }

    // Hit log: one block per bar, one lane per box ('X' loud, 'x' medium, '.' quiet hit, '-' none)
    std::array<std::string, kBoxes> lanes;
    Hit hits[kBoxes];
    for (int bar = 0; bar < bars; ++bar) {
        for (auto& l : lanes) l.assign(kSteps, '-');
        for (int s = 0; s < kSteps; ++s) {
            const int n = engine.step(hits);
            for (int i = 0; i < n; ++i) {
                const Hit& h = hits[i];
                lanes[h.box][s] = h.velocity > 0.75f ? 'X' : h.velocity > 0.4f ? 'x' : '.';
                kit.trigger(h.box, h.velocity);
            }
            if (!wavPath.empty())
                for (int i = 0; i < samplesPerStep; ++i) {
                    mix.push_back(kit.tick() * 0.6f);
                }
        }
        std::cout << "bar " << bar + 1 << "\n";
        for (int b = 0; b < kBoxes; ++b) std::cout << "  " << b + 1 << " |" << lanes[b] << "|\n";
    }
    if (!wavPath.empty()) {
        writeWav(wavPath, mix);
        std::cerr << "wrote " << wavPath << " (" << mix.size() / float(kRate) << " s)\n";
    }
    return 0;
}
