// Engine tests for Sora's Spectral (plain asserts, run by scripts/test.sh).
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "sora/Fft.h"
#include "sora/Spectral.h"

using sora::Spectral;
using sora::SpectralConfig;
using Buf = std::vector<std::vector<float>>;

namespace {

constexpr float kSr = 48000.0f;
constexpr double kPi = 3.14159265358979323846;
int failures = 0;

#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            std::printf("FAIL %s:%d  ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
            ++failures;                                   \
        }                                                 \
    } while (0)

Buf silence(int frames) { return Buf(sora::kChannels, std::vector<float>(size_t(frames), 0.0f)); }

void noise(std::vector<float>& v, uint32_t seed, float amp) {
    for (auto& x : v) {
        seed = seed * 1664525u + 1013904223u;
        x = amp * (float(seed >> 8) / 8388608.0f - 1.0f);
    }
}

void sine(std::vector<float>& v, double hz, float amp, int from = 0, int to = -1) {
    if (to < 0) to = int(v.size());
    for (int i = from; i < to; ++i) v[size_t(i)] = amp * float(std::sin(2.0 * kPi * hz * i / kSr));
}

// Runs the engine over the whole buffer in blocks; returns the output. `each` runs before every
// block with the block's start sample (set freezes there).
template <typename F>
Buf run(Spectral& s, const Buf& in, int block, F each) {
    Buf out = in;
    const int frames = int(in[0].size());
    for (int at = 0; at < frames; at += block) {
        each(at);
        const int n = std::min(block, frames - at);
        float* io[sora::kChannels];
        for (int c = 0; c < sora::kChannels; ++c) io[c] = out[size_t(c)].data() + at;
        s.process(io, n);
    }
    return out;
}
Buf run(Spectral& s, const Buf& in, int block) {
    return run(s, in, block, [](int) {});
}

double rms(const std::vector<float>& v, int from, int to) {
    double e = 0.0;
    for (int i = from; i < to; ++i) e += double(v[size_t(i)]) * v[size_t(i)];
    return std::sqrt(e / std::max(1, to - from));
}

// Frequency by counting rising zero crossings with linear interpolation.
double frequency(const std::vector<float>& v, int from, int to) {
    double first = -1.0, last = -1.0;
    int count = 0;
    for (int i = from + 1; i < to; ++i) {
        const float a = v[size_t(i - 1)], b = v[size_t(i)];
        if (a < 0.0f && b >= 0.0f) {
            const double x = (i - 1) + double(-a) / double(b - a);
            if (first < 0.0) first = x;
            last = x;
            ++count;
        }
    }
    return count > 1 ? (count - 1) * kSr / (last - first) : 0.0;
}

Spectral* make(int size, int overlap) {
    auto* s = new Spectral();
    const bool ok = s->prepare(kSr, SpectralConfig{ size, overlap });
    assert(ok);
    (void)ok;
    return s;
}

// ---- tests ----

void testFft() {
    sora::Fft f;
    CHECK(f.init(1024), "fft init");
    CHECK(!f.init(1000), "fft must refuse 1000");
    CHECK(f.init(2048), "fft re-init");
    float* x = sora::Fft::allocFloats(2048);
    float* y = sora::Fft::allocFloats(2048);
    for (int i = 0; i < 2048; ++i) x[i] = float(std::sin(2.0 * kPi * 5.0 * i / 2048.0));
    f.forward(x, y);
    // a sine with 5 cycles: all energy in bin 5 (imaginary part -N/2)
    CHECK(std::fabs(y[11] + 1024.0f) < 1e-2f, "bin 5 im %f", y[11]);
    CHECK(std::fabs(y[2 * 7]) < 1e-2f && std::fabs(y[0]) < 1e-2f, "other bins empty");
    f.inverse(y, y);
    double err = 0.0;
    for (int i = 0; i < 2048; ++i) err = std::max(err, double(std::fabs(y[i] / 2048.0f - x[i])));
    CHECK(err < 1e-5, "fft round trip error %g", err);
    sora::Fft::freeFloats(x);
    sora::Fft::freeFloats(y);
}

void testConfig() {
    Spectral s;
    CHECK(!s.prepare(kSr, { 3000, 8 }), "size must be a power of two");
    CHECK(!s.prepare(kSr, { 512, 8 }), "size too small");
    CHECK(!s.prepare(kSr, { 8192, 2 }), "overlap 2 refused");
    CHECK(s.prepare(kSr, { 8192, 8 }), "8192 / 8");
    CHECK(s.latency() == 8192 + 1024, "latency %d", s.latency());
    CHECK(s.hop() == 1024, "hop %d", s.hop());
}

// Nothing engaged: output = input delayed by latency(), to -100 dB.
void testIdentity() {
    const int sizes[] = { 1024, 4096, 16384 };
    const int overlaps[] = { 4, 8, 16 };
    for (int n : sizes)
        for (int o : overlaps) {
            Spectral* s = make(n, o);
            s->setDrift(0.0f);
            const int frames = 4 * n + 4096;
            Buf in = silence(frames);
            for (int c = 0; c < sora::kChannels; ++c) noise(in[size_t(c)], 17u + c, 0.5f);
            const Buf out = run(*s, in, 128);
            const int lat = s->latency();
            double err = 0.0;
            for (int c = 0; c < sora::kChannels; ++c)
                for (int i = 2 * n + lat; i < frames; ++i)
                    err = std::max(err, double(std::fabs(out[size_t(c)][size_t(i)] - in[size_t(c)][size_t(i - lat)])));
            CHECK(err < 1e-5, "identity N %d overlap %d: max error %g", n, o, err);
            delete s;
        }
}

