#include "schwarm/PackMaker.h"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <fstream>

#include "kette/Engine.h"  // kette::Rng
#include "kette/Kit.h"     // kette::loadWav
#include "schwarm/Pack.h"

namespace schwarm {

namespace {

constexpr int kSr = 48000;
constexpr double kMaxFragS = 2.0, kMinFragS = 0.04, kFadeS = 0.002;
constexpr int kHop = kSr / 200;  // 5 ms
constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxFileBytes = 600.0 * 1024 * 1024;

std::string baseName(const std::string& path) {
    std::string p = path;
    while (p.size() > 1 && p.back() == '/') p.pop_back();
    const auto slash = p.find_last_of('/');
    return slash == std::string::npos ? p : p.substr(slash + 1);
}

bool makeDirs(const std::string& dir) {
    std::string cur;
    size_t pos = 0;
    while (pos <= dir.size()) {
        const size_t next = dir.find('/', pos);
        cur = dir.substr(0, next == std::string::npos ? dir.size() : next);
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
        size_t k = size_t(t);
        if (k + 1 >= x.size()) {
            y[i] = x.back();
            continue;
        }
        const float f = float(t - double(k));
        y[i] = x[k] + (x[k + 1] - x[k]) * f;
    }
    return y;
}

// Up to `count` fragment start points, from strong rises in 5 ms loudness.
std::vector<size_t> onsets(const std::vector<float>& x, int count) {
    const size_t frames = x.size() / kHop;
    if (frames < 4) return { 0 };
    std::vector<double> db(frames);
    double dbMax = -1e9;
    for (size_t f = 0; f < frames; ++f) {
        double s = 0;
        for (int k = 0; k < kHop; ++k) s += double(x[f * kHop + k]) * x[f * kHop + k];
        const double rms = std::sqrt(s / kHop + 1e-12);
        db[f] = 20.0 * std::log10(rms + 1e-9);
        dbMax = std::max(dbMax, db[f]);
    }
    // rise in dB over the lowest of the previous 3 windows (15 ms), ignoring the noise floor
    std::vector<double> rise(frames);
    for (size_t f = 0; f < frames; ++f) {
        double prev = 1e9;
        for (size_t k = 1; k <= 3; ++k) prev = std::min(prev, f >= k ? db[f - k] : db[0]);
        rise[f] = db[f] > dbMax - 50.0 ? std::max(0.0, db[f] - prev) : 0.0;
    }
    const double seconds = double(x.size()) / kSr;
    int minGap = std::max(1, int(seconds / std::max(count, 1) * 0.35 / 0.005));  // spread starts over the file
    minGap = std::max(minGap, int(kMinFragS / 0.005));

    std::vector<size_t> order(frames);
    for (size_t f = 0; f < frames; ++f) order[f] = f;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) { return rise[a] > rise[b]; });
    std::vector<size_t> chosen;
    std::vector<char> taken(frames, 0);
    auto anyTaken = [&](long lo, long hi) {  // [lo, hi)
        lo = std::max(0L, lo);
        hi = std::min(long(frames), hi);
        for (long i = lo; i < hi; ++i)
            if (taken[size_t(i)]) return true;
        return false;
    };
    for (size_t f : order) {
        if (int(chosen.size()) >= count || rise[f] <= 0.5) break;
        if (anyTaken(long(f) - minGap, long(f) + minGap)) continue;
        taken[f] = 1;
        chosen.push_back(f);
    }
    if (int(chosen.size()) < count && std::find(chosen.begin(), chosen.end(), size_t(0)) == chosen.end())
        chosen.push_back(0);
    // quiet material with few rises: fill with even cuts
    if (int(chosen.size()) < count) {
        const size_t step = std::max(size_t(minGap), frames / size_t(std::max(count, 1)));
        for (size_t f = 0; f < frames; f += step) {
            if (int(chosen.size()) >= count) break;
            if (!anyTaken(long(f) - minGap / 2, long(f) + minGap / 2 + 1)) {
                taken[f] = 1;
                chosen.push_back(f);
            }
        }
    }
    // back off each start to the quiet point just before the rise (keeps the attack whole)
    std::sort(chosen.begin(), chosen.end());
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
        starts.push_back(hi > lo ? best : s);
    }
    std::sort(starts.begin(), starts.end());
    starts.erase(std::unique(starts.begin(), starts.end()), starts.end());
    return starts;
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

struct Feat {
    double rms = 0, bright = 0, zc = 0, pitch = 0;
};

