// surge-make <kit-folder> <a.wav> [b.wav ...]: makes a kit the way the SSP does.
#include <cstdio>
#include <string>
#include <vector>

#include "kette/KitMaker.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <kit-folder> <a.wav> [b.wav ...]\n", argv[0]);
        return 2;
    }
    std::vector<std::string> files(argv + 2, argv + argc);
    const auto r = kette::buildKit(files, argv[1], [](float p, const std::string& what) {
        std::fprintf(stderr, "%3d%%  %s\n", int(p * 100), what.c_str());
    });
    if (!r.ok) {
        std::fprintf(stderr, "failed: %s\n", r.error.c_str());
        return 1;
    }
    std::printf("%s: %d hits chosen from %d, %d file(s)\n", argv[1], r.hits, r.candidates, r.sources);
    for (size_t b = 0; b < r.boxes.size(); ++b) std::printf("  %s\n", r.boxes[b].empty() ? "-" : r.boxes[b].c_str());
    std::printf("%s", r.error.c_str());
    return 0;
}
