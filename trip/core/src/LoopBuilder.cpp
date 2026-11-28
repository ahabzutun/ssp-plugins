#include "trip/LoopBuilder.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace trip {

namespace {

constexpr int kBlock = 2400;  // 50 ms feature blocks
constexpr float kPi = 3.14159265358979f;

float cubic(const std::vector<float>& x, int64_t i, float t) {
    const int64_t n = int64_t(x.size());
    auto at = [&](int64_t k) { return x[size_t(std::clamp<int64_t>(k, 0, n - 1))]; };
    const float y0 = at(i - 1), y1 = at(i), y2 = at(i + 1), y3 = at(i + 2);
    const float c1 = 0.5f * (y2 - y0);
    const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
    const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
    return ((c3 * t + c2) * t + c1) * t + y1;
}

// per 50 ms block: level (dB) and brightness (level of the first difference, dB) of the mono sum
struct Features {
    std::vector<float> level, bright;
    std::vector<double> power;  // mean square per block, for the overall loudness of a stretch
};

Features features(const Audio& a) {
    Features f;
    const int64_t blocks = a.frames() / kBlock;
    f.level.resize(size_t(blocks));
    f.bright.resize(size_t(blocks));
    float prev = 0.0f;
    for (int64_t b = 0; b < blocks; ++b) {
        double s = 0.0, d = 0.0;
        for (int64_t i = b * kBlock; i < (b + 1) * kBlock; ++i) {
            const float m = 0.5f * (a.l[size_t(i)] + a.r[size_t(i)]);
            s += double(m) * m;
            d += double(m - prev) * (m - prev);
            prev = m;
        }
        // floor at -80 dB: silence between sounds shouldn't dominate the comparison
        f.level[size_t(b)] = std::max(-80.0f, 10.0f * std::log10(float(s / kBlock) + 1e-12f));
        f.bright[size_t(b)] = std::max(-80.0f, 10.0f * std::log10(float(d / kBlock) + 1e-12f));
        f.power.push_back(s / kBlock);
    }
    return f;
}

float mono(const Audio& a, int64_t i) { return 0.5f * (a.l[size_t(i)] + a.r[size_t(i)]); }

}  // namespace

void resampleTo48k(Audio& a) {
    if (a.sampleRate == kRate || a.l.empty()) return;
    const double step = double(a.sampleRate) / kRate;
    const int64_t n = int64_t(double(a.frames()) / step);
    std::vector<float> l(static_cast<size_t>(n)), r(static_cast<size_t>(n));
    // downsampling: a gentle one-pole lowpass first, enough against audible aliasing on field recordings
    if (a.sampleRate > kRate) {
        const float c = std::exp(-2.0f * kPi * 20000.0f / float(a.sampleRate));
        float zl = a.l[0], zr = a.r[0];
        for (size_t i = 0; i < a.l.size(); ++i) {
            zl = a.l[i] + c * (zl - a.l[i]);
            zr = a.r[i] + c * (zr - a.r[i]);
            a.l[i] = zl;
            a.r[i] = zr;
        }
    }
    for (int64_t i = 0; i < n; ++i) {
        const double p = double(i) * step;
        const int64_t k = int64_t(p);
        const float t = float(p - double(k));
        l[size_t(i)] = cubic(a.l, k, t);
        r[size_t(i)] = cubic(a.r, k, t);
    }
    a.l.swap(l);
    a.r.swap(r);
    a.sampleRate = kRate;
}

