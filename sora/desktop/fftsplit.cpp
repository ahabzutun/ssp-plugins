// The split transforms of sora::Fft (forward and inverse in pieces): checked against the
// one-piece pffft transforms for every size, then each piece timed on its own (thread CPU time),
// warm and with the caches flushed before each piece, against the one-piece transform.
//   sora-fftsplit [N for the timing = 16384] [repeats = 2000]
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <vector>

#include "sora/Fft.h"

using sora::Fft;

static double now() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return double(t.tv_sec) + 1e-9 * double(t.tv_nsec);
}

// the pieces, as the engine runs them
static void fwdSplit(const Fft& f, const float* x, float* d) {
    const int n = f.size(), q = n / 8, m4 = n / 8 * 2;
    for (int j = 0; j < 4; ++j) { f.fwdGather(x, nullptr, d, j); f.subForward(d, j); }
    f.fwdCombine(d, 0, q / 2);
    f.fwdCombine(d, q / 2, q);
    f.fwdPost(d, 0, m4 / 2 * 1);
    f.fwdPost(d, m4 / 2, m4 + 1);
}
static void invSplit(const Fft& f, float* d, float* out) {
    const int n = f.size(), q = n / 8, m4 = n / 4;
    f.invPre(d, 0, m4 / 2);
    f.invPre(d, m4 / 2, m4 + 1);
    f.invDif(d, 0, q / 2);
    f.invDif(d, q / 2, q);
    for (int j = 0; j < 4; ++j) {
        f.subInverse(d, j);
        const float* s = d + 2 * q * j;
        for (int mm = 0; mm < q; ++mm) {
            out[8 * mm + 2 * j] = s[2 * mm];
            out[8 * mm + 2 * j + 1] = s[2 * mm + 1];
        }
    }
}

int main(int argc, char** argv) {
    const int NT = argc > 1 ? std::atoi(argv[1]) : 16384;
    const int R = argc > 2 ? std::atoi(argv[2]) : 2000;
    bool ok = true;
    for (int n = 128; n <= 16384; n *= 2) {
        Fft f;
        if (!f.init(n)) { std::printf("init %d failed\n", n); return 1; }
        float* x = Fft::allocFloats(n);
        float* ref = Fft::allocFloats(n);
        float* d = Fft::allocFloats(n);
        float* back = Fft::allocFloats(n);
        float* refBack = Fft::allocFloats(n);
        uint32_t seed = 1u + uint32_t(n);
        for (int i = 0; i < n; ++i) {
            seed = seed * 1664525u + 1013904223u;
            x[i] = float(std::sin(0.013 * i) + 0.3 * std::sin(1.7 * i)) + float(seed >> 8) / 8388608.0f - 1.0f;
        }
        f.forward(x, ref);
        fwdSplit(f, x, d);
        double ef = 0, mf = 0;
        for (int i = 0; i < n; ++i) { ef = std::max(ef, double(std::fabs(d[i] - ref[i]))); mf = std::max(mf, double(std::fabs(ref[i]))); }
        // inverse of the reference spectrum (any spectrum: also one not from a real signal's FFT)
        for (int i = 0; i < n; ++i) d[i] = ref[i];
        d[n / 2 + 1] += 3.0f;  // a bin nudged
        for (int i = 0; i < n; ++i) back[i] = d[i];
        f.inverse(back, refBack);
        invSplit(f, d, back);
        double ei = 0, mi = 0;
        for (int i = 0; i < n; ++i) { ei = std::max(ei, double(std::fabs(back[i] - refBack[i]))); mi = std::max(mi, double(std::fabs(refBack[i]))); }
        const bool good = ef / mf < 1e-5 && ei / mi < 1e-5;
        ok = ok && good;
        std::printf("N %5d: forward error %.2g, inverse error %.2g (relative to the peak) %s\n", n, ef / mf, ei / mi,
                    good ? "ok" : "FAILED");
        for (float* p : { x, ref, d, back, refBack }) Fft::freeFloats(p);
    }
    if (!ok) return 1;

    Fft f;
    f.init(NT);
    const int n = NT, q = n / 8, m4 = n / 4;
    float* x = Fft::allocFloats(n);
    float* d = Fft::allocFloats(n);
    float* out = Fft::allocFloats(n);
    for (int i = 0; i < n; ++i) x[i] = float(std::sin(0.013 * i));
    std::vector<char> junk(4 << 20);
    auto flush = [&] { for (size_t i = 0; i < junk.size(); i += 32) junk[i]++; };
    enum { Whole, WholeInv, Gather, SubF, Comb, Post, Pre, Dif, SubI, kT };
    const char* names[kT] = { "pffft forward, one piece", "pffft inverse, one piece", "gather (1/4)", "sub forward (1/4)",
                              "combine (1/2)", "post (1/2)", "pre (1/2)", "dif (1/2)", "sub inverse (1/4)" };
    for (int cold = 0; cold < 2; ++cold) {
        std::printf(cold ? "\nN %d, caches flushed before each piece (us):\n" : "\nN %d, warm (us):\n", n);
        std::vector<double> t[kT], fsum, isum;
        auto time = [&](int k, auto&& fn) { if (cold) flush(); const double t0 = now(); fn(); const double dt = now() - t0; t[k].push_back(dt); return dt; };
        for (int r = 0; r < R; ++r) {
            time(Whole, [&] { f.forward(x, out); });
            time(WholeInv, [&] { f.inverse(out, d); });
            double s = 0;
            for (int j = 0; j < 4; ++j) { s += time(Gather, [&] { f.fwdGather(x, nullptr, d, j); }); s += time(SubF, [&] { f.subForward(d, j); }); }
            s += time(Comb, [&] { f.fwdCombine(d, 0, q / 2); });
            s += time(Comb, [&] { f.fwdCombine(d, q / 2, q); });
            s += time(Post, [&] { f.fwdPost(d, 0, m4 / 2); });
            s += time(Post, [&] { f.fwdPost(d, m4 / 2, m4 + 1); });
            fsum.push_back(s);
            s = 0;
            s += time(Pre, [&] { f.invPre(d, 0, m4 / 2); });
            s += time(Pre, [&] { f.invPre(d, m4 / 2, m4 + 1); });
            s += time(Dif, [&] { f.invDif(d, 0, q / 2); });
            s += time(Dif, [&] { f.invDif(d, q / 2, q); });
            for (int j = 0; j < 4; ++j) s += time(SubI, [&] { f.subInverse(d, j); });
            isum.push_back(s);
        }
        auto stat = [&](const char* name, std::vector<double>& v) {
            std::sort(v.begin(), v.end());
            auto p = [&](double fr) { return 1e6 * v[size_t(fr * double(v.size() - 1))]; };
            std::printf("  %-26s median %6.1f  p90 %6.1f  p99 %6.1f  max %6.1f\n", name, p(0.5), p(0.9), p(0.99), p(1.0));
        };
        for (int k = 0; k < kT; ++k) stat(names[k], t[k]);
        stat("split forward, all pieces", fsum);
        stat("split inverse, all pieces", isum);
    }
    return 0;
}
