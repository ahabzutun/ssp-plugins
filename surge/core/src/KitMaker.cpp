#include "kette/KitMaker.h"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstdlib>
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

// Attack points: strong rises over the quietest of the previous 15 ms, no more than 30 dB under
// the loudest point, at least 60 ms apart,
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
        if (db[f] > dbMax - 30.0) rise[f] = std::max(0.0, db[f] - prev);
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
    double loud = 0;     // dB, loudest 5 ms
    double centroid = 0; // log2 Hz
    double noisy = 0;    // zero-crossing rate
    double length = 0;   // seconds
    double decay = 0;    // seconds from the peak until 20 dB under it
    // energy shares of the attack and body: < 120 Hz, 120-400, 400-2k, 2k-6k, > 6k
    double sub = 0, lowMid = 0, mid = 0, high = 0, air = 0;
    double flat = 0;     // spectral flatness 200 Hz-16 kHz: 0 tonal .. 1 noise
    double tonal = 0;    // autocorrelation peak strength, 0..1
    double f0 = 0;       // Hz, when tonal
    int bursts = 1;      // separate peaks in the first 60 ms (a clap has 3 or more)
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

    // spectrum of the first 8192 samples (170 ms): the attack and body
    const size_t m = std::min<size_t>(a.size(), 8192);
    size_t n = 1;
    while (n < m) n <<= 1;
    std::vector<std::complex<double>> s(n);
    for (size_t i = 0; i < m; ++i) s[i] = double(a[i]) * (0.5 - 0.5 * std::cos(2.0 * kPi * double(i) / double(m)));
    fft(s);
    double num = 0, den = 1e-12, band[5] = {}, logSum = 0, linSum = 0;
    int flatBins = 0;
    for (size_t k = 1; k <= n / 2; ++k) {
        const double hz = double(k) * kSr / double(n), e = std::norm(s[k]);
        num += e * std::log2(hz);
        den += e;
        band[hz < 120 ? 0 : hz < 400 ? 1 : hz < 2000 ? 2 : hz < 6000 ? 3 : 4] += e;
        if (hz >= 200 && hz <= 16000) {
            logSum += std::log(e + 1e-14);
            linSum += e;
            ++flatBins;
        }
    }
    h.centroid = num / den;
    h.sub = band[0] / den;
    h.lowMid = band[1] / den;
    h.mid = band[2] / den;
    h.high = band[3] / den;
    h.air = band[4] / den;
    h.flat = flatBins ? std::exp(logSum / flatBins) / (linSum / flatBins + 1e-14) : 0.0;

    double zc = 0;
    const size_t mz = std::min<size_t>(a.size(), 4096);
    for (size_t i = 1; i < mz; ++i) zc += (a[i] >= 0.0f) != (a[i - 1] >= 0.0f) ? 1.0 : 0.0;
    h.noisy = mz > 1 ? zc / double(mz - 1) : 0.0;

    // tonality: normalised autocorrelation, 40 Hz .. 1 kHz, on the body (from 5 ms in)
    const size_t off = std::min<size_t>(a.size(), 240), w = std::min<size_t>(a.size() - off, 4096);
    if (w > 1400) {
        const int lo = kSr / 1000, hi = std::min(kSr / 40, int(w) / 2);
        double best = 0;
        int bestK = 0;
        for (int k = lo; k < hi; ++k) {
            double c = 0, e1 = 0, e2 = 0;
            for (size_t i = 0; i + size_t(k) < w; ++i) {
                const double x = a[off + i], y = a[off + i + size_t(k)];
                c += x * y;
                e1 += x * x;
                e2 += y * y;
            }
            const double r = c / std::sqrt(e1 * e2 + 1e-18);
            if (r > best) {
                best = r;
                bestK = k;
            }
        }
        h.tonal = std::max(0.0, best);
        h.f0 = bestK ? double(kSr) / bestK : 0.0;
    }

    // bursts: separate peaks in the first 60 ms of the envelope above 400 Hz (2 ms windows,
    // 1 ms apart); peaks above 45 % of the loudest, at least 6 ms apart, count when the level
    // between one and the next fell below 75 % of the lower of the two
    const size_t ms = kSr / 1000, frames = std::min<size_t>(a.size() / ms, 60);
    std::vector<double> env(frames, 0.0);
    {
        double hp = 0, prev = 0;
        const double k = std::exp(-2.0 * kPi * 400.0 / kSr);
        std::vector<double> y(std::min(a.size(), (frames + 1) * ms));
        for (size_t i = 0; i < y.size(); ++i) {
            hp = k * (hp + a[i] - prev);  // one-pole high-pass
            prev = a[i];
            y[i] = hp * hp;
        }
        for (size_t f = 0; f < frames; ++f) {
            double sum = 0;
            size_t cnt = 0;
            for (size_t i = f * ms; i < std::min(y.size(), f * ms + 2 * ms); ++i, ++cnt) sum += y[i];
            env[f] = std::sqrt(sum / double(std::max<size_t>(cnt, 1)));
        }
    }
    const double envMax = frames ? *std::max_element(env.begin(), env.end()) : 0.0;
    std::vector<size_t> peakAt;
    for (size_t f = 1; f + 1 < frames; ++f)
        if (env[f] >= env[f - 1] && env[f] > env[f + 1] && env[f] > 0.45 * envMax) {
            if (!peakAt.empty() && f - peakAt.back() < 6) {  // closer than 6 ms: one peak
                if (env[f] > env[peakAt.back()]) peakAt.back() = f;
                continue;
            }
            peakAt.push_back(f);
        }
    if (frames > 1 && env[0] > env[1] && env[0] > 0.45 * envMax && (peakAt.empty() || peakAt.front() >= 6)) peakAt.insert(peakAt.begin(), 0);
    int peaks = peakAt.empty() ? 1 : 1;
    for (size_t j = 1; j < peakAt.size(); ++j) {
        double dip = 1e9;
        for (size_t f = peakAt[j - 1]; f <= peakAt[j]; ++f) dip = std::min(dip, env[f]);
        if (dip < 0.75 * std::min(env[peakAt[j - 1]], env[peakAt[j]])) ++peaks;
    }
    h.bursts = std::max(1, peaks);
}

