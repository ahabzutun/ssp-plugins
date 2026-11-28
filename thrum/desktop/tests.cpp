// Thrum engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

#include "thrum/Compressor.h"

using namespace thrum;

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);    \
            ++failures;                                                      \
        }                                                                    \
    } while (0)
#define CHECK_NEAR(a, b, tol)                                                                   \
    do {                                                                                        \
        const double a_ = (a), b_ = (b);                                                        \
        if (!(std::fabs(a_ - b_) <= (tol))) {                                                   \
            std::printf("  FAIL %s:%d  %s = %.5f, expected %.5f +- %g\n", __FILE__, __LINE__, #a, \
                        a_, b_, double(tol));                                                   \
            ++failures;                                                                         \
        }                                                                                       \
    } while (0)

static void test(const char* name, const std::function<void()>& f) {
    const int before = failures;
    f();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
}

constexpr double kPi = 3.14159265358979;

struct Quad {
    std::vector<float> c[4];
    explicit Quad(size_t n) {
        for (auto& v : c) v.assign(n, 0.0f);
    }
    size_t size() const { return c[0].size(); }
};

// runs the whole signal in blocks; records band 0..3 GR CV if wanted
static void run(Compressor& comp, Quad& q, int block = 128, std::vector<float>* grCv = nullptr) {
    std::vector<float> g[4];
    for (auto& v : g) v.assign(size_t(block), 0.0f);
    for (size_t pos = 0; pos < q.size(); pos += size_t(block)) {
        const int n = int(std::min(size_t(block), q.size() - pos));
        float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
        float* gr[4] = { g[0].data(), g[1].data(), g[2].data(), g[3].data() };
        comp.process(ch, n, gr);
        if (grCv)
            for (int k = 0; k < 4; ++k) grCv[k].insert(grCv[k].end(), g[k].begin(), g[k].begin() + n);
    }
}

// magnitude (dB) of an impulse response at f
static double magDb(const std::vector<float>& h, size_t start, double f, double sr) {
    double re = 0, im = 0;
    for (size_t i = start; i < h.size(); ++i) {
        const double w = 2.0 * kPi * f * double(i - start) / sr;
        re += h[i] * std::cos(w);
        im -= h[i] * std::sin(w);
    }
    return 10.0 * std::log10(re * re + im * im + 1e-30);
}

static Settings quiet(int bands) {  // nothing compresses at the levels used below
    Settings s;
    s.bands = bands;
    for (auto& b : s.band) {
        b.thresholdDb = 0.0f;
        b.ratio = 4.0f;
    }
    return s;
}

// impulse response of every lane after a warm-up (the first tick fades in)
static Quad impulse(Compressor& c, double sr, int block = 128) {
    const size_t warm = 2048, len = size_t(sr * 0.25);
    Quad q(warm + len);
    for (int l = 0; l < 4; ++l) q.c[l][warm] = 0.25f;
    run(c, q, block);
    for (auto& v : q.c)
        for (auto& x : v) x *= 4.0f;
    return q;
}

static void sine(Quad& q, int lane, double f, double amp, double sr, size_t from = 0, size_t to = 0) {
    if (to == 0) to = q.size();
    for (size_t i = from; i < to; ++i) q.c[lane][i] = float(amp * std::sin(2.0 * kPi * f * double(i) / sr));
}

static float peakOf(const std::vector<float>& v, size_t from) {
    float p = 0;
    for (size_t i = from; i < v.size(); ++i) p = std::max(p, std::fabs(v[i]));
    return p;
}

static double db(double x) { return 20.0 * std::log10(x); }

