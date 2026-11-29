// Offline renderer: runs the engine on an internal clock and writes a stereo float WAV, so you can
// listen to engine changes without the module.
//   tmpl-render <seconds> <out.wav> [bpm] [seed] [chance] [sound.wav]   (no sound: sine pings)
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "tmpl/Engine.h"
#include "tmpl/Sound.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::cerr << "usage: tmpl-render <seconds> <out.wav> [bpm] [seed] [chance] [sound.wav]\n";
        return 1;
    }
    const int sr = 48000;
    const double seconds = std::atof(argv[1]);
    const double bpm = argc > 3 ? std::atof(argv[3]) : 120.0;
    tmpl::Settings s;
    if (argc > 4) s.seed = uint32_t(std::atoi(argv[4]));
    if (argc > 5) s.chance = float(std::atof(argv[5]));

    tmpl::Engine e;
    e.prepare(float(sr));
    e.set(s);
    std::unique_ptr<tmpl::Sound> sound;
    if (argc > 6) {
        std::string err;
        sound = tmpl::loadSound(argv[6], err);
        if (!sound) {
            std::cerr << argv[6] << ": " << err << "\n";
            return 1;
        }
        e.setSound(sound.get());
    }

    const int frames = int(seconds * sr), block = 128;
    const double samplesPerStep = sr * 60.0 / bpm / 4.0;
    std::vector<float> outL(static_cast<size_t>(frames)), outR(static_cast<size_t>(frames));
    double nextStep = 0.0;
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min(block, frames - pos);
        int done = 0;
        while (done < n) {  // sample-accurate steps, as the plugin does
            const int until = nextStep < pos + n ? std::max(done, int(nextStep) - pos) : n;
            if (until > done) e.render(&outL[size_t(pos + done)], &outR[size_t(pos + done)], until - done);
            done = until;
            if (done < n) {
                e.step();
                nextStep += samplesPerStep;
            }
        }
    }
    std::string werr;
    ahz::writeWav(argv[2], { outL, outR }, sr, ahz::WavFormat::Float32, werr);
    std::cout << "wrote " << argv[2] << " (" << seconds << " s, " << e.hits() << " pings)\n";
    return 0;
}
