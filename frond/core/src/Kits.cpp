#include "frond/Kits.h"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>

#include "kette/Kit.h"

namespace frond {

namespace {

// a file's display name: no folder, no extension, no leading box number
std::string stem(const std::string& path) {
    std::string s = path.substr(path.find_last_of('/') == std::string::npos ? 0 : path.find_last_of('/') + 1);
    const auto dot = s.find_last_of('.');
    if (dot != std::string::npos) s.resize(dot);
    return s;
}

std::string withoutBoxNumber(const std::string& name) {
    size_t i = 0;
    if (i < name.size() && name[i] >= '1' && name[i] <= '8') {
        ++i;
        while (i < name.size() && (name[i] == '-' || name[i] == '_' || name[i] == ' ')) ++i;
        if (i == 1) return name;  // "1abc": not a box prefix
    }
    return name.substr(i);
}

std::string clean(std::string s) {
    for (char& c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '_' || c == ' ';
        if (!ok) c = '_';
    }
    while (!s.empty() && (s[0] == ' ' || s[0] == '-' || s[0] == '_' || (s[0] >= '0' && s[0] <= '9'))) s.erase(0, 1);
    if (s.size() > 20) s.resize(20);
    while (!s.empty() && s.back() == ' ') s.pop_back();
    return s.empty() ? "grain" : s;
}

void put32(std::ofstream& f, uint32_t v) {
    const uint8_t b[4] = { uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24) };
    f.write(reinterpret_cast<const char*>(b), 4);
}
void put16(std::ofstream& f, uint16_t v) {
    const uint8_t b[2] = { uint8_t(v), uint8_t(v >> 8) };
    f.write(reinterpret_cast<const char*>(b), 2);
}

struct Candidate {
    int file = 0;
    size_t at = 0;      // sample
    float score = 0.0f; // loudness at the attack
};

}  // namespace

std::vector<CopyPlan> planSurgeImport(const std::vector<std::string>& surgeFileNames) {
    const auto boxes = kette::assignKitFiles(surgeFileNames);
    std::vector<CopyPlan> plan;
    for (int slot = 0; slot < kSlots; ++slot) {
        const std::string& f = boxes[size_t(kFromSurgeBox[slot])];
        if (f.empty()) continue;
        std::string rest = withoutBoxNumber(f);
        plan.push_back({ f, std::to_string(slot + 1) + "-" + rest });
    }
    return plan;
}

float microLengthMs(int i) {
    // 60, 36.6, 22.3, 13.6, 8.2, 5 ms
    return 60.0f * std::pow(5.0f / 60.0f, float(std::clamp(i, 0, kMicroHits - 1)) / float(kMicroHits - 1));
}