// ---- roles ----

double up(double x, double a, double b) { return std::clamp((x - a) / (b - a), 0.0, 1.0); }
double down(double x, double a, double b) { return 1.0 - up(x, a, b); }
double inside(double x, double a, double b, double c, double d) { return up(x, a, b) * down(x, c, d); }

// How much a hit sounds like the role of each box (0..1). Box 5 (perc) has no profile: it
// takes what differs most from the other seven.
constexpr int kPercBox = 4;
const char* const kRoleNames[kBoxes] = { "kick", "rim", "snare", "clap", "perc", "tom", "hat", "open hat" };

std::array<double, kBoxes> roleScores(const Cut& h) {
    const double hz = std::exp2(h.centroid), top = h.high + h.air, bottom = h.sub + h.lowMid;
    std::array<double, kBoxes> r{};
    r[0] = up(h.sub, 0.25, 0.6) * down(hz, 400, 2500) * up(h.decay, 0.03, 0.08);  // kick
    r[1] = down(h.decay, 0.04, 0.12) * inside(hz, 300, 700, 3500, 6000) * down(h.sub, 0.15, 0.35) *
           (0.5 + 0.5 * up(h.tonal, 0.2, 0.6));  // rim / click
    r[2] = up(h.flat, 0.05, 0.25) * inside(hz, 500, 1000, 5000, 8000) * up(bottom + h.mid, 0.25, 0.5) *
           inside(h.decay, 0.04, 0.08, 0.4, 0.8) * (0.6 + 0.4 * down(h.bursts, 2, 3));  // snare
    r[3] = up(h.flat, 0.08, 0.3) * inside(hz, 500, 900, 9000, 14000) * up(h.bursts, 1.5, 3.0) *
           down(h.sub, 0.2, 0.4);  // clap
    r[5] = up(h.tonal, 0.3, 0.7) * inside(h.f0, 50, 70, 350, 500) * up(bottom, 0.4, 0.7) * down(h.sub, 0.55, 0.85) *
           up(h.decay, 0.08, 0.2) * down(top, 0.1, 0.3);  // tom
    r[6] = up(top, 0.35, 0.7) * down(h.decay, 0.08, 0.2) * down(bottom, 0.1, 0.3);  // closed hat
    r[7] = up(top, 0.35, 0.7) * up(h.decay, 0.12, 0.35) * down(bottom, 0.1, 0.3);  // open hat / cymbal
    return r;
}

