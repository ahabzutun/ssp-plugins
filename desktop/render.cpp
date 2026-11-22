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
#include "kette/Performer.h"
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

    Performer perf;
    perf.setSampleRate(float(kRate));
    Engine& engine = perf.engine;
    if (auto err = parsePreset(text.str(), engine.graph, engine.globals); err.line) {
        std::cerr << argv[1] << ":" << err.line << ": " << err.message << "\n";
        return 1;
    }
    const int bars = argc > 2 ? std::atoi(argv[2]) : 8;
    const float bpm = argc > 3 ? std::atof(argv[3]) : (engine.globals.bpm > 0.0f ? engine.globals.bpm : 170.0f);
    const std::string wavPath = argc > 4 ? argv[4] : "";

    const int samplesPerStep = int(kRate * 60.0f / bpm / 4.0f);
    std::vector<float> mix;
    KitPlayer& kit = perf.player;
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

    // Hit log: one block per bar (clock steps), one lane per box ('X' loud, 'x' medium, '.' quiet,
    // '-' none, a digit = that many sounds in the step: rolls); pauses are named under the lanes
    Performer::Frame f;
    for (int bar = 0; bar < bars; ++bar) {
        std::array<std::string, kBoxes> lanes;
        std::array<std::array<int, kSteps>, kBoxes> counts{};
        std::string pauseLane(kSteps, ' ');
        for (auto& l : lanes) l.assign(kSteps, '-');
        for (int s = 0; s < kSteps; ++s) {
            perf.clockTick();
            for (int i = 0; i < samplesPerStep; ++i) {
                perf.tick(f);
                for (int b = 0; b < kBoxes; ++b) {
                    if (!(f.fired & (1u << b))) continue;
                    const int c = ++counts[size_t(b)][size_t(s)];
                    lanes[size_t(b)][size_t(s)] = c > 1 ? char('0' + std::min(c, 9)) : f.vel[size_t(b)] > 0.75f ? 'X' : f.vel[size_t(b)] > 0.4f ? 'x' : '.';
                }
                if (perf.pauseShown() != PAUSE_NONE) pauseLane[size_t(s)] = pauseName(perf.pauseShown())[0];
                if (!wavPath.empty()) mix.push_back((f.mix + 0.5f * (f.wetL + f.wetR)) * 0.6f);
            }
        }
        std::cout << "bar " << bar + 1 << "\n";
        for (int b = 0; b < kBoxes; ++b) std::cout << "  " << b + 1 << " |" << lanes[size_t(b)] << "|\n";
        if (pauseLane.find_first_not_of(' ') != std::string::npos) std::cout << "  p |" << pauseLane << "|\n";
    }
    if (!wavPath.empty()) {
        writeWav(wavPath, mix);
        std::cerr << "wrote " << wavPath << " (" << mix.size() / float(kRate) << " s)\n";
    }
    return 0;
}