bool buildLoop(Audio src, const LoopParams& params, Audio& loop, LoopReport& report, std::string& error) {
    resampleTo48k(src);
    const int64_t n = src.frames();
    if (n < 3 * kRate) {
        error = "recording too short for a loop (needs 3 s)";
        return false;
    }
    int64_t x = std::max<int64_t>(kBlock, int64_t(params.xfadeSec * kRate));
    x = std::min(x, n / 3);
    x = x / kBlock * kBlock;

    // longest possible loop: the crossfade tail must fit after it
    int64_t longest = n - x;
    if (params.maxSec > 0.0) longest = std::min(longest, int64_t(params.maxSec * kRate));
    longest = std::max(longest, 2 * x);

    // coarse search on the 50 ms grid: the last searchSec first; when the best there is still more
    // than 2 dB louder or quieter overall (a recording that gets louder or quieter towards its end), look further back,
    // up to 40 % of the recording
    const Features f = features(src);
    const int64_t wb = x / kBlock;  // blocks in the crossfade
    const int64_t lastB = longest / kBlock;
    int64_t bestB = lastB;
    float bestScore = 1e30f, bestLevel = 1e30f;
    auto searchDown = [&](int64_t fromB, int64_t toB) {
        for (int64_t b = fromB; b >= toB; --b) {
            if (b + wb > int64_t(f.level.size())) continue;
            // shape: block by block; overall: the average level of the two ends (weighted
            // heavily, a level step at the seam is what you hear first)
            float shape = 0.0f, bright = 0.0f;
            double pTail = 1e-12, pHead = 1e-12;
            for (int64_t j = 0; j < wb; ++j) {
                shape += std::fabs(f.level[size_t(b + j)] - f.level[size_t(j)]);
                bright += std::fabs(f.bright[size_t(b + j)] - f.bright[size_t(j)]);
                pTail += f.power[size_t(b + j)];
                pHead += f.power[size_t(j)];
            }
            const float overall = std::fabs(10.0f * float(std::log10(pTail / pHead)));
            // a small preference for longer loops: equal matches keep more of the recording
            const float score = shape + 0.5f * bright + 4.0f * float(wb) * overall + 0.002f * float(lastB - b);
            if (score < bestScore) {
                bestScore = score;
                bestLevel = overall;
                bestB = b;
            }
        }
    };
    const int64_t search = std::min<int64_t>(int64_t(params.searchSec * kRate), longest / 4);
    const int64_t firstB = std::max<int64_t>((longest - search) / kBlock, 2 * wb);
    searchDown(lastB, firstB);
    if (bestLevel > 2.0f) {
        const int64_t deepB = std::max<int64_t>(int64_t(double(longest) * 0.6) / kBlock, 2 * wb);
        searchDown(firstB - 1, deepB);
    }

    // fine alignment: ±10 ms, best cross-correlation over the first 100 ms
    int64_t len = bestB * kBlock;
    {
        const int64_t w = std::min<int64_t>(4800, x), reach = 480;
        double best = -1e30;
        int64_t bestLen = len;
        for (int64_t d = -reach; d <= reach; ++d) {
            const int64_t cand = len + d;
            if (cand < 2 * x || cand + x > n) continue;
            double c = 0.0;
            for (int64_t i = 0; i < w; ++i) c += double(mono(src, cand + i)) * mono(src, i);
            if (c > best) {
                best = c;
                bestLen = cand;
            }
        }
        len = bestLen;
    }

    // how alike are the two ends over the crossfade
    double sab = 0.0, saa = 0.0, sbb = 0.0;
    for (int64_t i = 0; i < x; ++i) {
        const double h = mono(src, i), t = mono(src, len + i);
        sab += h * t;
        saa += h * h;
        sbb += t * t;
    }
    const float rho = saa > 0.0 && sbb > 0.0 ? float(std::clamp(sab / std::sqrt(saa * sbb), 0.0, 1.0)) : 0.0f;

    loop.sampleRate = kRate;
    loop.stereo = src.stereo;
    loop.l.assign(src.l.begin(), src.l.begin() + len);
    loop.r.assign(src.r.begin(), src.r.begin() + len);
    for (int64_t i = 0; i < x; ++i) {
        const float t = (float(i) + 0.5f) / float(x);
        const float gin = (1.0f - rho) * std::sin(0.5f * kPi * t) + rho * t;
        const float gout = (1.0f - rho) * std::cos(0.5f * kPi * t) + rho * (1.0f - t);
        loop.l[size_t(i)] = src.l[size_t(i)] * gin + src.l[size_t(len + i)] * gout;
        loop.r[size_t(i)] = src.r[size_t(i)] * gin + src.r[size_t(len + i)] * gout;
    }

    report.length = len;
    report.xfade = x;
    report.correlation = rho;
    report.levelDiffDb = 10.0f * std::log10(float((sbb + 1e-12) / (saa + 1e-12)));
    report.movedSec = float(longest - len) / kRate;
    return true;
}

}  // namespace trip