// How close a hit is to a typical sound of each role (0..1): decides the box when no hit really
// fits it (a kit without a snare still gets the hit that comes nearest to one in box 3).
std::array<double, kBoxes> roleNearness(const Cut& h) {
    // centroid Hz, sub share, top share (> 2 kHz), flatness, decay s, tonality
    static const double proto[kBoxes][6] = {
        { 80, 0.7, 0.0, 0.0, 0.15, 0.8 },   // kick
        { 1500, 0.0, 0.1, 0.05, 0.03, 0.6 },  // rim
        { 1500, 0.02, 0.2, 0.15, 0.18, 0.3 },  // snare
        { 1500, 0.0, 0.2, 0.3, 0.15, 0.1 },  // clap
        { 1000, 0.0, 0.2, 0.1, 0.1, 0.5 },   // perc (unused)
        { 250, 0.1, 0.03, 0.02, 0.3, 0.8 },  // tom
        { 7000, 0.0, 0.85, 0.25, 0.05, 0.2 },  // closed hat
        { 7000, 0.0, 0.85, 0.25, 0.6, 0.2 },   // open hat
    };
    const double top = h.high + h.air;
    std::array<double, kBoxes> r{};
    for (int b = 0; b < kBoxes; ++b) {
        const double* p = proto[b];
        const double d[6] = { (h.centroid - std::log2(p[0])) / std::log2(8.0),  // an octave-ish scale: 3 octaves = 1
                              h.sub - p[1],
                              top - p[2],
                              2.0 * (h.flat - p[3]),
                              (std::log2(h.decay + 0.01) - std::log2(p[4] + 0.01)) / 3.0,
                              h.tonal - p[5] };
        double sum = 0;
        for (double v : d) sum += v * v;
        r[b] = std::exp(-sum);
    }
    return r;
}

// Distance between two hits in sound: brightness, noisiness, length, decay.
double soundDistance(const Cut& a, const Cut& b) {
    auto f = [](const Cut& h, double out[4]) {
        out[0] = std::clamp((h.centroid - std::log2(60.0)) / (std::log2(8000.0) - std::log2(60.0)), 0.0, 1.0);
        out[1] = std::clamp(h.noisy / 0.6, 0.0, 1.0);
        out[2] = std::clamp((std::log2(h.length) - std::log2(0.03)) / (std::log2(2.0) - std::log2(0.03)), 0.0, 1.0);
        out[3] = std::clamp((std::log2(h.decay + 0.005) - std::log2(0.01)) / (std::log2(1.0) - std::log2(0.01)), 0.0, 1.0);
    };
    double x[4], y[4];
    f(a, x);
    f(b, y);
    const double w[4] = { 1.5, 1.0, 0.6, 0.6 };
    double d = 0;
    for (int i = 0; i < 4; ++i) d += w[i] * (x[i] - y[i]) * (x[i] - y[i]);
    return std::sqrt(d);
}