// The same output for any host block size (jobs split blocks at their exact sample).
void testBlockSizes() {
    const int frames = 48000 * 2;
    Buf in = silence(frames);
    for (int c = 0; c < sora::kChannels; ++c) noise(in[size_t(c)], 99u + c, 0.3f);
    auto same = [&](const Buf& a, const Buf& b) {
        for (int c = 0; c < sora::kChannels; ++c)
            for (int i = 0; i < frames; ++i)
                if (a[size_t(c)][size_t(i)] != b[size_t(c)][size_t(i)]) return false;
        return true;
    };
    // without freezes: any block size
    Buf ref;
    const int blocks[] = { 128, 77, 256, 1000 };
    for (int b : blocks) {
        Spectral* s = make(4096, 8);
        s->setDrift(0.4f);
        const Buf out = run(*s, in, b);
        if (ref.empty())
            ref = out;
        else
            CHECK(same(out, ref), "block %d differs from block 128", b);
        delete s;
    }
    // with freezes set at block starts both sizes share (multiples of 256)
    Buf withFreeze[2];
    const int fb[2] = { 128, 256 };
    for (int k = 0; k < 2; ++k) {
        Spectral* s = make(4096, 8);
        s->setDrift(0.4f);
        withFreeze[k] = run(*s, in, fb[k], [&](int at) {
            s->setFreeze(1, at >= 30720 && at < 70144);
            s->setFreeze(2, at >= 51200);
        });
        delete s;
    }
    CHECK(same(withFreeze[0], withFreeze[1]), "freezes: block 256 differs from block 128");
}

// A frozen sine keeps sounding at its pitch and level after the input stops; a live channel next to
// it goes silent (per-channel freeze).
void testFrozenSine() {
    const int sizes[] = { 2048, 8192, 16384 };
    for (int n : sizes) {
        Spectral* s = make(n, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        const int frames = 48000 * 5;
        Buf in = silence(frames);
        sine(in[0], 440.0, 0.5f, 0, 72000);  // stops at 1.5 s
        sine(in[1], 440.0, 0.5f, 0, 72000);
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 48000); });
        const double f = frequency(out[0], 48000 * 3, 48000 * 4);
        const double cents = 1200.0 * std::log2(f / 440.0);
        CHECK(std::fabs(cents) < 1.0, "N %d frozen sine at %.3f Hz (%.2f cents)", n, f, cents);
        const double level = rms(out[0], 48000 * 3, 48000 * 4) / rms(in[0], 24000, 48000);
        CHECK(std::fabs(20.0 * std::log10(level)) < 1.0, "N %d frozen level %.2f dB", n, 20.0 * std::log10(level));
        CHECK(rms(out[1], 48000 * 3, 48000 * 4) < 1e-4, "N %d live channel should be silent", n);
        CHECK(s->frozen(0) && !s->frozen(1), "N %d frozen flags", n);
        delete s;
    }
}

// Freezing a steady sine does not click: the output's largest second difference stays near the
// sine's own (A * w^2).
void testNoClick() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    sine(in[0], 220.0, 0.5f);
    const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 50000 && at < 120000); });
    const double w = 2.0 * kPi * 220.0 / kSr, expect = 0.5 * w * w;
    double worst = 0.0;
    for (int i = 40000; i < frames - 1; ++i) {
        const double d2 = double(out[0][size_t(i + 1)]) - 2.0 * out[0][size_t(i)] + out[0][size_t(i - 1)];
        worst = std::max(worst, std::fabs(d2));
    }
    CHECK(worst < 1.5 * expect, "click: second difference %.3g vs sine %.3g", worst, expect);
    delete s;
}

// After release the channel is live again: output = delayed input.
void testRelease() {
    Spectral* s = make(4096, 8);
    s->setDrift(0.3f);
    s->setFade(0.02f);
    const int frames = 48000 * 3;
    Buf in = silence(frames);
    noise(in[3], 5u, 0.4f);
    const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(3, at >= 30000 && at < 60000); });
    const int lat = s->latency();
    double err = 0.0;
    for (int i = 100000; i < frames; ++i)
        err = std::max(err, double(std::fabs(out[3][size_t(i)] - in[3][size_t(i - lat)])));
    CHECK(err < 1e-5, "live again after release: error %g", err);
    CHECK(!s->frozen(3), "released");
    delete s;
}

// A fully frozen channel skips its analysis.
void testSkip() {
    Spectral* s = make(8192, 8);
    s->setFade(0.01f);
    const int frames = 48000 * 2;
    Buf in = silence(frames);
    for (int c = 0; c < sora::kChannels; ++c) noise(in[size_t(c)], 3u + c, 0.2f);
    run(*s, in, 128, [&](int at) {
        for (int c = 0; c < sora::kChannels; ++c) s->setFreeze(c, at >= 10000);
    });
    const auto& st = s->stats();
    CHECK(st.forwardSkipped > st.forwardJobs, "skipped %llu vs done %llu",
          (unsigned long long)st.forwardSkipped, (unsigned long long)st.forwardJobs);
    CHECK(st.captures == 4, "captures %llu", (unsigned long long)st.captures);
    delete s;
}

// Drift moves phases but keeps the frozen loudness.
void testDriftLevel() {
    double levels[2];
    const float drifts[2] = { 0.0f, 0.8f };
    for (int d = 0; d < 2; ++d) {
        Spectral* s = make(8192, 8);
        s->setDrift(drifts[d]);
        const int frames = 48000 * 4;
        Buf in = silence(frames);
        noise(in[0], 11u, 0.3f);
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 48000); });
        levels[d] = rms(out[0], 48000 * 2, 48000 * 4);
        for (float x : out[0]) CHECK(std::isfinite(x), "non-finite output");
        delete s;
    }
    const double db = 20.0 * std::log10(levels[1] / levels[0]);
    CHECK(std::fabs(db) < 3.0, "drift changed the frozen level by %.2f dB", db);
}

