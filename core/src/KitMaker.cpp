#include "kette/KitMaker.h"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "kette/Engine.h"
#include "kette/Kit.h"

namespace kette {

namespace {

constexpr int kSr = 48000;
constexpr int kHop = kSr / 200;  // 5 ms
constexpr double kPi = 3.14159265358979323846;
constexpr double kMinHitS = 0.03;
constexpr double kMaxFileBytes = 300.0 * 1024 * 1024;
constexpr int kMaxHitsPerFile = 48;

std::string baseName(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    const auto slash = p.find_last_of('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

// file name without extension, reduced to characters that are safe in a file name
std::string cleanStem(const std::string& path) {
    std::string s = baseName(path);
    const auto dot = s.find_last_of('.');
    if (dot != std::string::npos && dot > 0) s = s.substr(0, dot);
    // freesound names: "323623__user__tech-drums" -> "tech-drums"
    const auto dd = s.rfind("__");
    if (dd != std::string::npos && dd + 2 < s.size()) s = s.substr(dd + 2);
    std::string out;
    for (char c : s) {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' ||
                        c == '_' || c == ' ';
        out += ok ? c : '_';
    }
    // a leading number would be read as a box number: keep it out of the way
    while (!out.empty() && (out[0] == ' ' || out[0] == '-' || out[0] == '_')) out.erase(0, 1);
    if (out.size() > 24) out.resize(24);
    while (!out.empty() && out.back() == ' ') out.pop_back();
    return out.empty() ? "hit" : out;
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

std::vector<float> resample(const std::vector<float>& x, float rate) {
    if (std::fabs(rate - float(kSr)) < 0.5f || x.size() < 2) return x;
    const size_t n = size_t(std::llround(double(x.size()) * kSr / rate));
    std::vector<float> y(n);
    const double step = double(rate) / kSr;
    for (size_t i = 0; i < n; ++i) {
        const double t = double(i) * step;
        const size_t k = size_t(t);
        if (k + 1 >= x.size()) {
            y[i] = x.back();
            continue;
        }
        const float f = float(t - double(k));
        y[i] = x[k] + (x[k + 1] - x[k]) * f;
    }
    return y;
}

// loudness per 5 ms frame, in dB
std::vector<double> frameDb(const float* x, size_t n) {
    const size_t frames = n / kHop;
    std::vector<double> db(frames);
    for (size_t f = 0; f < frames; ++f) {
        double s = 0;
        for (int k = 0; k < kHop; ++k) s += double(x[f * kHop + k]) * x[f * kHop + k];
        db[f] = 10.0 * std::log10(s / kHop + 1e-18);
    }
    return db;
}

// Attack points: strong rises over the quietest of the previous 15 ms, at least 60 ms apart,
// strongest first, then each moved back to the quiet point just before it.
std::vector<size_t> attacks(const std::vector<float>& x) {
    const auto db = frameDb(x.data(), x.size());
    const size_t frames = db.size();
    if (frames < 4) return { 0 };
    const double dbMax = *std::max_element(db.begin(), db.end());
    std::vector<double> rise(frames, 0.0);
    for (size_t f = 0; f < frames; ++f) {
        double prev = 1e9;
        for (size_t k = 1; k <= 3; ++k) prev = std::min(prev, f >= k ? db[f - k] : -200.0);
        if (db[f] > dbMax - 40.0) rise[f] = std::max(0.0, db[f] - prev);
    }
    const long minGap = long(0.06 / 0.005);
    std::vector<size_t> order(frames);
    for (size_t f = 0; f < frames; ++f) order[f] = f;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rise[a] > rise[b]; });
    std::vector<char> taken(frames, 0);
    std::vector<size_t> chosen;
    for (size_t f : order) {
        if (int(chosen.size()) >= kMaxHitsPerFile || rise[f] < 9.0) break;
        bool near = false;
        for (long i = std::max(0L, long(f) - minGap); i < std::min(long(frames), long(f) + minGap) && !near; ++i)
            near = taken[size_t(i)] != 0;
        if (near) continue;
        taken[f] = 1;
        chosen.push_back(f);
    }
    if (chosen.empty()) chosen.push_back(0);
    std::vector<size_t> starts;
    for (size_t f : chosen) {
        const size_t s = f * kHop;
        const size_t lo = s >= size_t(2 * kHop) ? s - 2 * kHop : 0;
        const size_t hi = std::min(x.size(), s + kHop);
        size_t best = s;
        float bestV = 1e9f;
        for (size_t i = lo; i < hi; ++i)
            if (std::fabs(x[i]) < bestV) {
                bestV = std::fabs(x[i]);
                best = i;
            }
        starts.push_back(best);
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
}

// Cuts [st, en) out of x, skips leading silence, trims the tail where it stays 45 dB under the
// peak, and fades both ends. Empty if nothing is left.
std::vector<float> cutHit(const std::vector<float>& x, size_t st, size_t en) {
    en = std::min(en, x.size());
    if (en <= st) return {};
    float peak = 0.0f;
    for (size_t i = st; i < en; ++i) peak = std::max(peak, std::fabs(x[i]));
    if (peak < 1e-5f) return {};
    const float floor = peak * 0.003f;  // -50 dB
    while (st < en && std::fabs(x[st]) < floor) ++st;
    st = st > 24 ? st - 24 : 0;  // keep 0.5 ms before the first sound
    const auto db = frameDb(x.data() + st, en - st);
    double dbPeak = -200.0;
    for (double d : db) dbPeak = std::max(dbPeak, d);
    size_t lastFrame = 0;
    for (size_t f = 0; f < db.size(); ++f)
        if (db[f] > dbPeak - 45.0) lastFrame = f;
    en = std::min(en, st + (lastFrame + 2) * kHop);
    if (en - st < size_t(kMinHitS * kSr)) return {};
    std::vector<float> h(x.begin() + long(st), x.begin() + long(en));
    const size_t fin = std::min<size_t>(24, h.size() / 8), fout = std::min<size_t>(kSr / 100, h.size() / 4);
    for (size_t i = 0; i < fin; ++i) h[i] *= float(i) / float(fin);
    for (size_t i = 0; i < fout; ++i) h[h.size() - 1 - i] *= float(i) / float(fout);
    return h;
}

void fft(std::vector<std::complex<double>>& a) {  // in place, size a power of two
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / double(len);
        const std::complex<double> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w(1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k) {
                const auto u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

struct Cut {
    int source = 0;
    int index = 0;       // which hit of its file (0 for a one-shot)
    bool oneShot = false;
    std::vector<float> audio;
    double loud = 0;     // dB, loudest 10 ms
    double centroid = 0; // log2 Hz
    double noisy = 0;    // zero-crossing rate
    double length = 0;   // seconds
    double decay = 0;    // seconds until 20 dB under the peak
};

void measure(Cut& h) {
    const auto& a = h.audio;
    h.length = double(a.size()) / kSr;
    const auto db = frameDb(a.data(), a.size());
    size_t pk = 0;
    for (size_t f = 0; f < db.size(); ++f)
        if (db[f] > db[pk]) pk = f;
    h.loud = db.empty() ? -200.0 : db[pk];
    size_t f20 = pk;
    while (f20 + 1 < db.size() && db[f20] > h.loud - 20.0) ++f20;
    h.decay = double(f20 - pk) * 0.005;

    // centroid and noisiness over the first 4096 samples (85 ms): the attack and body
    const size_t m = std::min<size_t>(a.size(), 4096);
    size_t n = 1;
    while (n < m) n <<= 1;
    std::vector<std::complex<double>> s(n);
    for (size_t i = 0; i < m; ++i) s[i] = double(a[i]) * (0.5 - 0.5 * std::cos(2.0 * kPi * double(i) / double(m)));
    fft(s);
    double num = 0, den = 1e-12;
    for (size_t k = 1; k <= n / 2; ++k) {
        const double e = std::norm(s[k]);
        num += e * std::log2(double(k) * kSr / double(n));
        den += e;
    }
    h.centroid = num / den;
    double zc = 0;
    for (size_t i = 1; i < m; ++i) zc += (a[i] >= 0.0f) != (a[i - 1] >= 0.0f) ? 1.0 : 0.0;
    h.noisy = m > 1 ? zc / double(m - 1) : 0.0;
}

// scaled to 0..1 over a fixed, musical span, so near-identical hits stay close together
std::vector<double> span(const std::vector<double>& v, double lo, double hi) {
    std::vector<double> r(v.size());
    for (size_t i = 0; i < v.size(); ++i) r[i] = std::clamp((v[i] - lo) / (hi - lo), 0.0, 1.0);
    return r;
}

// Picks `want` hits that differ most from each other, starting from the lowest loud hit.
std::vector<size_t> chooseDiverse(const std::vector<Cut>& hits, size_t want) {
    const size_t n = hits.size();
    std::vector<double> c(n), z(n), l(n), d(n), loud(n);
    for (size_t i = 0; i < n; ++i) {
        c[i] = hits[i].centroid;
        z[i] = hits[i].noisy;
        l[i] = std::log2(hits[i].length);
        d[i] = std::log2(hits[i].decay + 0.005);
        loud[i] = hits[i].loud;
    }
    // centroid 60 Hz .. 8 kHz, zero crossings 0 .. 0.6, length 30 ms .. 2 s, decay 5 ms .. 1 s
    const auto cr = span(c, std::log2(60.0), std::log2(8000.0)), zr = span(z, 0.0, 0.6),
               lr = span(l, std::log2(0.03), std::log2(2.0)), dr = span(d, std::log2(0.01), std::log2(1.0));
    const double maxLoud = *std::max_element(loud.begin(), loud.end());
    // quiet hits (more than 24 dB under the loudest) only if there are not enough loud ones
    std::vector<size_t> pool;
    for (size_t i = 0; i < n; ++i)
        if (loud[i] > maxLoud - 24.0) pool.push_back(i);
    if (pool.size() < want) {
        pool.clear();
        for (size_t i = 0; i < n; ++i) pool.push_back(i);
    }
    auto dist = [&](size_t a, size_t b) {
        const double dc = cr[a] - cr[b], dz = zr[a] - zr[b], dl = lr[a] - lr[b], dd = dr[a] - dr[b];
        return std::sqrt(1.5 * dc * dc + dz * dz + 0.6 * dl * dl + 0.6 * dd * dd);
    };
    auto bonus = [&](size_t i) { return 0.15 * std::clamp((loud[i] - (maxLoud - 24.0)) / 24.0, 0.0, 1.0); };

    std::vector<size_t> chosen;
    size_t first = pool[0];
    for (size_t i : pool)
        if (cr[i] - bonus(i) < cr[first] - bonus(first)) first = i;
    chosen.push_back(first);
    std::vector<double> nearest(n, 1e9);
    while (chosen.size() < want) {
        const size_t last = chosen.back();
        size_t best = n;
        double bestScore = -1.0;
        for (size_t i : pool) {
            if (std::find(chosen.begin(), chosen.end(), i) != chosen.end()) continue;
            nearest[i] = std::min(nearest[i], dist(i, last));
            const double score = nearest[i] + bonus(i);
            if (score > bestScore) {
                bestScore = score;
                best = i;
            }
        }
        if (best == n) break;
        chosen.push_back(best);
    }
    return chosen;
}

void put32(std::ofstream& f, uint32_t v) {
    const uint8_t b[4] = { uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24) };
    f.write(reinterpret_cast<const char*>(b), 4);
}
void put16(std::ofstream& f, uint16_t v) {
    const uint8_t b[2] = { uint8_t(v), uint8_t(v >> 8) };
    f.write(reinterpret_cast<const char*>(b), 2);
}

bool writeFloatWav(const std::string& path, const std::vector<float>& audio) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) return false;
    const uint32_t bytes = uint32_t(audio.size() * 4);
    f.write("RIFF", 4);
    put32(f, 36 + bytes);
    f.write("WAVEfmt ", 8);
    put32(f, 16);
    put16(f, 3);  // IEEE float
    put16(f, 1);
    put32(f, kSr);
    put32(f, kSr * 4);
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

}  // namespace

double wavFileSeconds(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return 0.0;
    uint8_t h[12];
    if (!f.read(reinterpret_cast<char*>(h), 12) || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0)
        return 0.0;
    uint32_t rate = 0, blockAlign = 0;
    double dataBytes = -1;
    uint8_t c[8];
    while (f.read(reinterpret_cast<char*>(c), 8)) {
        const uint32_t len = uint32_t(c[4]) | (uint32_t(c[5]) << 8) | (uint32_t(c[6]) << 16) | (uint32_t(c[7]) << 24);
        if (std::memcmp(c, "fmt ", 4) == 0 && len >= 16) {
            uint8_t b[16];
            if (!f.read(reinterpret_cast<char*>(b), 16)) break;
            rate = uint32_t(b[4]) | (uint32_t(b[5]) << 8) | (uint32_t(b[6]) << 16) | (uint32_t(b[7]) << 24);
            blockAlign = uint32_t(b[12]) | (uint32_t(b[13]) << 8);
            f.seekg(std::streamoff(len - 16 + (len & 1)), std::ios::cur);
        } else if (std::memcmp(c, "data", 4) == 0) {
            dataBytes = double(len);
            break;
        } else {
            f.seekg(std::streamoff(len + (len & 1)), std::ios::cur);
        }
    }
    if (rate == 0 || blockAlign == 0 || dataBytes < 0) return 0.0;
    return dataBytes / blockAlign / rate;
}

KitMakeResult buildKit(const std::vector<std::string>& files, const std::string& outDir,
                       const KitMakeProgress& progress) {
    KitMakeResult res;
    auto report = [&](float p, const std::string& what) {
        if (progress) progress(p, what);
    };
    std::string notes;
    std::vector<Cut> hits;
    std::vector<std::string> stems;
    const size_t nFiles = std::min(files.size(), size_t(kKitMakerMaxFiles));
    for (size_t fi = 0; fi < nFiles; ++fi) {
        const std::string& path = files[fi];
        report(0.8f * float(fi) / float(nFiles), "reading " + baseName(path));
        std::ifstream probe(path, std::ios::binary | std::ios::ate);
        if (probe && double(probe.tellg()) > kMaxFileBytes) {
            notes += "skipped " + baseName(path) + " (file too large)\n";
            continue;
        }
        Sample s;
        std::string err;
        if (!loadWav(path, s, err, kKitMakerMaxFileSeconds)) {
            notes += "skipped " + baseName(path) + " (" + err + ")\n";
            continue;
        }
        const std::vector<float> x = resample(s.data, s.sampleRate);
        s.data.clear();
        s.data.shrink_to_fit();
        const int src = int(stems.size());
        int found = 0;
        if (x.size() <= size_t(kOneShotSeconds * kSr)) {
            Cut h;
            h.source = src;
            h.oneShot = true;
            h.audio = cutHit(x, 0, x.size());
            if (!h.audio.empty()) {
                hits.push_back(std::move(h));
                ++found;
            }
        } else {
            const auto st = attacks(x);
            for (size_t k = 0; k < st.size(); ++k) {
                const size_t en = std::min(k + 1 < st.size() ? st[k + 1] : x.size(), st[k] + size_t(kMaxHitSeconds * kSr));
                Cut h;
                h.source = src;
                h.index = found;
                h.audio = cutHit(x, st[k], en);
                if (h.audio.empty()) continue;
                hits.push_back(std::move(h));
                ++found;
            }
        }
        if (found == 0) {
            notes += "skipped " + baseName(path) + " (silent or too short)\n";
            continue;
        }
        stems.push_back(cleanStem(path));
    }
    if (files.size() > nFiles) notes += "only the first " + std::to_string(nFiles) + " files were used\n";
    res.candidates = int(hits.size());
    res.sources = int(stems.size());
    if (hits.empty()) {
        res.error = notes + "no hits found";
        return res;
    }

    report(0.85f, "choosing from " + std::to_string(hits.size()) + " hits");
    for (auto& h : hits) measure(h);
    std::vector<size_t> pick;
    if (hits.size() <= size_t(kBoxes)) {
        for (size_t i = 0; i < hits.size(); ++i) pick.push_back(i);
    } else {
        pick = chooseDiverse(hits, size_t(kBoxes));
    }
    bool allOneShots = true;
    for (size_t i : pick) allOneShots &= hits[i].oneShot;
    if (allOneShots)
        std::sort(pick.begin(), pick.end());  // the order they were picked in
    else
        std::stable_sort(pick.begin(), pick.end(), [&](size_t a, size_t b) { return hits[a].centroid < hits[b].centroid; });

    std::string dir = outDir;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (!makeDirs(dir)) {
        res.error = "cannot create " + dir;
        return res;
    }
    report(0.95f, "writing");
    std::vector<int> perSource(stems.size(), 0);
    for (size_t i : pick) perSource[size_t(hits[i].source)]++;
    for (size_t b = 0; b < pick.size(); ++b) {
        Cut& h = hits[pick[b]];
        float peak = 1e-9f;
        for (float v : h.audio) peak = std::max(peak, std::fabs(v));
        for (float& v : h.audio) v *= 0.89f / peak;  // -1 dB
        std::string name = std::to_string(b + 1) + "-" + stems[size_t(h.source)];
        if (perSource[size_t(h.source)] > 1 || !h.oneShot) {
            char num[16];
            std::snprintf(num, sizeof num, " %02d", h.index + 1);
            name += num;
        }
        if (!writeFloatWav(dir + "/" + name + ".wav", h.audio)) {
            res.error = "cannot write " + name + ".wav";
            return res;
        }
    }
    report(1.0f, "done");
    res.ok = true;
    res.error = notes;
    res.hits = int(pick.size());
    return res;
}

}  // namespace kette