Feat features(const std::vector<float>& seg) {
    Feat r;
    double s = 0;
    for (float v : seg) s += double(v) * v;
    r.rms = std::sqrt(s / double(std::max<size_t>(1, seg.size())) + 1e-12);

    // brightness: share of spectral energy above 2 kHz (Hann window, first 8192 samples)
    const size_t m = std::min<size_t>(seg.size(), 8192);
    if (m >= 2) {
        size_t n = 1;
        while (n < m) n <<= 1;
        std::vector<std::complex<double>> a(n);
        for (size_t i = 0; i < m; ++i)
            a[i] = double(seg[i]) * (0.5 - 0.5 * std::cos(2.0 * kPi * double(i) / double(m - 1)));
        fft(a);
        double hi = 0, total = 0;
        for (size_t k = 0; k <= n / 2; ++k) {
            const double e = std::norm(a[k]);
            total += e;
            if (double(k) * kSr / double(n) > 2000.0) hi += e;
        }
        r.bright = hi / (total + 1e-12);

        // noisiness: zero-crossing rate
        auto sgn = [](float v) { return v > 0 ? 1 : (v < 0 ? -1 : 0); };
        double zc = 0;
        for (size_t i = 1; i < m; ++i) zc += std::abs(sgn(seg[i]) - sgn(seg[i - 1])) / 2.0;
        r.zc = zc / double(m - 1);
    }

    // pitch: autocorrelation peak between 50 Hz and 1 kHz, mapped to 0..1 on a log scale
    const size_t w = std::min<size_t>(seg.size(), 4096);
    if (w > 1024 && r.rms > 1e-3) {
        const int lo = kSr / 1000, hi = kSr / 50;
        double ac0 = 0;
        for (size_t i = 0; i < w; ++i) ac0 += double(seg[i]) * seg[i];
        int bestK = lo;
        double best = -1e9;
        for (int k = lo; k < hi; ++k) {
            double c = 0;
            for (size_t i = 0; i + size_t(k) < w; ++i) c += double(seg[i]) * seg[i + size_t(k)];
            if (c > best) {
                best = c;
                bestK = k;
            }
        }
        if (best / (ac0 + 1e-12) > 0.5)
            r.pitch = std::clamp(std::log2(double(kSr) / bestK / 50.0) / std::log2(1000.0 / 50.0), 0.0, 1.0);
    }
    return r;
}