// Frozen sounds keep the loudness of what was captured: noise and a chord, with and without drift
// (phase locking + the loudness loop; before them frozen noise came out 2 dB low, drifting chords 3-5).
void testLoudness() {
    for (int src = 0; src < 2; ++src)
        for (float drift : { 0.0f, 0.5f }) {
            Spectral* s = make(8192, 8);
            s->setDrift(drift);
            s->setFade(0.1f);
            const int frames = 48000 * 6;
            Buf in = silence(frames);
            if (src == 0) {
                noise(in[0], 21u, 0.3f);
            } else {
                sine(in[0], 220.0, 0.2f);
                std::vector<float> b(in[0].size()), c(in[0].size());
                sine(b, 277.18, 0.2f);
                sine(c, 329.63, 0.2f);
                for (size_t i = 0; i < b.size(); ++i) in[0][i] += b[i] + c[i];
            }
            in[1] = in[0];  // channel 1 stays live: the reference
            const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 48000 * 2); });
            const double db = 20.0 * std::log10(rms(out[0], 48000 * 4, 48000 * 6) / rms(out[1], 48000 * 4, 48000 * 6));
            CHECK(std::fabs(db) < 1.0, "%s drift %.1f: frozen %.2f dB from live", src ? "chord" : "noise", drift, db);
            delete s;
        }
}

// ---- layers and morph ----

// Level of one frequency (Goertzel), as an amplitude.
double tone(const std::vector<float>& v, double hz, int from, int to) {
    const double w = 2.0 * kPi * hz / kSr, c = 2.0 * std::cos(w);
    double s1 = 0.0, s2 = 0.0;
    for (int i = from; i < to; ++i) {
        const double s0 = v[size_t(i)] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    const double re = s1 - s2 * std::cos(w), im = s2 * std::sin(w);
    return 2.0 * std::sqrt(re * re + im * im) / (to - from);
}

// Plays `before` until 1 s, captures it into layer A, plays `after` until 2 s, captures it into
// layer B, then freezes (stored layers only) and runs `then` per block from 2.5 s on.
template <typename F>
Buf twoLayers(Spectral& s, const std::vector<float>& before, const std::vector<float>& after, int frames, F then) {
    Buf in = silence(frames);
    for (int i = 0; i < frames; ++i) in[0][size_t(i)] = i < 48000 ? before[size_t(i)] : after[size_t(i)];
    s.setFreezeCaptures(false);
    return run(s, in, 128, [&](int at) {
        if (at == 46080) s.requestCapture(0, 0);
        if (at == 94208) s.requestCapture(0, 1);
        s.setFreeze(0, at >= 96000);
        if (at >= 120000) then(at);
    });
}

// Flow: a partial glides in frequency to its partner (log scale) and keeps its level.
void testFlowGlide() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setFront(1.0f);  // the whole spectrum together
    s->setFlow(1.0f);
    s->setMorphGlide(0.0f);
    const int frames = 48000 * 5;
    std::vector<float> a(static_cast<size_t>(frames)), b(static_cast<size_t>(frames));
    sine(a, 440.0, 0.3f);
    sine(b, 660.0, 0.3f);
    const Buf out = twoLayers(*s, a, b, frames, [&](int) { s->setMorph(0.5f); });
    CHECK(s->layerFilled(0, 0) && s->layerFilled(0, 1), "both layers captured");
    // where the morph has reached this partial (front width 1 -> W = 4.02)
    const double u = std::log2(440.0 / 20.0) / std::log2(24000.0 / 20.0);  // the X partial's place
    const double tl = (0.5 * 5.02 - u) / 4.02;
    const double expect = std::exp2(std::log2(440.0) + tl * (std::log2(660.0) - std::log2(440.0)));
    const double f = frequency(out[0], 48000 * 3, 48000 * 5);
    CHECK(std::fabs(1200.0 * std::log2(f / expect)) < 5.0, "flow: %.2f Hz, expected %.2f", f, expect);
    const double db = 20.0 * std::log10(rms(out[0], 48000 * 3, 48000 * 5) / (0.3 / std::sqrt(2.0)));
    CHECK(std::fabs(db) < 1.0, "flow: level %.2f dB", db);
    delete s;
}

// A hard front without flow: below the front the partials are B's, above it still A's.
void testFront() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setFront(0.0f);  // hard edge (W = 0.02)
    s->setFlow(0.0f);
    s->setMorphGlide(0.0f);
    const int frames = 48000 * 5;
    std::vector<float> a(static_cast<size_t>(frames)), b(static_cast<size_t>(frames)), x(static_cast<size_t>(frames));
    sine(a, 300.0, 0.2f);
    sine(x, 3000.0, 0.2f);
    for (size_t i = 0; i < a.size(); ++i) a[i] += x[i];
    sine(b, 400.0, 0.2f);
    sine(x, 4000.0, 0.2f);
    for (size_t i = 0; i < b.size(); ++i) b[i] += x[i];
    const float t = 0.55f / 1.02f;  // front at 0.55 on the log axis: between 400 Hz and 3 kHz
    const Buf out = twoLayers(*s, a, b, frames, [&](int) { s->setMorph(t); });
    const int f0 = 48000 * 3, f1 = 48000 * 5;
    const double l300 = tone(out[0], 300, f0, f1), l400 = tone(out[0], 400, f0, f1);
    const double l3k = tone(out[0], 3000, f0, f1), l4k = tone(out[0], 4000, f0, f1);
    CHECK(l400 > 0.15 && l3k > 0.15, "front: 400 Hz %.3f and 3 kHz %.3f should sound", l400, l3k);
    CHECK(l300 < 0.01 && l4k < 0.01, "front: 300 Hz %.4f and 4 kHz %.4f should be gone", l300, l4k);
    delete s;
}

