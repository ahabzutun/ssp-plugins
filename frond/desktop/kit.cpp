// frond-kit: makes Frond kits on the desktop with the same code the module uses.
//   frond-kit micro  <out-dir> <wav>... [--keep <kit-dir>]  grains for slots 3-8 (kick/snare from --keep)
//   frond-kit drums  <out-dir> <wav>...                     Surge's kit maker, reordered for Frond
//   frond-kit import <surge-kit-dir> <out-dir>              a Surge kit as a Frond kit
//   frond-kit starter <kits-dir>                            prints the starter kits from Frond's synths
#include <dirent.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "frond/Engine.h"
#include "frond/Kits.h"
#include "kette/Kit.h"
#include "kette/KitMaker.h"

using namespace frond;

static std::vector<std::string> listFiles(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = opendir(dir.c_str())) {
        while (dirent* e = readdir(d))
            if (e->d_name[0] != '.') out.push_back(e->d_name);
        closedir(d);
    }
    std::sort(out.begin(), out.end());
    return out;
}

static int importKit(const std::string& from, const std::string& to) {
    const auto plan = planSurgeImport(listFiles(from));
    if (plan.empty()) {
        std::cerr << "no kit files in " << from << "\n";
        return 1;
    }
    if (!makeDirs(to)) {
        std::cerr << "cannot make " << to << "\n";
        return 1;
    }
    for (const auto& p : plan) {
        if (!copyFile(from + "/" + p.from, to + "/" + p.to)) {
            std::cerr << "cannot copy " << p.from << "\n";
            return 1;
        }
        std::cout << "  " << p.to << "  <-  " << p.from << "\n";
    }
    return 0;
}

// Renders one slot through the engine (audition, centred) and writes it, trimmed and at -1 dB.
static bool print(Engine& e, Settings s, int slot, uint32_t fxKey, const std::string& path) {
    const int sr = 48000, n = sr;  // up to 1 s
    e.set(s);
    e.audition(slot, 1.0f, fxKey);
    std::array<std::vector<float>, OUT_COUNT> buf;
    float* ptrs[OUT_COUNT];
    for (int o = 0; o < OUT_COUNT; ++o) {
        buf[size_t(o)].assign(size_t(n), 0.0f);
        ptrs[o] = buf[size_t(o)].data();
    }
    e.render(ptrs, n);
    std::vector<float> x(buf[OUT_FRAC_FL]);
    float peak = 0.0f;
    size_t end = 0;
    for (size_t i = 0; i < x.size(); ++i) peak = std::max(peak, std::fabs(x[i]));
    for (size_t i = 0; i < x.size(); ++i)
        if (std::fabs(x[i]) > 0.001f * peak) end = i + 1;
    x.resize(std::max<size_t>(end, 64));
    if (peak > 0.0f)
        for (float& v : x) v *= 0.891f / peak;
    return writeWav(path, x, float(sr));
}