std::vector<double> ranks(const std::vector<double>& v) {
    const size_t n = v.size();
    std::vector<double> r(n, 0.5);
    if (n < 2) return r;
    std::vector<size_t> idx(n);
    for (size_t i = 0; i < n; ++i) idx[i] = i;
    std::stable_sort(idx.begin(), idx.end(), [&](size_t a, size_t b) { return v[a] < v[b]; });
    for (size_t k = 0; k < n; ++k) r[idx[k]] = double(k) / double(n - 1);
    return r;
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
    put16(f, 3);  // float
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

double wavSeconds(const std::string& path) {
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

MakeResult buildPack(const std::vector<std::string>& files, const std::string& outDir, const MakeSettings& settings,
                     const MakeProgress& progress) {
    MakeResult res;
    auto report = [&](float p, const std::string& what) {
        if (progress) progress(p, what);
    };
    const int totalFrags = std::clamp(settings.fragments, 2, kMaxFragments);
    std::string notes;

    // lengths first (headers only), so fragments can be shared out before any audio is read
    std::vector<std::string> usable;
    std::vector<double> lengths;
    for (const auto& path : files) {
        if (int(usable.size()) >= kMakerMaxFiles) break;
        std::ifstream probe(path, std::ios::binary | std::ios::ate);
        const double bytes = probe ? double(probe.tellg()) : 0.0;
        const double sec = wavSeconds(path);
        if (sec <= 0.0) {
            notes += "skipped " + baseName(path) + " (not a WAV)\n";
            continue;
        }
        if (bytes > kMaxFileBytes) {
            notes += "skipped " + baseName(path) + " (file too large)\n";
            continue;
        }
        usable.push_back(path);
        lengths.push_back(std::min(sec, double(kMakerMaxFileSeconds)));
    }
    double totalLen = 0;
    for (double l : lengths) totalLen += l;
    if (usable.empty() || totalLen <= 0) {
        res.error = notes.empty() ? "no audio files" : notes;
        return res;
    }

    struct Frag {
        int source;
        std::vector<float> audio;
    };
    std::vector<Frag> frags;
    std::vector<std::string> sourceNames;
    for (size_t si = 0; si < usable.size(); ++si) {
        report(0.7f * float(si) / float(usable.size()), "reading " + baseName(usable[si]));
        kette::Sample s;
        std::string err;
        if (!kette::loadWav(usable[si], s, err, kMakerMaxFileSeconds)) {
            notes += "skipped " + baseName(usable[si]) + " (" + err + ")\n";
            continue;
        }
        const std::vector<float> x = resample(s.data, s.sampleRate);
        s.data.clear();
        s.data.shrink_to_fit();
        if (x.size() < size_t(kMinFragS * kSr)) {
            notes += "skipped " + baseName(usable[si]) + " (too short)\n";
            continue;
        }
        const int src = int(sourceNames.size());
        sourceNames.push_back(baseName(usable[si]));
        const int share = std::max(1, int(std::lround(totalFrags * lengths[si] / totalLen)));
        const auto starts = onsets(x, share);
        for (size_t k = 0; k < starts.size(); ++k) {
            const size_t st = starts[k];
            size_t en = k + 1 < starts.size() ? starts[k + 1] : x.size();
            en = std::min(en, st + size_t(kMaxFragS * kSr));
            if (en <= st || en - st < size_t(kMinFragS * kSr)) continue;
            frags.push_back({ src, std::vector<float>(x.begin() + long(st), x.begin() + long(en)) });
        }
    }
    if (int(frags.size()) > totalFrags) frags.resize(size_t(totalFrags));
    auto totalSamples = [&] {
        size_t n = 0;
        for (const auto& f : frags) n += f.audio.size();
        return n;
    };
    while (!frags.empty() && totalSamples() > size_t(kMaxPackSeconds * kSr)) frags.pop_back();  // SSP memory budget
    if (frags.empty()) {
        res.error = notes + "no fragments found";
        return res;
    }

    // fades, features
    report(0.75f, "analysing " + std::to_string(frags.size()) + " fragments");
    const size_t fade = size_t(kFadeS * kSr);
    std::vector<double> rms, bright, zc, pitch, lens;
    for (auto& f : frags) {
        auto& a = f.audio;
        const size_t n = std::min(fade, a.size() / 2);
        for (size_t i = 0; i < n; ++i) {
            const float g = n > 1 ? float(i) / float(n - 1) : 1.0f;
            a[i] *= g;
            a[a.size() - 1 - i] *= g;
        }
        const Feat ft = features(a);
        rms.push_back(ft.rms);
        bright.push_back(ft.bright);
        zc.push_back(ft.zc);
        pitch.push_back(ft.pitch);
        lens.push_back(std::min(1.0, double(a.size()) / (kMaxFragS * kSr)));
    }
    const auto loudN = ranks(rms), brightN = ranks(bright), noisyN = ranks(zc);

    // home position: brightness left -> right, noisiness bottom -> top, nudged apart where crowded
    const size_t n = frags.size();
    std::vector<double> hx(n), hy(n);
    for (size_t i = 0; i < n; ++i) {
        hx[i] = 0.08 + 0.84 * brightN[i];
        hy[i] = 0.08 + 0.84 * (1.0 - noisyN[i]);
    }
    kette::Rng rng;
    rng.seed(1);
    for (int it = 0; it < 60; ++it)
        for (size_t i = 0; i < n; ++i) {
            size_t j = i;
            double dj = 1.0;
            for (size_t k = 0; k < n; ++k) {
                if (k == i) continue;
                const double d = std::hypot(hx[k] - hx[i], hy[k] - hy[i]);
                if (d < dj) {
                    dj = d;
                    j = k;
                }
            }
            if (j != i && dj < 0.05) {
                const double ang = dj < 1e-6 ? double(rng.uniform()) * 2.0 * kPi : std::atan2(hy[i] - hy[j], hx[i] - hx[j]);
                hx[i] = std::clamp(hx[i] + 0.01 * std::cos(ang), 0.05, 0.95);
                hy[i] = std::clamp(hy[i] + 0.01 * std::sin(ang), 0.05, 0.95);
            }
        }

    // write
    report(0.95f, "writing");
    std::vector<float> audio;
    audio.reserve(totalSamples());
    for (const auto& f : frags) audio.insert(audio.end(), f.audio.begin(), f.audio.end());
    float peak = 1e-9f;
    for (float v : audio) peak = std::max(peak, std::fabs(v));
    for (float& v : audio) v = v / peak * 0.9f;

    std::string dir = outDir;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (!makeDirs(dir)) {
        res.error = "cannot create " + dir;
        return res;
    }
    if (!writeFloatWav(dir + "/audio.wav", audio)) {
        res.error = "cannot write " + dir + "/audio.wav";
        return res;
    }
    {
        std::ofstream f(dir + "/fragments.txt", std::ios::trunc);
        f << "# start length source loud bright noisy len pitch homeX homeY\n";
        size_t pos = 0;
        char line[200];
        for (size_t i = 0; i < n; ++i) {
            std::snprintf(line, sizeof line, "%zu %zu %d %.4f %.4f %.4f %.4f %.4f %.4f %.4f\n", pos,
                          frags[i].audio.size(), frags[i].source, loudN[i], brightN[i], noisyN[i], lens[i], pitch[i],
                          hx[i], hy[i]);
            f << line;
            pos += frags[i].audio.size();
        }
        if (!f) {
            res.error = "cannot write fragments.txt";
            return res;
        }
    }
    {
        std::ofstream f(dir + "/pack.txt", std::ios::trunc);
        f << "name " << (settings.name.empty() ? baseName(dir) : settings.name) << "\n";
        for (const auto& s : sourceNames) f << "source " << s << "\n";
        char line[64];
        std::snprintf(line, sizeof line, "fragments %zu\nseconds %.2f\n", n, double(audio.size()) / kSr);
        f << line;
    }
    report(1.0f, "done");
    res.ok = true;
    res.error = notes;
    res.fragments = int(n);
    res.seconds = float(audio.size()) / kSr;
    res.sources = int(sourceNames.size());
    return res;
}

}  // namespace schwarm