// Sweeping the morph (glide over 2 s, flow on) does not click.
void testMorphSweepNoClick() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setFront(0.5f);
    s->setFlow(1.0f);
    s->setMorphGlide(0.7f);
    const int frames = 48000 * 7;
    std::vector<float> a(static_cast<size_t>(frames)), b(static_cast<size_t>(frames));
    sine(a, 440.0, 0.3f);
    sine(b, 660.0, 0.3f);
    const Buf out = twoLayers(*s, a, b, frames, [&](int at) { s->setMorph(at < 48000 * 4 ? 1.0f : 0.0f); });
    const double w = 2.0 * kPi * 660.0 / kSr, bound = 1.5 * 0.3 * w * w;
    double worst = 0.0;
    int at = 0;
    for (int i = 48000 * 2 + 20000; i < frames - 1; ++i) {
        const double d2 = double(out[0][size_t(i + 1)]) - 2.0 * out[0][size_t(i)] + out[0][size_t(i - 1)];
        if (std::fabs(d2) > worst) {
            worst = std::fabs(d2);
            at = i;
        }
    }
    CHECK(worst < bound, "morph sweep: second difference %.3g at %.3f s, bound %.3g", worst, at / double(kSr), bound);
    // and it arrived: 660 Hz at the end of the first sweep
    const double f = frequency(out[0], 48000 * 3 + 24000, 48000 * 4);
    CHECK(std::fabs(f - 660.0) < 1.0, "morph arrived at %.2f Hz", f);
    delete s;
}

// Capturing while fully frozen resumes the analysis just long enough, then plays the new layer.
void testCaptureWhileFrozen() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setMorphGlide(0.0f);
    const int frames = 48000 * 6;
    Buf in = silence(frames);
    sine(in[0], 440.0, 0.3f, 0, 48000 * 2);
    sine(in[0], 660.0, 0.3f, 48000 * 2, frames);
    const Buf out = run(*s, in, 128, [&](int at) {
        s->setFreeze(0, at >= 48000);           // freeze grabs 440 into A
        if (at == 48000 * 3) s->requestCapture(0, 1);  // 660 into B while frozen
        s->setMorph(at >= 48000 * 4 ? 1.0f : 0.0f);
    });
    CHECK(std::fabs(frequency(out[0], 48000 * 2, 48000 * 3) - 440.0) < 1.0, "still 440 while frozen");
    CHECK(std::fabs(frequency(out[0], 48000 * 5, 48000 * 6) - 660.0) < 1.0, "B plays 660");
    CHECK(s->stats().forwardSkipped > 0, "skipped while frozen");
    delete s;
}

// Empty layers are stepped over: A and C filled, position 1 is halfway from A to C.
void testEmptyLayers() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setFront(1.0f);
    s->setFlow(1.0f);
    s->setMorphGlide(0.0f);
    s->setFreezeCaptures(false);
    const int frames = 48000 * 5;
    Buf in = silence(frames);
    sine(in[0], 440.0, 0.3f, 0, 48000);
    sine(in[0], 660.0, 0.3f, 48000, frames);
    const Buf a = run(*s, in, 128, [&](int at) {
        if (at == 46080) s->requestCapture(0, 0);
        if (at == 94208) s->requestCapture(0, 2);
        s->setFreeze(0, at >= 96000);
        s->setMorph(1.0f);
    });
    CHECK(!s->layerFilled(0, 1) && s->layerFilled(0, 2), "B empty, C filled");
    const double u = std::log2(440.0 / 20.0) / std::log2(24000.0 / 20.0);  // the X partial's place
    const double tl = (0.5 * 5.02 - u) / 4.02;
    const double expect = std::exp2(std::log2(440.0) + tl * (std::log2(660.0) - std::log2(440.0)));
    const double f = frequency(a[0], 48000 * 3, 48000 * 5);
    CHECK(std::fabs(1200.0 * std::log2(f / expect)) < 5.0, "A..C halfway: %.2f Hz, expected %.2f", f, expect);
    delete s;
}