static int starter(const std::string& root) {
    // frond-printed: Frond's synths with one effect each, printed
    struct Print {
        Source src;
        float pitch, decay, ctrl;
        int fx;  // 0 none, 1 crush, 2 decimate, 3 drive, 4 filter
        const char* name;
    };
    const Print prints[kSlots] = {
        { SRC_KICK, -2.0f, 0.5f, 0.6f, 3, "kick driven" },  { SRC_SNARE, 0.0f, 0.25f, 0.4f, 1, "snare crushed" },
        { SRC_WEIER, 0.0f, 0.15f, 0.4f, 4, "weier filtered" }, { SRC_CHAOS, -5.0f, 0.12f, 0.7f, 2, "chaos decimated" },
        { SRC_CANTOR, 3.0f, 0.18f, 0.6f, 0, "cantor dust" },  { SRC_FOLD, 5.0f, 0.12f, 0.8f, 3, "fold driven" },
        { SRC_WEIER, 12.0f, 0.06f, 0.9f, 1, "weier glass" },  { SRC_CHAOS, 7.0f, 0.05f, 1.0f, 4, "chaos tick" },
    };
    const std::string dir = root + "/frond-printed";
    if (!makeDirs(dir)) return 1;
    Engine e;
    e.prepare(48000.0f);
    for (int i = 0; i < kSlots; ++i) {
        Settings s;
        auto& sl = s.slots[size_t(i)];
        sl = { prints[i].src, prints[i].pitch, prints[i].decay, prints[i].ctrl, 1.0f };
        s.crush = s.decimate = s.drive = s.filter = 0.0f;
        s.crushChance = s.decimateChance = s.driveChance = s.filterChance = 1.0f;
        s.depthLink = 0.0f;
        s.throwChance = 0.0f;
        switch (prints[i].fx) {
            case 1: s.crush = 0.7f; break;
            case 2: s.decimate = 0.6f; break;
            case 3: s.drive = 0.6f; break;
            case 4: s.filter = 0.8f; break;
            default: break;
        }
        const std::string name = std::to_string(i + 1) + "-" + prints[i].name + ".wav";
        if (!print(e, s, i, prints[i].fx ? 0x5EEDu + uint32_t(i) : 0u, dir + "/" + name)) return 1;
        std::cout << "  frond-printed/" << name << "\n";
    }

    // frond-grains: the default pattern rendered, then chopped to micro grains; kick and snare printed
    const std::string tmp = root + "/.self.wav";
    {
        Engine r;
        r.prepare(48000.0f);
        Settings s;
        s.depth = 5;
        s.branch = 0.8f;
        r.set(s);
        r.setSamplesPerStep(6000.0);
        r.setRunning(true);
        const int n = 48000 * 8;
        std::array<std::vector<float>, OUT_COUNT> buf;
        float* ptrs[OUT_COUNT];
        for (int o = 0; o < OUT_COUNT; ++o) {
            buf[size_t(o)].assign(size_t(n), 0.0f);
            ptrs[o] = buf[size_t(o)].data();
        }
        r.render(ptrs, n);
        std::vector<float> mono(static_cast<size_t>(n));
        for (size_t i = 0; i < mono.size(); ++i)
            mono[i] = buf[OUT_FRAC_FL][i] + buf[OUT_FRAC_FR][i] + buf[OUT_FRAC_RL][i] + buf[OUT_FRAC_RR][i];
        if (!writeWav(tmp, mono, 48000.0f)) return 1;
    }
    const std::string grains = root + "/frond-grains";
    const auto m = microChop({ tmp }, grains);
    std::remove(tmp.c_str());
    if (!m.ok) {
        std::cerr << "grains: " << m.error << "\n";
        return 1;
    }
    for (const char* f : { "1-kick driven.wav", "2-snare crushed.wav" }) copyFile(dir + "/" + f, grains + "/" + f);
    std::cout << "  frond-grains/ (" << m.hits << " grains from " << m.candidates << " attacks + kick, snare)\n";
    return 0;
}

int main(int argc, char** argv) {
    const std::string cmd = argc > 1 ? argv[1] : "";
    if (cmd == "import" && argc == 4) return importKit(argv[2], argv[3]);
    if (cmd == "starter" && argc == 3) return starter(argv[2]);
    if ((cmd == "micro" || cmd == "drums") && argc >= 4) {
        const std::string out = argv[2];
        std::vector<std::string> files;
        std::string keep;
        for (int i = 3; i < argc; ++i) {
            if (std::strcmp(argv[i], "--keep") == 0 && i + 1 < argc) keep = argv[++i];
            else files.push_back(argv[i]);
        }
        if (cmd == "micro") {
            const auto r = microChop(files, out, [](float, const std::string& w) { std::cout << "  " << w << "\n"; });
            if (!r.ok) {
                std::cerr << r.error << "\n";
                return 1;
            }
            if (!keep.empty()) {
                const auto names = listFiles(keep);
                const auto slots = kette::assignKitFiles(names);
                for (int s = 0; s < 2; ++s)
                    if (!slots[size_t(s)].empty()) copyFile(keep + "/" + slots[size_t(s)], out + "/" + slots[size_t(s)]);
            }
            std::cout << "made " << out << " (" << r.hits << " grains from " << r.candidates << " attacks)\n";
            return 0;
        }
        const std::string tmp = out + ".surge-tmp";
        const auto r = kette::buildKit(files, tmp);
        if (!r.ok) {
            std::cerr << r.error << "\n";
            return 1;
        }
        const int rc = importKit(tmp, out);
        for (const auto& f : listFiles(tmp)) std::remove((tmp + "/" + f).c_str());
        std::remove(tmp.c_str());
        return rc;
    }
    std::cerr << "usage:\n"
                 "  frond-kit micro  <out-dir> <wav>... [--keep <kit-dir>]\n"
                 "  frond-kit drums  <out-dir> <wav>...\n"
                 "  frond-kit import <surge-kit-dir> <out-dir>\n"
                 "  frond-kit starter <kits-dir>\n";
    return 1;
}
