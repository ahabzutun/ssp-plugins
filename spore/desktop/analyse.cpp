// Makes a Spore map from a WAV on the desktop: the same analysis as the map maker on the module.
//   spore-analyse <in.wav> [out.utu] [key=value ...]
// keys: resolution (Hz, default 40), floor (dB, default -60), locut (Hz, 30), hicut (Hz, 16000),
//       min (shortest track in s, 0.03), seconds (longest input, 30)
// Default output: the WAV's name with .utu, next to it. Copy maps to /media/BOOT/spore/maps
// (scripts/deploy-maps.sh).
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

#include "spore/Analyse.h"

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: spore-analyse <in.wav> [out.utu] [resolution=40 floor=-60 locut=30 hicut=16000 min=0.03 seconds=30]\n";
        return 1;
    }
    const std::string in = argv[1];
    std::string out;
    spore::AnalyseSettings s;
    for (int a = 2; a < argc; ++a) {
        const char* eq = std::strchr(argv[a], '=');
        if (!eq) {
            out = argv[a];
            continue;
        }
        const std::string key(argv[a], size_t(eq - argv[a]));
        const float v = float(std::atof(eq + 1));
        if (key == "resolution") s.resolution = v;
        else if (key == "floor") s.floorDb = v;
        else if (key == "locut") s.loCut = v;
        else if (key == "hicut") s.hiCut = v;
        else if (key == "min") s.minTrackSeconds = v;
        else if (key == "seconds") s.maxSeconds = v;
        else {
            std::cerr << "spore-analyse: unknown option " << argv[a] << "\n";
            return 1;
        }
    }
    std::string name = in.substr(in.find_last_of("/\\") + 1);
    if (const size_t dot = name.find_last_of('.'); dot != std::string::npos) name.resize(dot);
    if (out.empty()) out = in.substr(0, in.find_last_of('.')) + ".utu";

    spore::Analysis an;
    std::string err;
    if (!spore::analyseWav(in, s, an, err)) {
        std::cerr << "spore-analyse: " << err << "\n";
        return 1;
    }
    if (!spore::writeUtu(out, an, name, s, err)) {
        std::cerr << "spore-analyse: " << err << "\n";
        return 1;
    }
    spore::Map m;
    spore::buildMap(an.tracks, an.fundamental, name, m, err);  // what Spore will make of it
    std::cout << "wrote " << out << ": " << an.tracks.size() << " tracks, " << m.lanes << " lanes, "
              << m.tracksDropped << " dropped, " << an.seconds << " s, fundamental " << an.fundamental << " Hz\n";
    return 0;
}