// Live use: freeze whenever you like. 30 s of smooth, constantly gliding input on all four
// channels while every channel's freeze flips at random moments (blips of a single block too),
// captures fire at random and the morph jumps around. No NaN, no level blow-up, no clicks (the
// output's second difference never far beyond the input's own).
void testRealtimeAbuse() {
    for (int n : { 2048, 8192 }) {
        Spectral* s = make(n, 8);
        s->setDrift(0.2f);
        s->setFade(0.03f);
        s->setMorphGlide(0.05f);
        s->setFront(0.3f);
        s->setFlow(1.0f);
        const int frames = 48000 * 30;
        Buf in = silence(frames);
        for (int c = 0; c < sora::kChannels; ++c) {
            double ph[3] = { 0, 0, 0 };
            for (int i = 0; i < frames; ++i) {
                const double t = double(i) / kSr;
                double x = 0;
                for (int k = 0; k < 3; ++k) {  // three voices gliding slowly between 150 and 900 Hz
                    const double f = 150.0 * std::exp2(1.3 + 1.2 * std::sin(0.37 * t * (k + 1) + c + 2 * k));
                    ph[k] += 2 * kPi * f / kSr;
                    x += 0.15 * std::sin(ph[k]);
                }
                in[size_t(c)][size_t(i)] = float(x);
            }
        }
        uint32_t seed = 12345u;
        auto rnd = [&]() {
            seed = seed * 1664525u + 1013904223u;
            return float(seed >> 8) / 16777216.0f;
        };
        bool frz[4] = { false, false, false, false };
        const Buf out = run(*s, in, 128, [&](int) {
            for (int c = 0; c < 4; ++c)
                if (rnd() < 0.02f) frz[c] = !frz[c];  // a flip about every 50 blocks, sometimes after 1
            for (int c = 0; c < 4; ++c) s->setFreeze(c, frz[c]);
            if (rnd() < 0.01f) s->requestCapture(int(rnd() * 4) & 3, int(rnd() * 4) & 3);
            if (rnd() < 0.01f) s->setMorph(rnd() * 3.0f);
        });
        // the input's own curvature (gliding sines up to ~900 Hz)
        double inD2 = 0.0, inPeak = 0.0, outPeak = 0.0, worst = 0.0;
        int worstAt = 0, worstCh = 0;
        bool finite = true;
        for (int c = 0; c < 4; ++c)
            for (int i = 1; i + 1 < frames; ++i) {
                const auto& a = in[size_t(c)];
                inD2 = std::max(inD2, std::fabs(double(a[size_t(i + 1)]) - 2.0 * a[size_t(i)] + a[size_t(i - 1)]));
                inPeak = std::max(inPeak, double(std::fabs(a[size_t(i)])));
                const auto& b = out[size_t(c)];
                if (!std::isfinite(b[size_t(i)])) finite = false;
                outPeak = std::max(outPeak, double(std::fabs(b[size_t(i)])));
                if (i > n * 2) {
                    const double d2 = std::fabs(double(b[size_t(i + 1)]) - 2.0 * b[size_t(i)] + b[size_t(i - 1)]);
                    if (d2 > worst) {
                        worst = d2;
                        worstAt = i;
                        worstCh = c;
                    }
                }
            }
        CHECK(finite, "N %d: non-finite output", n);
        CHECK(outPeak < 2.0 * inPeak, "N %d: output peak %.3f vs input %.3f", n, outPeak, inPeak);
        CHECK(worst < 2.0 * inD2, "N %d: click: second difference %.4g (ch %d at %.3f s) vs the input's %.4g", n,
              worst, worstCh, worstAt / double(kSr), inD2);
        CHECK(s->stats().captures > 20, "N %d: captures %llu", n, (unsigned long long)s->stats().captures);
        std::printf("realtime N %d: %llu captures, peak %.3f (input %.3f), worst second difference %.4g (input %.4g)\n", n,
                    (unsigned long long)s->stats().captures, outPeak, inPeak, worst, inD2);
        delete s;
    }
}

// ---- shaping (milestone 4) ----

// Two tones, 250 Hz and 4 kHz (two octaves either side of 1 kHz); returns 20 log10(level 4 kHz /
// level 250 Hz) of channel 0's output, live (ch 0 never frozen) or frozen at 1 s.
template <typename F>
double toneRatioDb(bool frozen, F setup) {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    setup(*s);
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    std::vector<float> b(static_cast<size_t>(frames));
    sine(in[0], 250.0, 0.1f);
    sine(b, 4000.0, 0.1f);
    for (size_t i = 0; i < b.size(); ++i) in[0][i] += b[i];
    const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, frozen && at >= 48000); });
    delete s;
    return 20.0 * std::log10(tone(out[0], 4000, 48000 * 3, frames) / tone(out[0], 250, 48000 * 3, frames));
}

void testTilt() {
    for (bool frozen : { false, true }) {
        const double flat = toneRatioDb(frozen, [](Spectral&) {});
        const double up = toneRatioDb(frozen, [](Spectral& s) { s.setTilt(1.0f); });
        const double down = toneRatioDb(frozen, [](Spectral& s) { s.setTilt(-0.5f); });
        CHECK(std::fabs(flat) < 0.5, "tilt %s flat: %.2f dB", frozen ? "frozen" : "live", flat);
        CHECK(std::fabs(up - 24.1) < 1.0, "tilt %s +1: %.2f dB (expect +24)", frozen ? "frozen" : "live", up);
        CHECK(std::fabs(down + 12.0) < 1.0, "tilt %s -0.5: %.2f dB (expect -12)", frozen ? "frozen" : "live", down);
    }
}

// Thin: a loud tone and one 30 dB quieter; thin 0.8 (threshold -18 dB) removes the quiet one.
void testThin() {
    for (bool frozen : { false, true }) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        s->setThin(0.8f);
        const int frames = 48000 * 4;
        Buf in = silence(frames);
        std::vector<float> b(static_cast<size_t>(frames));
        sine(in[0], 300.0, 0.3f);
        sine(b, 2000.0, 0.0095f);
        for (size_t i = 0; i < b.size(); ++i) in[0][i] += b[i];
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, frozen && at >= 48000); });
        const double loud = 20.0 * std::log10(tone(out[0], 300, 48000 * 3, frames) / 0.3);
        const double quiet = 20.0 * std::log10(tone(out[0], 2000, 48000 * 3, frames) / 0.0095 + 1e-12);
        CHECK(std::fabs(loud) < 1.0, "thin %s: loud tone %.2f dB", frozen ? "frozen" : "live", loud);
        CHECK(quiet < -30.0, "thin %s: quiet tone only %.2f dB down", frozen ? "frozen" : "live", quiet);
        delete s;
    }
}

// Shift: frozen partials retuned by semitones.
void testShift() {
    for (float st : { 7.0f, -12.0f }) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        const int frames = 48000 * 4;
        Buf in = silence(frames);
        sine(in[0], 440.0, 0.3f, 0, 48000 * 2);
        const Buf out = run(*s, in, 128, [&](int at) {
            s->setFreeze(0, at >= 48000);
            if (at >= 48000 * 2) s->setShift(st);
        });
        const double expect = 440.0 * std::exp2(st / 12.0);
        const double f = frequency(out[0], 48000 * 3, frames);
        CHECK(std::fabs(1200.0 * std::log2(f / expect)) < 2.0, "shift %+.0f: %.2f Hz, expected %.2f", double(st), f,
              expect);
        const double db = 20.0 * std::log10(rms(out[0], 48000 * 3, frames) / (0.3 / std::sqrt(2.0)));
        CHECK(std::fabs(db) < 1.0, "shift %+.0f: level %.2f dB", double(st), db);
        delete s;
    }
}