bool makeDirs(const std::string& dir) {
    size_t pos = 0;
    while (pos <= dir.size()) {
        const size_t next = dir.find('/', pos);
        const std::string cur = dir.substr(0, next == std::string::npos ? dir.size() : next);
        if (!cur.empty()) {
            struct stat st;
            if (stat(cur.c_str(), &st) != 0 && mkdir(cur.c_str(), 0755) != 0) return false;
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    struct stat st;
    return stat(dir.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool writeWav(const std::string& path, const std::vector<float>& audio, float sampleRate) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const uint32_t sr = uint32_t(std::lround(sampleRate)), bytes = uint32_t(audio.size() * 4);
    f.write("RIFF", 4);
    put32(f, 36 + bytes);
    f.write("WAVEfmt ", 8);
    put32(f, 16);
    put16(f, 3);  // IEEE float
    put16(f, 1);
    put32(f, sr);
    put32(f, sr * 4);
    put16(f, 4);
    put16(f, 32);
    f.write("data", 4);
    put32(f, bytes);
    for (float v : audio) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        put32(f, u);
    }
    return bool(f);
}

bool copyFile(const std::string& from, const std::string& to) {
    std::ifstream in(from, std::ios::binary);
    std::ofstream out(to, std::ios::binary | std::ios::trunc);
    if (!in || !out) return false;
    out << in.rdbuf();
    return bool(out);
}

MicroResult microChop(const std::vector<std::string>& files, const std::string& outDir, const KitProgress& progress) {
    MicroResult res;
    auto report = [&](float p, const std::string& what) {
        if (progress) progress(p, what);
    };
    std::vector<kette::Sample> src;
    std::string skipped;
    for (size_t i = 0; i < files.size(); ++i) {
        report(0.5f * float(i) / float(std::max<size_t>(1, files.size())), "reading " + stem(files[i]));
        kette::Sample s;
        std::string err;
        if (kette::loadWav(files[i], s, err, 120.0f) && s.data.size() > 64) {
            s.name = stem(files[i]);
            src.push_back(std::move(s));
        } else {
            skipped += stem(files[i]) + ": " + (err.empty() ? "too short" : err) + "; ";
        }
    }
    if (src.empty()) {
        res.error = "no usable WAV" + (skipped.empty() ? std::string() : " (" + skipped + ")");
        return res;
    }

    // attacks: 2 ms RMS frames; a frame 6 dB above the one 10 ms before, and not too quiet
    report(0.5f, "finding attacks");
    std::vector<Candidate> cands;
    for (int fi = 0; fi < int(src.size()); ++fi) {
        const auto& x = src[size_t(fi)].data;
        const int hop = std::max(1, int(src[size_t(fi)].sampleRate * 0.002f));
        std::vector<float> env;
        float peak = 0.0f;
        for (size_t i = 0; i + size_t(hop) <= x.size(); i += size_t(hop)) {
            double e = 0.0;
            for (int k = 0; k < hop; ++k) e += double(x[i + size_t(k)]) * x[i + size_t(k)];
            env.push_back(float(std::sqrt(e / hop)));
            peak = std::max(peak, env.back());
        }
        if (peak <= 0.0f) continue;
        size_t last = 0;
        bool any = false;
        for (size_t j = 5; j < env.size(); ++j) {
            const float before = env[j - 5] + 1e-6f;
            if (env[j] > 2.0f * before && env[j] > 0.05f * peak && (!any || j - last >= 8)) {
                cands.push_back({ fi, j * size_t(hop), env[j] / peak });
                last = j;
                any = true;
            }
        }
        // a quiet or smooth file: evenly spaced loud places
        if (!any) {
            const size_t step = std::max<size_t>(1, env.size() / 8);
            for (size_t j = step / 2; j < env.size(); j += step)
                if (env[j] > 0.1f * peak) cands.push_back({ fi, j * size_t(hop), 0.5f * env[j] / peak });
        }
    }
    res.candidates = int(cands.size());
    if (cands.empty()) {
        res.error = "no attacks found";
        return res;
    }

    // the loudest, but not two within 30 ms of each other in the same file
    std::stable_sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    std::vector<Candidate> picked;
    for (const auto& c : cands) {
        bool near = false;
        for (const auto& p : picked)
            near |= p.file == c.file
                    && std::fabs(double(p.at) - double(c.at)) < 0.03 * src[size_t(c.file)].sampleRate;
        if (!near) picked.push_back(c);
        if (int(picked.size()) == kMicroHits) break;
    }
    // too few: reuse the loudest, offset a little, so all six slots fill
    for (size_t k = 0; int(picked.size()) < kMicroHits; ++k) {
        Candidate c = picked[k % picked.size()];
        c.at += size_t(0.004f * src[size_t(c.file)].sampleRate * float(k + 1));
        picked.push_back(c);
    }

    if (!makeDirs(outDir)) {
        res.error = "could not make " + outDir;
        return res;
    }
    for (int i = 0; i < kMicroHits; ++i) {
        const auto& c = picked[size_t(i)];
        const auto& s = src[size_t(c.file)];
        report(0.6f + 0.4f * float(i) / kMicroHits, "cutting grain " + std::to_string(i + 1));
        const float sr = s.sampleRate;
        const size_t pre = size_t(0.001f * sr);
        const size_t start = c.at > pre ? c.at - pre : 0;
        const size_t len = std::max<size_t>(8, size_t(microLengthMs(i) * 0.001f * sr));
        std::vector<float> g(len, 0.0f);
        for (size_t k = 0; k < len && start + k < s.data.size(); ++k) g[k] = s.data[start + k];
        // 0.5 ms fade in, raised-cosine fade over the last 40 %
        const size_t fin = std::max<size_t>(1, size_t(0.0005f * sr)), fout = std::max<size_t>(1, len * 2 / 5);
        for (size_t k = 0; k < len; ++k) {
            float gain = 1.0f;
            if (k < fin) gain *= float(k) / float(fin);
            if (k >= len - fout) gain *= 0.5f + 0.5f * std::cos(3.14159265f * float(k - (len - fout)) / float(fout));
            g[k] *= gain;
        }
        float peak = 0.0f;
        for (float v : g) peak = std::max(peak, std::fabs(v));
        if (peak > 1e-6f)
            for (float& v : g) v *= 0.891f / peak;  // -1 dB
        const int ms = int(std::lround(microLengthMs(i)));
        const std::string name = std::to_string(kFirstFractalSlot + i + 1) + "-micro " + clean(s.name) + " "
                                 + std::to_string(ms) + "ms.wav";
        if (!writeWav(outDir + "/" + name, g, sr)) {
            res.error = "could not write " + name;
            return res;
        }
        res.names[size_t(i)] = name;
        ++res.hits;
    }
    res.ok = true;
    res.error = skipped;
    report(1.0f, "done");
    return res;
}

}  // namespace frond
