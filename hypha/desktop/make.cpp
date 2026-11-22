// schwarm-make: the SSP's pack maker on the desktop (same code as on the module).
//   schwarm-make <pack-folder> <file.wav> [<file.wav> ...] [--fragments 128] [--name NAME]
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "schwarm/PackMaker.h"

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: schwarm-make <pack-folder> <file.wav> [...] [--fragments N] [--name NAME]\n");
        return 1;
    }
    schwarm::MakeSettings s;
    std::vector<std::string> files;
    for (int a = 2; a < argc; ++a) {
        const std::string arg = argv[a];
        if (arg == "--fragments" && a + 1 < argc) s.fragments = std::atoi(argv[++a]);
        else if (arg == "--name" && a + 1 < argc) s.name = argv[++a];
        else files.push_back(arg);
    }
    const auto r = schwarm::buildPack(files, argv[1], s, [](float p, const std::string& what) {
        std::fprintf(stderr, "%3d%%  %s\n", int(p * 100.0f + 0.5f), what.c_str());
    });
    if (!r.error.empty()) std::fprintf(stderr, "%s", r.error.c_str());
    if (!r.ok) return 1;
    std::printf("%s: %d fragments, %.1f s from %d source(s)\n", argv[1], r.fragments, r.seconds, r.sources);
    return 0;
}