// Blur: a live tone that stops keeps sounding for a while (blur 0.6: ~1.4 s time constant); without
// blur it is gone.
void testBlur() {
    double tail[2];
    for (int b = 0; b < 2; ++b) {
        Spectral* s = make(4096, 8);
        s->setBlur(b ? 0.6f : 0.0f);
        const int frames = 48000 * 3;
        Buf in = silence(frames);
        sine(in[0], 500.0, 0.3f, 0, 48000);  // stops at 1 s
        const Buf out = run(*s, in, 128);
        const int lat = s->latency();
        tail[b] = 20.0 * std::log10(rms(out[0], 48000 + lat + 14400, 48000 + lat + 28800) / (0.3 / std::sqrt(2.0)) + 1e-12);
        delete s;
    }
    CHECK(tail[0] < -80.0, "no blur: tail %.1f dB", tail[0]);
    CHECK(tail[1] > -12.0 && tail[1] < 0.0, "blur 0.6: tail 0.3-0.6 s after the stop %.1f dB", tail[1]);
}

// The screen's bands: a frozen 1 kHz sine of amplitude 0.5 reads -6 dBFS in its column.
void testBands() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    const int frames = 48000 * 2;
    Buf in = silence(frames);
    sine(in[0], 1000.0, 0.5f);
    run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 48000); });
    const float* b = s->bands(0);
    int best = 0;
    for (int c = 1; c < sora::kBands; ++c)
        if (b[c] > b[best]) best = c;
    const int expectCol = int(std::log(1000.0 / 20.0) / std::log(1000.0) * sora::kBands);
    const double db = 10.0 * std::log10(b[best]);
    CHECK(std::abs(best - expectCol) <= 1, "bands: loudest column %d, expected %d", best, expectCol);
    CHECK(std::fabs(db + 6.02) < 1.5, "bands: %.2f dBFS, expected -6", db);
    CHECK(s->bands(1)[best] < 1e-10f, "bands: silent channel shows nothing");
    delete s;
}

// Several instances: a grid phase moves when the steps run, never what comes out (identity and
// latency unchanged, a freeze still holds pitch and level).
void testGridPhase() {
    Spectral* s = make(8192, 8);
    s->setGridPhase(0.37f);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    noise(in[0], 77u, 0.4f);
    sine(in[1], 440.0, 0.3f);
    const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(1, at >= 48000 * 2); });
    const int lat = s->latency();
    double err = 0.0;
    for (int i = 8192 * 2 + lat; i < frames; ++i)
        err = std::max(err, double(std::fabs(out[0][size_t(i)] - in[0][size_t(i - lat)])));
    CHECK(err < 1e-5, "grid phase: identity error %g", err);
    const double f = frequency(out[1], 48000 * 3, frames);
    CHECK(std::fabs(f - 440.0) < 0.5, "grid phase: frozen sine at %.2f Hz", f);
    delete s;
}

// An inactive channel passes the dry signal, delayed, and does no FFT work.
void testInactive() {
    Spectral* s = make(2048, 8);
    for (int c = 1; c < sora::kChannels; ++c) s->setActive(c, false);
    const int frames = 20000;
    Buf in = silence(frames);
    noise(in[2], 1u, 0.5f);
    const Buf out = run(*s, in, 128);
    const int lat = s->latency();
    bool same = true;
    for (int i = lat; i < frames; ++i)
        if (out[2][size_t(i)] != in[2][size_t(i - lat)]) same = false;
    CHECK(same, "inactive channel = delayed dry");
    const auto& st = s->stats();
    CHECK(st.forwardJobs <= st.inverseJobs + 1 && st.forwardJobs < uint64_t(frames / s->hop() + 2),
          "only channel 0 works: %llu jobs", (unsigned long long)st.forwardJobs);
    delete s;
}


// ---- Room (milestone 5a) ----

double power(const Buf& out, int c, int from, int to) {
    const double r = rms(out[size_t(c)], from, to);
    return r * r;
}

// Room with Spread 0 and no rotation puts every partial on its own channel's speaker: same level as
// without Room, nothing on the other outputs.
void testRoomOwnSpeaker() {
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    sine(in[1], 440.0, 0.4f);
    double pw[2] = {}, other = 0.0;
    for (int room = 0; room < 2; ++room) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        s->setAutoLevel(false);
        s->setRoom(room == 1);
        s->setSpread(0.0f);
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(1, at >= 48000); });
        pw[room] = power(out, 1, 48000 * 3, frames);
        if (room == 1)
            for (int c : { 0, 2, 3 }) other = std::max(other, power(out, c, 48000 * 3, frames));
        delete s;
    }
    const double db = 10.0 * std::log10(pw[1] / pw[0]);
    CHECK(std::fabs(db) < 0.3, "room on own speaker: %.2f dB vs room off", db);
    CHECK(other < 1e-6 * pw[0], "room spread 0: other outputs %.3g (own %.3g)", other, pw[0]);
}

// Spread fans the partials out by pitch; constant-power panning keeps the total.
void testRoomSpread() {
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    std::vector<float> t(static_cast<size_t>(frames));
    for (double hz : { 110.0, 440.0, 1760.0, 7040.0 }) {
        sine(t, hz, 0.15f);
        for (int i = 0; i < frames; ++i) in[0][size_t(i)] += t[size_t(i)];
    }
    double ref = 0.0, total = 0.0, each[4] = {};
    for (int room = 0; room < 2; ++room) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        s->setAutoLevel(false);
        s->setRoom(room == 1);
        s->setSpread(1.0f);
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(0, at >= 48000); });
        if (room == 0) {
            ref = power(out, 0, 48000 * 3, frames);
        } else {
            for (int c = 0; c < 4; ++c) total += each[c] = power(out, c, 48000 * 3, frames);
        }
        delete s;
    }
    const double db = 10.0 * std::log10(total / ref);
    CHECK(std::fabs(db) < 0.5, "room spread: total %.2f dB vs room off", db);
    int used = 0;
    for (double e : each) used += e > 0.05 * total;
    CHECK(used >= 3, "room spread 1: %d outputs carry the partials (%.3g %.3g %.3g %.3g)", used, each[0], each[1], each[2], each[3]);
}

