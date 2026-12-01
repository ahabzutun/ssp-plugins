// Artifact check: how much of a frozen (or morphing) chord is NOT the chord. Freezes a clean
// three-note chord at 1 s and measures, from 3 to 7 s, the power left after removing the three
// tones (a least-squares fit of each tone's sine and cosine), relative to the total: the noise
// floor the engine adds. Live (no freeze) is the reference.
//   sora-residual [size] [overlap]
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sora/Spectral.h"

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr int kSr = 48000;

// power remaining after fitting and subtracting sines at the given frequencies (slowly drifting
// phases are allowed: fit per 100 ms piece)
double residualDb(const std::vector<float>& v, const std::vector<double>& freqs, int from, int to) {
    double total = 0.0, rest = 0.0;
    const int piece = 4800;
    for (int a = from; a + piece <= to; a += piece) {
        std::vector<double> r(v.begin() + a, v.begin() + a + piece);
        for (int pass = 0; pass < 3; ++pass)  // fit all tones a few times (they are not orthogonal per piece)
            for (double f : freqs) {
                double cs = 0, sn = 0, cc = 0, ss = 0;
                for (int i = 0; i < piece; ++i) {
                    const double w = 2 * kPi * f * (a + i) / kSr;
                    cs += r[size_t(i)] * std::cos(w);
                    sn += r[size_t(i)] * std::sin(w);
                    cc += std::cos(w) * std::cos(w);
                    ss += std::sin(w) * std::sin(w);
                }
                const double A = cs / cc, B = sn / ss;
                for (int i = 0; i < piece; ++i) {
                    const double w = 2 * kPi * f * (a + i) / kSr;
                    r[size_t(i)] -= A * std::cos(w) + B * std::sin(w);
                }
            }
        for (int i = 0; i < piece; ++i) {
            total += double(v[size_t(a + i)]) * v[size_t(a + i)];
            rest += r[size_t(i)] * r[size_t(i)];
        }
    }
    return 10.0 * std::log10(rest / total + 1e-30);
}
// Noise floor between the partials: a Blackman-Harris windowed DFT (sidelobes -92 dB) over 1 s at
// frequencies from 60 Hz to 8 kHz that are at least 30 Hz from every tone, averaged, relative to
// the mean tone power. Pitch wander (drift) moves energy only near the tones, so this is the hiss.
double floorDb(const std::vector<float>& v, const std::vector<double>& freqs, int from) {
    const int n = kSr;
    std::vector<double> w(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double x = 2 * kPi * i / (n - 1);
        w[size_t(i)] = 0.35875 - 0.48829 * std::cos(x) + 0.14128 * std::cos(2 * x) - 0.01168 * std::cos(3 * x);
    }
    auto power = [&](double f) {
        double re = 0, im = 0;
        const double dw = 2 * kPi * f / kSr;
        double c = 1, sn = 0;
        const double cd = std::cos(dw), sd = std::sin(dw);
        for (int i = 0; i < n; ++i) {
            const double x = w[size_t(i)] * v[size_t(from + i)];
            re += x * c;
            im -= x * sn;
            const double c2 = c * cd - sn * sd;
            sn = sn * cd + c * sd;
            c = c2;
        }
        return re * re + im * im;
    };
    double tones = 0;
    for (double f : freqs) {
        double best = 0;  // the tone may wander: take the strongest nearby
        for (double d = -6; d <= 6; d += 0.5) best = std::max(best, power(f + d));
        tones += best;
    }
    tones /= double(freqs.size());
    double fl = 0;
    int cnt = 0;
    for (double f = 60; f < 8000; f *= 1.03) {
        bool near = false;
        for (double t : freqs) near = near || std::fabs(f - t) < 30;
        if (near) continue;
        fl += power(f);
        ++cnt;
    }
    return 10 * std::log10(fl / cnt / tones + 1e-30);
}

}  // namespace

int main(int argc, char** argv) {
    const int size = argc > 1 ? std::atoi(argv[1]) : 8192;
    const int overlap = argc > 2 ? std::atoi(argv[2]) : 8;
    const std::vector<double> chord = { 220.0, 277.18, 329.63 };
    const std::vector<double> chord2 = { 293.66, 369.99, 440.0 };
    if (std::getenv("FLOOR"))
        std::printf("N %d overlap %d: noise floor between the partials, dB below a tone (lower = cleaner)\n", size, overlap);
    else
        std::printf("N %d overlap %d: power that is not the chord, dB below the total (lower = cleaner)\n", size, overlap);
    std::printf("%-26s %8s %8s %8s\n", "case", "drift 0", "0.15", "0.5");
    for (int mode = 0; mode < 3; ++mode) {
        std::printf("%-26s", mode == 0 ? "live (reference)" : mode == 1 ? "frozen" : "morph A->B halfway, flow 0");
        for (float drift : { 0.0f, 0.15f, 0.5f }) {
            const int frames = kSr * 8;
            std::vector<float> ch[4];
            for (auto& c : ch) c.assign(static_cast<size_t>(frames), 0.0f);
            for (int i = 0; i < frames; ++i) {
                const bool second = mode == 2 && i >= kSr / 2;
                double x = 0;
                for (double f : (second ? chord2 : chord)) x += 0.15 * std::sin(2 * kPi * f * i / kSr);
                ch[0][size_t(i)] = float(x);
            }
            sora::Spectral s;
            s.prepare(float(kSr), { size, overlap });
            s.setDrift(drift);
            s.setFade(0.05f);
            s.setMorphGlide(0.0f);
            s.setFlow(0.0f);
            s.setFront(1.0f);
            s.setFreezeCaptures(mode != 2);
            for (int at = 0; at < frames; at += 128) {
                if (mode == 2) {
                    if (at == 23040) s.requestCapture(0, 0);
                    if (at == 47104) s.requestCapture(0, 1);
                    if (at >= 48000) s.setMorph(0.5f);
                }
                s.setFreeze(0, mode != 0 && at >= kSr);
                float* io[4] = { ch[0].data() + at, ch[1].data() + at, ch[2].data() + at, ch[3].data() + at };
                s.process(io, 128);
            }
            std::vector<double> f = chord;
            if (mode == 2) f.insert(f.end(), chord2.begin(), chord2.end());
            if (std::getenv("FLOOR"))
                std::printf(" %8.1f", floorDb(ch[0], f, kSr * 4));
            else
                std::printf(" %8.1f", residualDb(ch[0], f, kSr * 3, kSr * 7));
        }
        std::printf("\n");
    }
    return 0;
}
