#include "spore/Analyse.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <fstream>

#include "kette/Kit.h"  // decodeWav / loadWav (Surge's WAV reader)

namespace spore {

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kBwBins = 3;  // bins either side of a peak for the noisiness measure

using cpx = std::complex<float>;

// in-place iterative radix-2 FFT, n a power of two
void fft(std::vector<cpx>& a) {
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = -2.0 * kPi / double(len);
        const cpx wl(float(std::cos(ang)), float(std::sin(ang)));
        for (size_t i = 0; i < n; i += len) {
            cpx w(1.0f, 0.0f);
            for (size_t k = 0; k < len / 2; ++k) {
                const cpx u = a[i + k], v = a[i + k + len / 2] * w;
                a[i + k] = u + v;
                a[i + k + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

struct Peak {
    float freq, amp, ratio;  // ratio: energy around the peak / energy a pure sine would give
    float bin, offset;       // where it sits (for the bandwidth table)
};

// Parabolic interpolation on dB of bins k-1, k, k+1. Returns the fractional offset (-0.5..0.5)
// and the interpolated peak magnitude (linear).
float interpolate(float m0, float m1, float m2, float& mag) {
    const float a = 20.0f * std::log10(std::max(m0, 1e-12f));
    const float b = 20.0f * std::log10(std::max(m1, 1e-12f));
    const float c = 20.0f * std::log10(std::max(m2, 1e-12f));
    const float den = a - 2.0f * b + c;
    const float p = std::fabs(den) > 1e-9f ? std::clamp(0.5f * (a - c) / den, -0.5f, 0.5f) : 0.0f;
    mag = std::pow(10.0f, (b - 0.25f * (a - c) * p) / 20.0f);
    return p;
}

// Energy in bins k-3..k+3 / interpolated peak magnitude^2 for a pure sine with Hann window and
// the same estimator, at offsets 0, 0.05, .. 0.5 bin. Noise around a peak raises the ratio.
std::vector<float> pureRatios(const std::vector<float>& win) {
    const int n = int(win.size());
    std::vector<float> table;
    for (int s = 0; s <= 10; ++s) {
        const double delta = 0.05 * s, centre = 64.0 + delta;
        double mags[2 * kBwBins + 3] = {};
        for (int b = -kBwBins - 1; b <= kBwBins + 1; ++b) {
            double re = 0.0, im = 0.0;
            for (int t = 0; t < n; ++t) {
                const double x = win[size_t(t)] * std::cos(2.0 * kPi * centre * t / n);
                const double ph = -2.0 * kPi * (64 + b) * t / n;
                re += x * std::cos(ph);
                im += x * std::sin(ph);
            }
            mags[b + kBwBins + 1] = std::sqrt(re * re + im * im);
        }
        double energy = 0.0;
        for (int b = -kBwBins; b <= kBwBins; ++b) energy += mags[b + kBwBins + 1] * mags[b + kBwBins + 1];
        float peak;
        interpolate(float(mags[kBwBins]), float(mags[kBwBins + 1]), float(mags[kBwBins + 2]), peak);
        table.push_back(float(energy / (double(peak) * peak)));
    }
    return table;
}

}  // namespace

bool analyse(const float* samples, size_t count, float sampleRate, const AnalyseSettings& sIn, Analysis& out,
             std::string& error, const Progress& progress) {
    AnalyseSettings s = sIn;
    s.resolution = std::clamp(s.resolution, 5.0f, 400.0f);
    s.floorDb = std::clamp(s.floorDb, -120.0f, -10.0f);
    s.maxPartials = std::clamp(s.maxPartials, 1, kLanes);
    if (!samples || count == 0 || sampleRate <= 0.0f) {
        error = "no audio";
        return false;
    }
    count = std::min(count, size_t(double(s.maxSeconds) * sampleRate));
    const float nyq = 0.5f * sampleRate;
    const float hiCut = std::min(s.hiCut, 0.45f * sampleRate), loCut = std::max(s.loCut, 1.0f);

    // window: a Hann main lobe of +-2 bins must fit inside the resolution
    int n = 512;
    while (n < 16384 && 2.0f * sampleRate / float(n) > s.resolution) n <<= 1;
    const int hop = std::max(64, int(std::lround(256.0 * sampleRate / 48000.0)));
    std::vector<float> win(static_cast<size_t>(n));
    double winSum = 0.0;
    for (int t = 0; t < n; ++t) {
        win[size_t(t)] = float(0.5 - 0.5 * std::cos(2.0 * kPi * t / n));
        winSum += win[size_t(t)];
    }
    const float ampScale = float(2.0 / winSum);  // peak magnitude -> sine amplitude
    const std::vector<float> pure = pureRatios(win);
    const float binHz = sampleRate / float(n);

    // pass 1: peaks of every frame (frame k is centred on sample k * hop)
    const int frames = int(count / size_t(hop)) + 1;
    std::vector<std::vector<Peak>> peaks(static_cast<size_t>(frames));
    std::vector<cpx> buf(static_cast<size_t>(n));
    std::vector<float> mag(static_cast<size_t>(n / 2 + 1));
    float loudest = 0.0f;
    const int kLo = std::max(2, int(loCut / binHz)), kHi = std::min(n / 2 - kBwBins - 2, int(hiCut / binHz) + 1);
    for (int f = 0; f < frames; ++f) {
        const long start = long(f) * hop - n / 2;
        for (int t = 0; t < n; ++t) {
            const long i = start + t;
            buf[size_t(t)] = cpx(i >= 0 && size_t(i) < count ? samples[i] * win[size_t(t)] : 0.0f, 0.0f);
        }
        fft(buf);
        for (int k = 0; k <= n / 2; ++k) mag[size_t(k)] = std::abs(buf[size_t(k)]);
        auto& pk = peaks[size_t(f)];
        for (int k = kLo; k < kHi; ++k) {
            const float m = mag[size_t(k)];
            if (m <= mag[size_t(k - 1)] || m < mag[size_t(k + 1)] || m < 1e-7f) continue;
            float pm;
            const float p = interpolate(mag[size_t(k - 1)], m, mag[size_t(k + 1)], pm);
            const float freq = (float(k) + p) * binHz;
            if (freq < loCut || freq > hiCut) continue;
            double energy = 0.0;
            for (int b = -kBwBins; b <= kBwBins; ++b) energy += double(mag[size_t(k + b)]) * mag[size_t(k + b)];
            const float tableX = std::fabs(p) * 20.0f;
            const int ti = std::min(9, int(tableX));
            const float r0 = pure[size_t(ti)] + (pure[size_t(ti + 1)] - pure[size_t(ti)]) * (tableX - float(ti));
            pk.push_back({ freq, pm * ampScale, float(energy / (double(pm) * pm)) / r0, float(k), p });
            loudest = std::max(loudest, pm * ampScale);
        }
        // keep the loudest few for now (the floor is applied once the loudest peak is known)
        if (int(pk.size()) > 4 * s.maxPartials) {
            std::partial_sort(pk.begin(), pk.begin() + 4 * s.maxPartials, pk.end(),
                              [](const Peak& a, const Peak& b) { return a.amp > b.amp; });
            pk.resize(size_t(4 * s.maxPartials));
        }
        if (progress && f % 32 == 0 && !progress(0.8f * float(f) / float(frames))) {
            error = "cancelled";
            return false;
        }
    }
    if (loudest <= 0.0f) {
        error = "silence";
        return false;
    }

    // pass 2: floor, spacing, at most maxPartials per frame; then tracking
    const float floorAmp = loudest * std::pow(10.0f, s.floorDb / 20.0f);
    struct Live {
        size_t track;
        float freq;
        bool matched;
    };
    std::vector<Track> tracks;
    std::vector<std::vector<float>> ratios;  // per track, per point: for the bandwidth
    std::vector<Live> live, next;
    const float dt = float(hop) / sampleRate;
    for (int f = 0; f < frames; ++f) {
        auto& pk = peaks[size_t(f)];
        std::sort(pk.begin(), pk.end(), [](const Peak& a, const Peak& b) { return a.amp > b.amp; });
        std::vector<Peak> keep;
        for (const Peak& p : pk) {
            if (p.amp < floorAmp || int(keep.size()) >= s.maxPartials) break;
            bool close = false;
            for (const Peak& q : keep) close = close || std::fabs(q.freq - p.freq) < s.resolution;
            if (!close) keep.push_back(p);
        }
        const float t = float(f) * dt;
        for (auto& l : live) l.matched = false;
        next.clear();
        for (const Peak& p : keep) {  // loudest first: they get the best continuation
            const float drift = std::max(0.5f * s.resolution, 0.03f * p.freq);
            int best = -1;
            float bestD = drift;
            for (int i = 0; i < int(live.size()); ++i) {
                if (live[size_t(i)].matched) continue;
                const float d = std::fabs(live[size_t(i)].freq - p.freq);
                if (d < bestD) {
                    bestD = d;
                    best = i;
                }
            }
            size_t tr;
            if (best >= 0) {
                live[size_t(best)].matched = true;
                tr = live[size_t(best)].track;
            } else {  // a new track, fading in from the hop before
                tr = tracks.size();
                tracks.push_back({});
                ratios.push_back({});
                tracks[tr].time.push_back(std::max(0.0f, t - dt));
                tracks[tr].freq.push_back(p.freq);
                tracks[tr].amp.push_back(0.0f);
                ratios[tr].push_back(p.ratio);
            }
            tracks[tr].time.push_back(t);
            tracks[tr].freq.push_back(p.freq);
            tracks[tr].amp.push_back(p.amp);
            ratios[tr].push_back(p.ratio);
            next.push_back({ tr, p.freq, false });
        }
        for (const auto& l : live)  // ended: fade out over the next hop
            if (!l.matched) {
                Track& tk = tracks[l.track];
                tk.time.push_back(t);
                tk.freq.push_back(tk.freq.back());
                tk.amp.push_back(0.0f);
                ratios[l.track].push_back(ratios[l.track].back());
            }
        std::swap(live, next);
        if (progress && f % 64 == 0 && !progress(0.8f + 0.2f * float(f) / float(frames))) {
            error = "cancelled";
            return false;
        }
    }
    for (const auto& l : live) {  // still sounding at the end
        Track& tk = tracks[l.track];
        tk.time.push_back(tk.time.back() + dt);
        tk.freq.push_back(tk.freq.back());
        tk.amp.push_back(0.0f);
        ratios[l.track].push_back(ratios[l.track].back());
    }

    // drop short tracks; bandwidth from the smoothed ratio; fundamental
    Analysis a;
    a.sampleRate = sampleRate;
    a.seconds = float(count) / sampleRate;
    float strongest = 0.0f;
    std::vector<std::pair<float, float>> energyPitch;  // per kept track
    for (size_t k = 0; k < tracks.size(); ++k) {
        Track& tk = tracks[k];
        if (tk.time.back() - tk.time.front() < s.minTrackSeconds + 2.0f * dt) continue;
        const auto& r = ratios[k];
        tk.bw.resize(tk.time.size());
        double e = 0.0, fe = 0.0;
        for (size_t i = 0; i < tk.time.size(); ++i) {
            float sum = 0.0f;
            int cnt = 0;
            for (size_t j = (i >= 2 ? i - 2 : 0); j <= std::min(tk.time.size() - 1, i + 2); ++j, ++cnt) sum += r[j];
            // a pure sine gives 1; noise raises it. 1 -> 0, 3 and more -> 1
            tk.bw[i] = std::clamp((sum / float(cnt) - 1.0f) * 0.5f, 0.0f, 1.0f);
            e += double(tk.amp[i]) * tk.amp[i];
            fe += double(tk.amp[i]) * tk.amp[i] * tk.freq[i];
        }
        energyPitch.push_back({ float(e), e > 0.0 ? float(fe / e) : tk.freq.front() });
        strongest = std::max(strongest, float(e));
        a.tracks.push_back(std::move(tk));
    }
    if (a.tracks.empty()) {
        error = "no partials found (try a lower floor or resolution)";
        return false;
    }
    float fund = 1e9f;
    for (const auto& [e, pitch] : energyPitch)
        if (e >= 0.1f * strongest) fund = std::min(fund, pitch);
    a.fundamental = fund < 1e8f ? fund : 110.0f;
    (void)nyq;
    out = std::move(a);
    if (progress) progress(1.0f);
    return true;
}

bool analyseWav(const std::string& path, const AnalyseSettings& settings, Analysis& out, std::string& error,
                const Progress& progress) {
    kette::Sample smp;
    if (!kette::loadWav(path, smp, error, settings.maxSeconds)) return false;
    return analyse(smp.data.data(), smp.data.size(), smp.sampleRate, settings, out, error, progress);
}

std::string utuText(const Analysis& a, const std::string& source, const AnalyseSettings& s) {
    std::string t;
    t.reserve(a.tracks.size() * 4096);
    char num[32];
    auto add = [&](double v) {
        std::snprintf(num, sizeof num, "%.6g", v);
        t += num;
    };
    std::string src;
    for (char c : source)
        if (c != '"' && c != '\\' && static_cast<unsigned char>(c) >= 32) src += c;
    t += "{\n\t\"version\": 1,\n\t\"type\": \"VutuPartials\",\n\t\"source\": \"" + src + "\",\n";
    t += "\t\"made_by\": \"spore-analyse\",\n\t\"resolution\": ";
    add(s.resolution);
    t += ",\n\t\"amp_floor\": ";
    add(s.floorDb);
    t += ",\n\t\"lo_cut\": ";
    add(s.loCut);
    t += ",\n\t\"hi_cut\": ";
    add(s.hiCut);
    t += ",\n\t\"fundamental\": ";
    add(a.fundamental);
    for (size_t k = 0; k < a.tracks.size(); ++k) {
        const Track& tk = a.tracks[k];
        t += ",\n\t\"p" + std::to_string(k) + "\": {";
        auto list = [&](const char* key, const std::vector<float>& v, bool last) {
            t += "\n\t\t\"";
            t += key;
            t += "\": [";
            for (size_t i = 0; i < v.size(); ++i) {
                if (i) t += ", ";
                add(v[i]);
            }
            t += last ? "]" : "],";
        };
        list("time", tk.time, false);
        list("amp", tk.amp, false);
        list("freq", tk.freq, false);
        list("bw", tk.bw, false);
        list("phase", std::vector<float>(tk.time.size(), 0.0f), true);
        t += "\n\t}";
    }
    t += "\n}\n";
    return t;
}

bool writeUtu(const std::string& path, const Analysis& a, const std::string& source, const AnalyseSettings& s,
              std::string& error) {
    const std::string tmp = path + ".part";
    {
        std::ofstream f(tmp, std::ios::binary);
        if (!f) {
            error = "cannot write " + path;
            return false;
        }
        const std::string text = utuText(a, source, s);
        f.write(text.data(), std::streamsize(text.size()));
        if (!f) {
            error = "write failed: " + path;
            return false;
        }
    }
    if (std::rename(tmp.c_str(), path.c_str()) != 0) {  // a half-written map never shows up
        error = "cannot rename to " + path;
        return false;
    }
    return true;
}

}  // namespace spore