// Only the outputs Room may use: a rear channel's freeze lands on the front pair, nothing lost.
void testRoomTwoOutputs() {
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    sine(in[2], 330.0, 0.4f);
    double ref = 0.0, front[2] = {}, rear = 0.0;
    for (int room = 0; room < 2; ++room) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        s->setAutoLevel(false);
        s->setRoom(room == 1);
        s->setOutput(2, false);
        s->setOutput(3, false);
        const Buf out = run(*s, in, 128, [&](int at) { s->setFreeze(2, at >= 48000); });
        if (room == 0) {
            ref = power(out, 2, 48000 * 3, frames);
        } else {
            front[0] = power(out, 0, 48000 * 3, frames);
            front[1] = power(out, 1, 48000 * 3, frames);
            rear = power(out, 2, 48000 * 3, frames);
        }
        delete s;
    }
    const double db = 10.0 * std::log10((front[0] + front[1]) / ref);
    CHECK(std::fabs(db) < 0.3, "room two outputs: front %.2f dB vs room off", db);
    CHECK(front[0] > front[1], "RL sits nearer FL than FR (%.3g vs %.3g)", front[0], front[1]);
    CHECK(rear < 1e-6 * ref, "room: unused output carries %.3g", rear);
}

// Rotation and switching Room on and off while frozen: no clicks.
void testRoomMotion() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.05f);
    s->setSpread(0.5f);
    s->setRotate(1.0f);
    const int frames = 48000 * 8;
    Buf in = silence(frames);
    sine(in[0], 220.0, 0.5f);
    const Buf out = run(*s, in, 128, [&](int at) {
        s->setFreeze(0, at >= 48000);
        s->setRoom(at < 48000 * 6 || (at / 24000) % 2 == 0);  // on, then toggling every 0.5 s
    });
    const double w = 2.0 * kPi * 220.0 / kSr, expect = 0.5 * w * w;
    double worst = 0.0, peak = 0.0;
    for (int c = 0; c < 4; ++c)
        for (int i = 48000 * 2; i < frames - 1; ++i) {
            const auto& v = out[size_t(c)];
            const double d2 = double(v[size_t(i + 1)]) - 2.0 * v[size_t(i)] + v[size_t(i - 1)];
            worst = std::max(worst, std::fabs(d2));
            peak = std::max(peak, double(std::fabs(v[size_t(i)])));
        }
    CHECK(std::isfinite(peak) && peak < 0.8, "room motion: peak %.3f", peak);
    CHECK(worst < 1.5 * expect, "room motion: second difference %.3g vs sine %.3g", worst, expect);
    delete s;
}

// Room: after release the channel is live again (output = delayed input), the others silent;
// a capture while frozen in Room still happens.
void testRoomRelease() {
    Spectral* s = make(4096, 8);
    s->setDrift(0.3f);
    s->setFade(0.02f);
    s->setRoom(true);
    s->setSpread(0.7f);
    s->setRotate(0.5f);
    const int frames = 48000 * 4;
    Buf in = silence(frames);
    noise(in[3], 7u, 0.4f);
    const Buf out = run(*s, in, 128, [&](int at) {
        s->setFreeze(3, at >= 30000 && at < 90000);
        if (at == 60032) s->requestCapture(3, 1);
    });
    const int lat = s->latency();
    double err = 0.0, other = 0.0;
    for (int i = 130000; i < frames; ++i) {
        err = std::max(err, double(std::fabs(out[3][size_t(i)] - in[3][size_t(i - lat)])));
        for (int c = 0; c < 3; ++c) other = std::max(other, double(std::fabs(out[size_t(c)][size_t(i)])));
    }
    CHECK(err < 1e-5, "room: live again after release: error %g", err);
    CHECK(other < 1e-6, "room: others silent after release: %g", other);
    CHECK(s->layerFilled(3, 1), "room: capture while frozen");
    CHECK(!s->frozen(3), "room: released");
    delete s;
}

// The screen's room dots: a frozen sine shows as one dot at its place, with its power.
void testRoomDots() {
    for (int room = 0; room < 2; ++room) {
        Spectral* s = make(8192, 8);
        s->setDrift(0.0f);
        s->setFade(0.05f);
        s->setRoom(room == 1);
        s->setSpread(0.0f);
        const int frames = 48000 * 2;
        Buf in = silence(frames);
        sine(in[2], 440.0, 0.4f);
        run(*s, in, 128, [&](int at) { s->setFreeze(2, at >= 24000); });
        const Spectral::RoomDot* d = s->roomDots(2);
        int n = 0, best = 0;
        for (int k = 0; k < Spectral::kRoomSlots; ++k)
            if (d[k].level > 1e-6f) {
                ++n;
                if (d[k].level > d[best].level) best = k;
            }
        const double db = 10.0 * std::log10(d[best].level / 0.16);
        CHECK(n >= 1 && n <= 2, "room dots: %d slots lit for one sine", n);
        CHECK(std::fabs(db) < 1.5, "room dots: level %.2f dB off", db);
        CHECK(std::fabs(d[best].turn - 0.625f) < 1e-3f, "room dots: RL sits at 0.625, not %.3f", d[best].turn);
        for (int c : { 0, 1, 3 })
            for (int k = 0; k < Spectral::kRoomSlots; ++k) CHECK(s->roomDots(c)[k].level == 0.0f, "room dots: ch %d lit", c);
        delete s;
    }
}

// ---- frosts (milestone 5b) ----

