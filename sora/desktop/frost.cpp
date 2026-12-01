// sora-frost: make a frost from any WAV - what the module's SAVE writes and its LOAD reads.
// The sound is analysed the way Sora captures (averaging --frames frames from --from seconds on),
// and the frozen layer is played for --seconds into a mono WAV (24-bit). Loading that file into
// Sora captures the same layer again, at any FFT size.
//   sora-frost [--size N] [--overlap O] [--frames K] [--from S] [--seconds S] <in.wav> <out.wav>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "sora/Spectral.h"

int main(int argc, char** argv) {
    sora::SpectralConfig cfg;
    int frames = 16;
    double from = 0.0, seconds = 6.0;
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto val = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::cerr << a << " needs a value\n";
                std::exit(1);
            }
            return argv[++i];
        };
        if (a == "--size") cfg.size = std::atoi(val());
        else if (a == "--overlap") cfg.overlap = std::atoi(val());
        else if (a == "--frames") frames = std::atoi(val());
        else if (a == "--from") from = std::atof(val());
        else if (a == "--seconds") seconds = std::atof(val());
        else files.push_back(a);
    }
    if (files.size() != 2) {
        std::cerr << "usage: sora-frost [--size N] [--overlap O] [--frames K] [--from S] [--seconds S] <in.wav> <out.wav>\n";
        return 1;
    }
    std::vector<float> x;
    float sr = 48000.0f;
    std::string err;
    if (!ahz::loadWavMono(files[0], x, sr, err, 600.0f)) {
        std::cerr << files[0] << ": " << err << "\n";
        return 1;
    }
    const size_t skip = std::min(x.size(), size_t(from * double(sr)));
    x.erase(x.begin(), x.begin() + long(skip));
    sora::Spectral s;
    if (!s.prepare(sr, cfg)) {
        std::cerr << "bad size / overlap\n";
        return 1;
    }
    if (x.empty() || !s.captureAudio(0, 0, x.data(), int(x.size()), frames)) {
        std::cerr << files[0] << ": nothing to capture\n";
        return 1;
    }
    std::vector<float> out(static_cast<size_t>(seconds * double(sr)));
    s.renderLayer(0, 0, out.data(), int(out.size()));
    if (!ahz::writeWavMono(files[1], out, int(sr), ahz::WavFormat::Pcm24, err, true)) {
        std::cerr << err << "\n";
        return 1;
    }
    std::printf("%s: %d partials (significant), %.1f s at N %d / %d\n", files[1].c_str(), s.layerPartials(0, 0),
                double(out.size()) / double(sr), cfg.size, cfg.overlap);
    return 0;
}
