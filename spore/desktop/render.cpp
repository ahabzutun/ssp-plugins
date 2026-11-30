// Offline renderer: plays a map with the gate held, writes a 4-channel (quad) or 2-channel float WAV,
// so engine changes can be heard without the module.
//   spore-render <seconds> <out.wav> [map.utu | harmonic] [key=value ...]
// keys: gate (seconds held, default seconds - 2), pitch, time, position, tilt, oddeven, count,
//       stretch, loop (0 off, 1 on, 2 gate), slew, skew, noise, attack, decay, spread, lpg (0/1),
//       field (0 rotate, 1 orbit, 2 drift, 3 wave), speed, theta, scale, home (0 ring, 1 line,
//       2 grid, 3 cluster, 4 random), distance, doppler, air, level, drive, quad (0/1), seed,
//       pulses (0/1), amount, center, width, pulserate (Hz, default 8), mod (0 FM, 1 ring), ratio, index, shimmer, hold (0/1), freeze (0/1),
//       filter (0 off, 1 lowpass, 2 highpass, 3 bandpass), cutoff (octaves), slope (dB/oct), reso,
//       image, formant (oct), shift, contrast, blur, chord, chordtype (0-15), chordmode (0 snap, 1 split), root
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "spore/Engine.h"

static bool apply(spore::Settings& s, double& gateSeconds, double& pulseRate, const std::string& key, float v) {
    using namespace spore;
    if (key == "gate") gateSeconds = v;
    else if (key == "pitch") s.pitch = v;
    else if (key == "time") s.time = v;
    else if (key == "position") s.position = v;
    else if (key == "tilt") s.tilt = v;
    else if (key == "oddeven") s.oddEven = v;
    else if (key == "count") s.count = int(v);
    else if (key == "stretch") s.stretch = v;
    else if (key == "loop") s.loop = Loop(int(v));
    else if (key == "slew") s.slew = v;
    else if (key == "skew") s.skew = v;
    else if (key == "noise") s.noise = v;
    else if (key == "attack") s.attack = v;
    else if (key == "decay") s.decay = v;
    else if (key == "spread") s.spread = v;
    else if (key == "lpg") s.lpg = v != 0.0f;
    else if (key == "field") s.field = Field(int(v));
    else if (key == "speed") s.speed = v;
    else if (key == "theta") s.theta = v;
    else if (key == "scale") s.scale = v;
    else if (key == "home") s.home = Home(int(v));
    else if (key == "distance") s.distance = v;
    else if (key == "doppler") s.doppler = v;
    else if (key == "air") s.air = v;
    else if (key == "level") s.level = v;
    else if (key == "drive") s.drive = v;
    else if (key == "quad") s.quad = v != 0.0f;
    else if (key == "seed") s.seed = uint32_t(v);
    else if (key == "pulses") s.pulses = v != 0.0f;
    else if (key == "amount") s.pulseAmount = v;
    else if (key == "center") s.pulseCenter = v;
    else if (key == "width") s.pulseWidth = v;
    else if (key == "pulserate") pulseRate = v;
    else if (key == "mod") s.mod = Mod(int(v));
    else if (key == "ratio") s.modRatio = v;
    else if (key == "index") s.modIndex = v;
    else if (key == "shimmer") s.shimmer = v;
    else if (key == "image") s.image = v;
    else if (key == "limiter") s.limiter = v != 0.0f;
    else if (key == "ceiling") s.ceilingDb = v;
    else if (key == "formant") s.formant = v;
    else if (key == "shift") s.shift = v;
    else if (key == "contrast") s.contrast = v;
    else if (key == "blur") s.blur = v;
    else if (key == "chord") s.chord = v;
    else if (key == "chordtype") s.chordType = int(v);
    else if (key == "chordmode") s.chordMode = ChordMode(int(v));
    else if (key == "root") s.chordRoot = int(v);
    else if (key == "filter") s.filter = Filter(int(v));
    else if (key == "cutoff") s.cutoff = v;
    else if (key == "slope") s.slope = v;
    else if (key == "reso") s.resonance = v;
    else if (key == "hold") s.hold = v != 0.0f;
    else if (key == "freeze") s.freeze = v != 0.0f;
    else return false;
    return true;
}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: spore-render <seconds> <out.wav> [map.utu | harmonic] [key=value ...]\n";
        return 1;
    }
    const int sr = 48000;
    const double seconds = std::atof(argv[1]);
    double gateSeconds = std::max(0.0, seconds - 2.0), pulseRate = 8.0;
    spore::Settings s;
    spore::Map map;
    std::string source = argc > 3 ? argv[3] : "harmonic";
    if (source == "harmonic") {
        map = spore::makeHarmonicMap();
    } else {
        std::string error;
        if (!spore::loadUtu(source, map, error)) {
            std::cerr << "spore-render: " << error << "\n";
            return 1;
        }
    }
    for (int a = 4; a < argc; ++a) {
        const char* eq = std::strchr(argv[a], '=');
        if (!eq || !apply(s, gateSeconds, pulseRate, std::string(argv[a], size_t(eq - argv[a])), float(std::atof(eq + 1)))) {
            std::cerr << "spore-render: unknown option " << argv[a] << "\n";
            return 1;
        }
    }

    spore::Engine e;
    e.prepare(float(sr));
    e.set(s);
    e.setMap(&map);

    const int frames = int(seconds * sr), block = 128;
    std::vector<std::vector<float>> ch(4, std::vector<float>(size_t(frames)));
    float peak = 0.0f;
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min(block, frames - pos);
        e.gate(pos < gateSeconds * sr);
        if (int(pos * pulseRate / sr) != int((pos + n) * pulseRate / sr)) e.pulse();  // pulse clock (block-accurate)
        float* out[4] = {&ch[0][size_t(pos)], &ch[1][size_t(pos)], &ch[2][size_t(pos)], &ch[3][size_t(pos)]};
        e.render(out, n);
        for (const auto& c : ch)
            for (int i = 0; i < n; ++i) peak = std::max(peak, std::abs(c[size_t(pos + i)]));
    }
    if (!s.quad) ch.resize(2);
    std::string werr;
    ahz::writeWav(argv[2], ch, sr, ahz::WavFormat::Float32, werr);
    std::cout << "wrote " << argv[2] << " (" << seconds << " s, " << ch.size() << " ch, map '" << map.name
              << "', " << map.lanes << " lanes, " << map.duration() << " s, " << map.tracksDropped
              << " tracks dropped, peak " << peak << ")\n";
    return 0;
}
