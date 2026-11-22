#include "schwarm/Pack.h"

#include <algorithm>
#include <fstream>
#include <sstream>

#include "kette/Kit.h"

namespace schwarm {

namespace {

std::string readFile(const std::string& path, bool& ok) {
    std::ifstream f(path);
    ok = bool(f);
    std::stringstream s;
    if (ok) s << f.rdbuf();
    return s.str();
}

float clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

}  // namespace

bool parseFragments(const std::string& text, uint32_t audioFrames, std::vector<Fragment>& out, std::string& error) {
    out.clear();
    std::istringstream in(text);
    std::string line;
    while (std::getline(in, line) && int(out.size()) < kMaxFragments) {
        const auto hash = line.find('#');
        if (hash != std::string::npos) line.erase(hash);
        std::istringstream ls(line);
        Fragment f;
        double start, length;
        if (!(ls >> start >> length >> f.source)) continue;
        bool ok = true;
        for (auto& v : f.feat) ok = ok && bool(ls >> v);
        ok = ok && bool(ls >> f.homeX >> f.homeY);
        if (!ok || start < 0 || length < 64) continue;
        if (start + length > double(audioFrames)) continue;
        f.start = uint32_t(start);
        f.length = uint32_t(length);
        for (auto& v : f.feat) v = clamp01(v);
        f.homeX = clamp01(f.homeX);
        f.homeY = clamp01(f.homeY);
        out.push_back(f);
    }
    if (out.empty()) {
        error = "no usable fragments";
        return false;
    }
    return true;
}

std::unique_ptr<Pack> loadPack(const std::string& dir, std::string& error) {
    auto pack = std::make_unique<Pack>();
    std::string clean = dir;
    while (clean.size() > 1 && clean.back() == '/') clean.pop_back();
    pack->path = clean;
    const auto slash = clean.find_last_of('/');
    pack->name = slash == std::string::npos ? clean : clean.substr(slash + 1);

    kette::Sample s;
    if (!kette::loadWav(clean + "/audio.wav", s, error, kMaxPackSeconds)) {
        error = "audio.wav: " + error;
        return nullptr;
    }
    pack->audio = std::move(s.data);
    pack->sampleRate = s.sampleRate;

    bool ok;
    const std::string frags = readFile(clean + "/fragments.txt", ok);
    if (!ok) {
        error = "fragments.txt missing";
        return nullptr;
    }
    if (!parseFragments(frags, uint32_t(pack->audio.size()), pack->fragments, error)) return nullptr;

    const std::string info = readFile(clean + "/pack.txt", ok);
    std::istringstream in(info);
    std::string line;
    while (std::getline(in, line)) {
        if (line.rfind("name ", 0) == 0) pack->name = line.substr(5);
        else if (line.rfind("source ", 0) == 0) pack->sources.push_back(line.substr(7));
    }
    return pack;
}

}  // namespace schwarm