// A captured layer keeps its input: capturing that again (offline) gives the same partials, and the
// offline render of either plays the same chord at the same level.
void testFrostSource() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    const int frames = 48000 * 2;
    Buf in = silence(frames);
    for (double hz : { 220.0, 330.0, 495.0 }) {
        std::vector<float> t(static_cast<size_t>(frames));
        sine(t, hz, 0.15f);
        for (int i = 0; i < frames; ++i) in[1][size_t(i)] += t[size_t(i)];
    }
    run(*s, in, 128, [&](int at) { if (at == 48000) s->requestCapture(1, 2); });
    std::vector<float> src(static_cast<size_t>(2 * 8192));
    const int len = s->layerSource(1, 2, src.data(), int(src.size()));
    CHECK(len > 8192 && len <= 2 * 8192, "frost source: %d samples", len);
    Spectral* o = make(8192, 8);
    CHECK(o->captureAudio(0, 0, src.data(), len, 8), "frost source: captured again");
    CHECK(o->layerSource(0, 0, src.data(), int(src.size())) == 0, "frost source: an offline capture has none");
    std::vector<float> a(96000), b(96000);
    s->renderLayer(1, 2, a.data(), 96000);
    o->renderLayer(0, 0, b.data(), 96000);
    const double ra = rms(a, 0, 48000), want = 0.15 * std::sqrt(1.5);
    CHECK(std::fabs(20.0 * std::log10(ra / want)) < 0.5, "frost render: %.4f vs %.4f", ra, want);
    // the same level once the loudness loop has settled: the recaptured layer starts ~3.5 dB low
    // and takes ~1 s, along a path that depends on the schedule, so compare the second second
    const double sa = rms(a, 48000, 96000), sb = rms(b, 48000, 96000);
    CHECK(std::fabs(20.0 * std::log10(sb / sa)) < 0.3, "frost recapture: %.2f dB", 20.0 * std::log10(sb / sa));
    CHECK(s->layerFilled(1, 2), "frost render keeps the layer");
    delete s;
    delete o;
}

// A frost made at one size loads at another: render at 8192, capture the audio at 16384.
void testFrostOtherSize() {
    Spectral* s = make(8192, 8);
    std::vector<float> x(static_cast<size_t>(48000));
    sine(x, 440.0, 0.4f);
    CHECK(s->captureAudio(0, 0, x.data(), int(x.size())), "frost: capture a sine");
    std::vector<float> wav(static_cast<size_t>(48000 * 2));
    s->renderLayer(0, 0, wav.data(), int(wav.size()));
    Spectral* b = make(16384, 16);
    CHECK(b->captureAudio(3, 1, wav.data(), int(wav.size())), "frost: capture at 16384");
    std::vector<float> y(static_cast<size_t>(48000));
    b->renderLayer(3, 1, y.data(), int(y.size()));
    const double f = frequency(y, 0, 48000), r = rms(y, 0, 48000);
    CHECK(std::fabs(f - 440.0) < 0.5, "frost at 16384: %.2f Hz", f);
    CHECK(std::fabs(20.0 * std::log10(r / (0.4 / std::sqrt(2.0)))) < 0.5, "frost at 16384: rms %.4f", r);
    delete s;
    delete b;
}

// A layer handed over while the channel plays frozen: taken at a hop boundary, no click, and the
// donor gets the old layer back.
void testFrostImport() {
    Spectral* s = make(8192, 8);
    s->setDrift(0.0f);
    s->setFade(0.02f);
    s->setFreezeCaptures(false);
    std::vector<float> x(static_cast<size_t>(48000));
    sine(x, 440.0, 0.3f);
    CHECK(s->captureAudio(0, 0, x.data(), int(x.size())), "import: first layer");
    Spectral* d = make(8192, 8);
    sine(x, 660.0, 0.3f);
    CHECK(d->captureAudio(2, 3, x.data(), int(x.size())), "import: donor layer");
    const int frames = 48000 * 3;
    Buf in = silence(frames);
    bool asked = false;
    const Buf out = run(*s, in, 128, [&](int at) {
        s->setFreeze(0, true);
        if (at >= 48000 && !asked) {
            s->importLayer(0, 0, d, 2, 3);
            asked = true;
        }
    });
    CHECK(!s->importPending(), "import: taken");
    const double f1 = frequency(out[0], 30000, 46000), f2 = frequency(out[0], 80000, 140000);
    CHECK(std::fabs(f1 - 440.0) < 0.5 && std::fabs(f2 - 660.0) < 0.5, "import: %.1f then %.1f Hz", f1, f2);
    double peak = 0.0;
    for (int i = 20000; i < frames; ++i) peak = std::max(peak, double(std::fabs(out[0][size_t(i)])));
    CHECK(peak < 0.45, "import: peak %.3f", peak);
    std::vector<float> back(static_cast<size_t>(24000));
    d->renderLayer(2, 3, back.data(), int(back.size()));
    CHECK(std::fabs(frequency(back, 0, 24000) - 440.0) < 0.5, "import: the donor holds the old layer");
    delete s;
    delete d;
}

}  // namespace

int main() {
    testFft();
    testConfig();
    testIdentity();
    testBlockSizes();
    testFrozenSine();
    testNoClick();
    testRelease();
    testSkip();
    testDriftLevel();
    testLoudness();
    testInactive();
    testFlowGlide();
    testFront();
    testMorphSweepNoClick();
    testCaptureWhileFrozen();
    testEmptyLayers();
    testRealtimeAbuse();
    testTilt();
    testThin();
    testShift();
    testBlur();
    testBands();
    testGridPhase();
    testRoomOwnSpeaker();
    testRoomSpread();
    testRoomTwoOutputs();
    testRoomMotion();
    testRoomRelease();
    testRoomDots();
    testFrostSource();
    testFrostOtherSize();
    testFrostImport();
    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("sora: all tests passed\n");
    return 0;
}