int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);  // every line out before a crash (on the SSP)
    test("fast log2 / exp2", [] {
        double worstLog = 0, worstExp = 0;
        for (double x = 1e-6; x < 20.0; x *= 1.013) {
            const float r = lane(log2f4(splat(float(x))), 0);
            worstLog = std::max(worstLog, std::fabs(double(r) - std::log2(x)));
        }
        for (double x = -40.0; x < 10.0; x += 0.0173) {
            const float r = lane(exp2f4(splat(float(x))), 0);
            worstExp = std::max(worstExp, std::fabs(double(r) / std::exp2(x) - 1.0));
        }
        std::printf("    log2 max error %.2e, exp2 max relative error %.2e\n", worstLog, worstExp);
        CHECK(worstLog < 2e-4);
        CHECK(worstExp < 1e-5);
    });

    test("transpose and lane swaps", [] {
        const float a[4] = { 0, 1, 2, 3 }, b[4] = { 4, 5, 6, 7 }, c[4] = { 8, 9, 10, 11 }, d[4] = { 12, 13, 14, 15 };
        F4 r0 = load(a), r1 = load(b), r2 = load(c), r3 = load(d);
        transpose(r0, r1, r2, r3);
        CHECK(lane(r0, 1) == 4 && lane(r0, 3) == 12 && lane(r2, 0) == 2 && lane(r3, 2) == 11);
        CHECK(lane(swapPairs(load(a)), 0) == 1 && lane(swapPairs(load(a)), 2) == 3);
        CHECK(lane(swapHalves(load(a)), 0) == 2 && lane(swapHalves(load(a)), 3) == 1);
    });

    test("tick is ~3 kHz at every sample rate", [] {
        Compressor c;
        c.prepare(48000);
        CHECK(c.tickLength() == 16);
        c.prepare(96000);
        CHECK(c.tickLength() == 32);
        c.prepare(192000);
        CHECK(c.tickLength() == 64);
    });

    test("static curve", [] {
        CHECK_NEAR(Compressor::gainReduction(-10, 4, 0, 48), 0.0, 1e-6);
        CHECK_NEAR(Compressor::gainReduction(10, 4, 0, 48), 7.5, 1e-5);
        CHECK_NEAR(Compressor::gainReduction(0, 4, 12, 48), 1.125, 1e-5);   // middle of the knee
        CHECK_NEAR(Compressor::gainReduction(-6, 4, 12, 48), 0.0, 1e-6);    // knee start
        CHECK_NEAR(Compressor::gainReduction(6, 4, 12, 48), 4.5, 1e-5);     // knee end meets the line
        CHECK_NEAR(Compressor::gainReduction(100, 1000, 0, 6), 6.0, 1e-6);  // range
        CHECK_NEAR(Compressor::gainReduction(10, 1, 6, 48), 0.0, 1e-6);     // 1:1
    });

    test("bands sum flat (allpass) at 48/96/192 kHz, 2/3/4 bands, both block shapes", [] {
        const float xsets[2][3] = { { 150, 1500, 6000 }, { 40, 400, 12000 } };
        double worst = 0;
        for (double sr : { 48000.0, 96000.0, 192000.0 })
            for (int bands = 2; bands <= 4; ++bands)
                for (const auto& xs : xsets)
                    for (int block : { 128, 100 }) {
                        Compressor c;
                        c.prepare(float(sr));
                        Settings s = quiet(bands);
                        s.xover = { { xs[0], xs[1], xs[2] } };
                        c.set(s);
                        const Quad q = impulse(c, sr, block);
                        for (int l = 0; l < 4; l += 3)
                            for (double f = 20; f < 20000; f *= 1.25)
                                worst = std::max(worst, std::fabs(magDb(q.c[l], 2048, f, sr)));
                    }
        std::printf("    largest deviation from flat %.4f dB\n", worst);
        CHECK(worst < 0.01);
    });

    test("bands are separated (> 40 dB two octaves past a crossover)", [] {
        const double sr = 48000;
        // 3 bands, 150 / 1500 Hz
        for (int solo = 0; solo < 3; ++solo) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = quiet(3);
            s.band[size_t(solo)].solo = true;
            c.set(s);
            const Quad q = impulse(c, sr);
            const auto& h = q.c[0];
            if (solo == 0) {
                CHECK_NEAR(magDb(h, 2048, 40, sr), 0.0, 0.5);
                CHECK(magDb(h, 2048, 600, sr) < -40);
                CHECK(magDb(h, 2048, 6000, sr) < -40);
            } else if (solo == 1) {
                CHECK_NEAR(magDb(h, 2048, 474, sr), 0.0, 0.5);
                CHECK(magDb(h, 2048, 37.5, sr) < -40);
                CHECK(magDb(h, 2048, 6000, sr) < -40);
            } else {
                CHECK_NEAR(magDb(h, 2048, 10000, sr), 0.0, 0.5);
                CHECK(magDb(h, 2048, 375, sr) < -40);
            }
        }
        // 4 bands: band 2 lies between 1500 and 6000 Hz
        Compressor c;
        c.prepare(float(sr));
        Settings s = quiet(4);
        s.band[1].solo = true;  // 150..1500
        s.band[2].solo = true;  // 1500..6000: two soloed bands sum
        c.set(s);
        const Quad q = impulse(c, sr);
        CHECK(magDb(q.c[0], 2048, 37.5, sr) < -40);
        CHECK(magDb(q.c[0], 2048, 24000 * 0.99, sr) < -30);
        CHECK_NEAR(magDb(q.c[0], 2048, 400, sr), 0.0, 0.5);
    });

    // 2 bands, X1 at 100 Hz: a 3 kHz sine is all in band 1
    auto oneBand = [](float thr, float ratio) {
        Settings s = quiet(2);
        s.xover[0] = 100.0f;
        s.kneeDb = 0.0f;
        s.band[1].thresholdDb = thr;
        s.band[1].ratio = ratio;
        s.band[1].attackMs = 5.0f;
        s.band[1].releaseMs = 100.0f;
        return s;
    };

    test("steady state follows the curve (peak and RMS), meters and GR CV agree", [&] {
        const double sr = 48000;
        for (Detect d : { Detect::Peak, Detect::Rms }) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = oneBand(-20.0f, 4.0f);
            s.detect = d;
            s.link = Link::All;
            c.set(s);
            Quad q(static_cast<size_t>(sr));
            for (int l = 0; l < 4; ++l) sine(q, l, 3000, 0.5, sr);
            std::vector<float> cv[4];
            run(c, q, 128, cv);
            const double level = d == Detect::Peak ? db(0.5) : db(0.5 / std::sqrt(2.0));
            const double gr = (level + 20.0) * 0.75;
            CHECK_NEAR(db(peakOf(q.c[2], size_t(0.8 * sr))), db(0.5) - gr, 0.5);
            CHECK_NEAR(c.meters().grDb[1][3], gr, 0.5);
            CHECK_NEAR(cv[1].back(), gr / 24.0, 0.03);
            CHECK_NEAR(c.meters().grDb[0][0], 0.0, 0.01);
        }
    });

    test("attack and release times (63 %) within a tick and a half", [&] {
        const double sr = 48000;
        Compressor c;
        c.prepare(float(sr));
        Settings s = oneBand(-30.0f, 1000.0f);
        s.band[1].attackMs = 10.0f;
        s.band[1].releaseMs = 100.0f;
        s.link = Link::Independent;
        c.set(s);
        const int tick = c.tickLength();
        const size_t on = size_t(sr * 0.5), off = size_t(sr * 1.5);
        Quad q(static_cast<size_t>(sr * 2.5));
        sine(q, 0, 3000, 0.1, sr, on, off);  // -20 dB: 10 dB over, ratio inf -> 10 dB
        std::vector<float> gr;
        for (size_t pos = 0; pos < q.size(); pos += size_t(tick)) {
            float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
            c.process(ch, tick);
            gr.push_back(c.meters().grDb[1][0]);
        }
        auto firstTick = [&](size_t from, const std::function<bool(float)>& ok) {
            for (size_t t = from / size_t(tick); t < gr.size(); ++t)
                if (ok(gr[t])) return double((t + 1) * size_t(tick) - from) / sr;
            return -1.0;
        };
        const double full = gr[off / size_t(tick) - 1];
        CHECK_NEAR(full, 10.0, 0.3);
        const double tA = firstTick(on, [&](float g) { return g >= 0.632f * full; });
        const double tR = firstTick(off, [&](float g) { return g <= 0.368f * full; });
        std::printf("    attack %.2f ms, release %.1f ms (set 10 / 100)\n", tA * 1000, tR * 1000);
        CHECK_NEAR(tA, 0.010, 1.5 * tick / sr);
        CHECK_NEAR(tR, 0.100, 1.5 * tick / sr);
    });

    test("link modes: a sine in FL alone", [&] {
        const double sr = 48000;
        auto grs = [&](Link link, float amount) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = oneBand(-30.0f, 4.0f);
            s.link = link;
            s.linkAmount = amount;
            c.set(s);
            Quad q(static_cast<size_t>(sr / 2));
            sine(q, 0, 3000, 0.5, sr);
            run(c, q);
            return c.meters().grDb[1];
        };
        auto on = [](float g) { return g > 10.0f; };
        auto off = [](float g) { return g < 0.1f; };
        auto a = grs(Link::Independent, 1.0f);
        CHECK(on(a[0]) && off(a[1]) && off(a[2]) && off(a[3]));
        a = grs(Link::FrontRear, 1.0f);
        CHECK(on(a[0]) && on(a[1]) && off(a[2]) && off(a[3]));
        a = grs(Link::LeftRight, 1.0f);
        CHECK(on(a[0]) && off(a[1]) && on(a[2]) && off(a[3]));
        a = grs(Link::All, 1.0f);
        CHECK(on(a[0]) && on(a[1]) && on(a[2]) && on(a[3]));
        a = grs(Link::All, 0.5f);
        CHECK_NEAR(a[3], 0.5 * a[0], 0.3);
        a = grs(Link::All, 0.0f);
        CHECK(on(a[0]) && off(a[3]));
    });

    test("mix 0 = the unity sum exactly; bypass = input untouched", [&] {
        const double sr = 48000;
        Quad noise(24000);
        uint32_t r = 1;
        for (auto& v : noise.c)
            for (auto& x : v) {
                r = r * 1664525u + 1013904223u;
                x = 0.3f * (float(r >> 8) / 8388608.0f - 1.0f);
            }
        Compressor ref, dry, by;
        for (Compressor* c : { &ref, &dry, &by }) c->prepare(float(sr));
        ref.set(quiet(3));
        Settings s = quiet(3);
        for (auto& b : s.band) {
            b.thresholdDb = -40.0f;
            b.ratio = 1000.0f;
        }
        s.mix = 0.0f;
        dry.set(s);
        Settings sb = s;
        sb.bypass = true;
        by.set(sb);
        Quad a = noise, b = noise, c = noise;
        run(ref, a);
        run(dry, b);
        run(by, c);
        float worst = 0, worstBy = 0;
        for (int l = 0; l < 4; ++l)
            for (size_t i = 0; i < a.size(); ++i) {
                worst = std::max(worst, std::fabs(a.c[l][i] - b.c[l][i]));
                worstBy = std::max(worstBy, std::fabs(c.c[l][i] - noise.c[l][i]));
            }
        CHECK(worst < 1e-5f);
        CHECK(worstBy == 0.0f);
    });

    test("range caps the reduction; input/output gain", [&] {
        const double sr = 48000;
        Compressor c;
        c.prepare(float(sr));
        Settings s = oneBand(-40.0f, 1000.0f);
        s.rangeDb = 6.0f;
        s.outputDb = -6.0f;
        c.set(s);
        Quad q(static_cast<size_t>(sr / 2));
        for (int l = 0; l < 4; ++l) sine(q, l, 3000, 0.5, sr);
        run(c, q);
        CHECK_NEAR(c.meters().grDb[1][0], 6.0, 0.05);
        CHECK_NEAR(db(peakOf(q.c[0], size_t(0.4 * sr))), db(0.5) - 12.0, 0.3);
        // input gain pushes the same sine further into the curve
        Compressor d;
        d.prepare(float(sr));
        Settings t = oneBand(-20.0f, 4.0f);
        t.inputDb = 6.0f;
        d.set(t);
        Quad p(static_cast<size_t>(sr / 2));
        for (int l = 0; l < 4; ++l) sine(p, l, 3000, 0.25, sr);
        run(d, p);
        CHECK_NEAR(d.meters().grDb[1][0], (db(0.25) + 6.0 + 20.0) * 0.75, 0.5);
    });

    test("silence stays silent; crossover sweeps stay bounded", [&] {
        const double sr = 96000;
        Compressor c;
        c.prepare(float(sr));
        Settings s = quiet(4);
        c.set(s);
        Quad z(48000);
        run(c, z);
        CHECK(peakOf(z.c[0], 0) == 0.0f && peakOf(z.c[3], 0) == 0.0f);
        Quad q(static_cast<size_t>(sr));
        for (int l = 0; l < 4; ++l) sine(q, l, 700, 0.5, sr);
        bool finite = true;
        for (size_t pos = 0; pos < q.size(); pos += 128) {
            const float k = float(pos) / float(q.size());
            s.xover = { { 30.0f + 2000.0f * k, 3000.0f - 2500.0f * k, 15000.0f * (1.0f - k) + 100.0f } };
            c.set(s);
            float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
            c.process(ch, 128);
            for (int l = 0; l < 4; ++l)
                for (int i = 0; i < 128; ++i) finite = finite && std::isfinite(ch[l][i]);
        }
        CHECK(finite);
        CHECK(peakOf(q.c[1], 9600) < 0.75f);
    });

    test("switching and turning hand-set gains does not click", [&] {
        // a 100 Hz sine: its own curvature (second difference) is ~1e-4, a gain step inside one
        // 16-sample tick would show as ~0.03
        const double sr = 48000;
        Compressor c;
        c.prepare(float(sr));
        Settings s = quiet(2);
        s.xover[0] = 1000.0f;
        s.band[0].thresholdDb = -30.0f;  // compressing ~ 12 dB
        s.band[0].ratio = 4.0f;
        c.set(s);
        Quad q(static_cast<size_t>(sr * 4));
        for (int l = 0; l < 4; ++l) sine(q, l, 100, 0.5, sr);
        const int block = 128;
        int changes = 0;
        for (size_t pos = 0; pos < q.size(); pos += block) {
            if (pos > 0 && pos % 4800 < size_t(block)) {  // every 0.1 s: the next switch
                switch (changes++ % 6) {
                    case 0: s.band[1].solo = !s.band[1].solo; break;  // mutes / unmutes band 1 (the sine)
                    case 1: s.band[0].bypass = !s.band[0].bypass; break;
                    case 2: s.band[0].makeupDb = s.band[0].makeupDb == 0.0f ? 6.0f : 0.0f; break;
                    case 3: s.mix = s.mix == 1.0f ? 0.3f : 1.0f; break;
                    case 4: s.inputDb = s.inputDb == 0.0f ? 6.0f : 0.0f; break;
                    case 5: s.bypass = !s.bypass; break;
                }
                c.set(s);
            }
            float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
            c.process(ch, block);
        }
        double worst = 0;
        const auto& y = q.c[0];
        for (size_t i = 4800; i + 2 < y.size(); ++i)
            worst = std::max(worst, std::fabs(double(y[i + 2]) - 2.0 * y[i + 1] + y[i]));
        std::printf("    %d switches, largest second difference %.5f\n", changes, worst);
        CHECK(changes >= 30);
        CHECK(worst < 0.002);
    });

    test("KEY: each band ducks to the key's own band, all lanes alike; audio sums flat", [&] {
        const double sr = 48000;
        Compressor c;
        c.prepare(float(sr));
        Settings s = quiet(3);  // 150 / 1500 Hz
        for (auto& b : s.band) {
            b.thresholdDb = -30.0f;
            b.ratio = 4.0f;
        }
        s.link = Link::Independent;  // the key makes the lanes alike by itself
        c.set(s);
        // audio: quiet (-40 dB) sines in every band, FL only; key: a loud 60 Hz sine (low band only)
        Quad q(static_cast<size_t>(sr / 2));
        for (size_t i = 0; i < q.size(); ++i) {
            const double t = double(i) / sr;
            q.c[0][i] = float(0.01 * (std::sin(2 * kPi * 60 * t) + std::sin(2 * kPi * 500 * t) + std::sin(2 * kPi * 5000 * t)));
        }
        std::vector<float> key(q.size());
        for (size_t i = 0; i < key.size(); ++i) key[i] = float(0.5 * std::sin(2 * kPi * 60 * double(i) / sr));
        for (size_t pos = 0; pos < q.size(); pos += 128) {
            const int n = int(std::min<size_t>(128, q.size() - pos));
            float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
            c.process(ch, n, nullptr, &key[pos]);
        }
        const auto& gr = c.meters().grDb;
        // key's low band at ~-6 dB: 24 dB over -> 18 dB of reduction, in every lane (RR has no audio)
        CHECK_NEAR(gr[0][0], 18.0, 1.0);
        CHECK_NEAR(gr[0][3], gr[0][0], 0.01);
        CHECK(gr[1][0] < 0.5f && gr[2][0] < 0.5f);
        // without the key the quiet audio is never compressed
        Compressor e;
        e.prepare(float(sr));
        e.set(s);
        Quad p(static_cast<size_t>(sr / 2));
        for (int l = 0; l < 4; ++l) sine(p, l, 60, 0.01, sr);
        for (size_t pos = 0; pos < p.size(); pos += 128) {
            const int n = int(std::min<size_t>(128, p.size() - pos));
            float* ch[4] = { &p.c[0][pos], &p.c[1][pos], &p.c[2][pos], &p.c[3][pos] };
            e.process(ch, n);
        }
        CHECK(e.meters().grDb[0][0] < 0.01f);
        // a key that never crosses a threshold leaves the audio's sum flat
        Compressor d;
        d.prepare(float(sr));
        d.set(quiet(4));
        std::vector<float> silentKey(48000 / 4 + 2048, 0.0f);
        Quad h(2048 + 12000);
        for (int l = 0; l < 4; ++l) h.c[l][2048] = 0.25f;
        for (size_t pos = 0; pos < h.size(); pos += 128) {
            const int n = int(std::min<size_t>(128, h.size() - pos));
            float* ch[4] = { &h.c[0][pos], &h.c[1][pos], &h.c[2][pos], &h.c[3][pos] };
            d.process(ch, n, nullptr, &silentKey[pos]);
        }
        for (auto& x : h.c[0]) x *= 4.0f;
        double worst = 0;
        for (double f = 20; f < 20000; f *= 1.25) worst = std::max(worst, std::fabs(magDb(h.c[0], 2048, f, sr)));
        CHECK(worst < 0.01);
    });

    test("lift: quiet material rises toward the threshold, capped by Lift", [&] {
        const double sr = 48000;
        for (float lift : { 6.0f, 18.0f }) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = oneBand(-20.0f, 2.0f);
            s.band[1].liftDb = lift;
            c.set(s);
            Quad q(static_cast<size_t>(sr));
            for (int l = 0; l < 4; ++l) sine(q, l, 3000, 0.01, sr);  // -40 dB: 20 below threshold
            run(c, q);
            // ratio 2: 20 dB below -> 10 dB of lift wanted; 6 caps it
            const double want = std::min(10.0, double(lift));
            CHECK_NEAR(db(peakOf(q.c[0], size_t(0.8 * sr))), -40.0 + want, 0.5);
            CHECK_NEAR(c.meters().liftDb[1], want, 0.5);
            CHECK(c.meters().grDb[1][0] == 0.0f);  // the bars show reduction only
        }
        // above the threshold lift does nothing
        Compressor d;
        d.prepare(float(sr));
        Settings s = oneBand(-20.0f, 4.0f);
        s.band[1].liftDb = 12.0f;
        d.set(s);
        Quad q(static_cast<size_t>(sr));
        for (int l = 0; l < 4; ++l) sine(q, l, 3000, 0.5, sr);
        run(d, q);
        CHECK_NEAR(d.meters().grDb[1][0], (db(0.5) + 20.0) * 0.75, 0.5);
        CHECK(d.meters().liftDb[1] < 0.01f);
    });

    test("range per band (and the global range above it)", [&] {
        const double sr = 48000;
        for (float bandRange : { 3.0f, 48.0f }) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = oneBand(-40.0f, 1000.0f);
            s.band[1].rangeDb = bandRange;
            s.rangeDb = 10.0f;
            c.set(s);
            Quad q(static_cast<size_t>(sr / 2));
            for (int l = 0; l < 4; ++l) sine(q, l, 3000, 0.5, sr);
            run(c, q);
            CHECK_NEAR(c.meters().grDb[1][0], std::min(bandRange, 10.0f), 0.05);
        }
    });

    test("auto release: short peaks let go fast, sustained reduction at the set time", [&] {
        const double sr = 48000;
        auto releaseAfter = [&](double burst, float autoRel) {
            Compressor c;
            c.prepare(float(sr));
            Settings s = oneBand(-30.0f, 1000.0f);
            s.band[1].attackMs = 1.0f;
            s.band[1].releaseMs = 300.0f;
            s.autoRelease = autoRel;
            s.link = Link::Independent;
            c.set(s);
            const int tick = c.tickLength();
            const size_t on = 4800, off = on + static_cast<size_t>(burst * sr);
            Quad q(off + static_cast<size_t>(sr * 1.5));
            sine(q, 0, 3000, 0.1, sr, on, off);  // 10 dB over -> 10 dB
            std::vector<float> gr;
            for (size_t pos = 0; pos + size_t(tick) <= q.size(); pos += size_t(tick)) {
                float* ch[4] = { &q.c[0][pos], &q.c[1][pos], &q.c[2][pos], &q.c[3][pos] };
                c.process(ch, tick);
                gr.push_back(c.meters().grDb[1][0]);
            }
            const double full = gr[off / size_t(tick) - 1];
            for (size_t t = off / size_t(tick); t < gr.size(); ++t)
                if (gr[t] <= 0.368 * full) return double((t + 1) * size_t(tick) - off) / sr;
            return -1.0;
        };
        const double fixedShort = releaseAfter(0.03, 0.0f), autoShort = releaseAfter(0.03, 1.0f);
        const double autoLong = releaseAfter(2.0, 1.0f);
        std::printf("    release: fixed %.0f ms, auto after 30 ms %.0f ms, auto after 2 s %.0f ms (set 300)\n",
                    fixedShort * 1000, autoShort * 1000, autoLong * 1000);
        CHECK_NEAR(fixedShort, 0.300, 0.01);
        CHECK(autoShort < 0.100);                    // short peak: much faster
        CHECK(autoLong > 0.200 && autoLong < 0.400); // sustained: close to the set time
    });

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? 1 : 0;
}