// Which hit goes to which box (-1 = none). Strongest matches of hit and role first, so each
// role gets the hit that sounds most like it; with 8 or more hits every role is filled with
// the closest one left, and the perc box takes the hit most unlike the other seven.
std::array<int, kBoxes> assignRoles(const std::vector<Cut>& hits) {
    const size_t n = hits.size();
    double maxLoud = -1e9;
    for (const auto& h : hits) maxLoud = std::max(maxLoud, h.loud);
    std::vector<std::array<double, kBoxes>> score(n);
    for (size_t i = 0; i < n; ++i) {
        score[i] = roleScores(hits[i]);
        const auto near = roleNearness(hits[i]);
        const double weight = 0.4 + 0.6 * up(hits[i].loud, maxLoud - 30.0, maxLoud - 6.0);  // loud hits first
        for (int b = 0; b < kBoxes; ++b) score[i][size_t(b)] = (score[i][size_t(b)] + 0.03 * near[size_t(b)]) * weight;
        score[i][kPercBox] = n < size_t(kBoxes) ? 0.12 * weight : -1.0;
    }
    if (std::getenv("SURGE_KIT_DEBUG"))
        for (size_t i = 0; i < n; ++i) {
            const auto& h = hits[i];
            std::fprintf(stderr,
                         "hit %2zu.%02d  %5.0f dB  c %5.0f Hz  sub %.2f lm %.2f mid %.2f hi %.2f air %.2f  flat %.2f  "
                         "ton %.2f f0 %4.0f  dec %.3f  bursts %d |",
                         size_t(h.source), h.index + 1, h.loud, std::exp2(h.centroid), h.sub, h.lowMid, h.mid, h.high,
                         h.air, h.flat, h.tonal, h.f0, h.decay, h.bursts);
            for (int b = 0; b < kBoxes; ++b) std::fprintf(stderr, " %.2f", score[i][b]);
            std::fprintf(stderr, "\n");
        }
    std::array<int, kBoxes> box;
    box.fill(-1);
    std::vector<char> used(n, 0);
    for (;;) {
        double best = -0.5;
        int bi = -1, bb = -1;
        for (size_t i = 0; i < n; ++i) {
            if (used[i]) continue;
            for (int b = 0; b < kBoxes; ++b)
                if (box[b] < 0 && score[i][b] > best) {
                    best = score[i][b];
                    bi = int(i);
                    bb = b;
                }
        }
        if (bi < 0) break;
        box[bb] = bi;
        used[size_t(bi)] = 1;
    }
    if (box[kPercBox] < 0) {
        double best = -1.0;
        for (size_t i = 0; i < n; ++i) {
            if (used[i]) continue;
            double nearest = 1e9;
            for (int b = 0; b < kBoxes; ++b)
                if (box[b] >= 0) nearest = std::min(nearest, soundDistance(hits[i], hits[size_t(box[b])]));
            const double v = nearest * (0.4 + 0.6 * up(hits[i].loud, maxLoud - 30.0, maxLoud - 6.0));
            if (v > best) {
                best = v;
                box[kPercBox] = int(i);
            }
        }
    }
    return box;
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
            // a long one-shot (a kick with a long tail, a cymbal): its first attack is the loudest
            // and every later one is at least 12 dB quieter, so the file stays one hit
            std::vector<double> level;
            for (size_t k : st) {
                const size_t e = std::min(x.size(), k + size_t(0.03 * kSr));
                float pk = 0.0f;
                for (size_t i = k; i < e; ++i) pk = std::max(pk, std::fabs(x[i]));
                level.push_back(20.0 * std::log10(pk + 1e-9));
            }
            bool single = !st.empty();
            for (size_t k = 1; k < st.size(); ++k) single &= level[k] <= level[0] - 12.0;
            if (single) {
                Cut h;
                h.source = src;
                h.oneShot = true;
                h.audio = cutHit(x, st[0], std::min(x.size(), st[0] + size_t(kMaxSampleSeconds * kSr)));
                if (!h.audio.empty()) {
                    hits.push_back(std::move(h));
                    ++found;
                }
            }
            for (size_t k = 0; k < st.size() && !single; ++k) {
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
    const auto box = assignRoles(hits);

    std::string dir = outDir;
    while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
    if (!makeDirs(dir)) {
        res.error = "cannot create " + dir;
        return res;
    }
    report(0.95f, "writing");
    std::vector<int> perSource(stems.size(), 0);
    for (int b = 0; b < kBoxes; ++b)
        if (box[b] >= 0) perSource[size_t(hits[size_t(box[b])].source)]++;
    for (int b = 0; b < kBoxes; ++b) {
        if (box[b] < 0) continue;
        Cut& h = hits[size_t(box[b])];
        float peak = 1e-9f;
        for (float v : h.audio) peak = std::max(peak, std::fabs(v));
        for (float& v : h.audio) v *= 0.89f / peak;  // -1 dB
        std::string name = std::to_string(b + 1) + "-" + kRoleNames[b] + " " + stems[size_t(h.source)];
        if (perSource[size_t(h.source)] > 1 || !h.oneShot) {
            char num[16];
            std::snprintf(num, sizeof num, " %02d", h.index + 1);
            name += num;
        }
        if (!writeFloatWav(dir + "/" + name + ".wav", h.audio)) {
            res.error = "cannot write " + name + ".wav";
            return res;
        }
        res.boxes[size_t(b)] = name;
        ++res.hits;
    }
    report(1.0f, "done");
    res.ok = true;
    res.error = notes;
    return res;
}

}  // namespace kette
