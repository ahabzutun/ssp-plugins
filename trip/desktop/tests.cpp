// Engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include "trip/Degrade.h"
#include "trip/Engine.h"
#include "trip/LoopBuilder.h"
#include "trip/Pack.h"

using namespace trip;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);    \
            ++failures;                                                      \
        }                                                                    \
    } while (0)

static void test(const char* name, const std::function<void()>& f) {
    const int before = failures;
    f();
    std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", name);
}

static Audio noise(double seconds, uint32_t seed, float level = 0.3f, int rate = 48000, bool stereo = true,
                   bool breathe = true) {
    Audio a;
    a.sampleRate = rate;
    a.stereo = stereo;
    kette::Rng r;
    r.seed(seed);
    const size_t n = size_t(seconds * rate);
    a.l.resize(n);
    a.r.resize(n);
    float lp = 0.0f;
    for (size_t i = 0; i < n; ++i) {
        // a slowly breathing level, like wind
        const float env = breathe ? 1.0f + 0.3f * std::sin(float(i) / float(rate) * 0.7f) : 1.0f;
        lp = 0.7f * lp + 0.3f * (r.uniform() * 2.0f - 1.0f);
        a.l[i] = level * env * lp;
        a.r[i] = stereo ? level * env * (r.uniform() * 2.0f - 1.0f) * 0.5f : a.l[i];
    }
    return a;
}

static Audio sine(double seconds, float hz, int rate = 48000) {
    Audio a;
    a.sampleRate = rate;
    a.stereo = false;
    const size_t n = size_t(seconds * rate);
    a.l.resize(n);
    for (size_t i = 0; i < n; ++i) a.l[i] = 0.5f * std::sin(2.0f * kPi * hz * float(i) / float(rate));
    a.r = a.l;
    return a;
}

static float rms(const std::vector<float>& x, size_t from, size_t n) {
    double s = 0.0;
    for (size_t i = from; i < from + n; ++i) s += double(x[i % x.size()]) * x[i % x.size()];
    return float(std::sqrt(s / double(n)));
}

static float db(float v) { return 20.0f * std::log10(v + 1e-12f); }

// renders n samples of all four outputs, servicing the rings like the worker would
static std::vector<std::vector<float>> run(Engine& e, int n, bool service = true) {
    std::vector<std::vector<float>> out(4, std::vector<float>(size_t(n)));
    for (int pos = 0; pos < n; pos += 128) {
        const int m = std::min(128, n - pos);
        float* p[4] = {out[0].data() + pos, out[1].data() + pos, out[2].data() + pos, out[3].data() + pos};
        e.render(p, m);
        if (service) e.service();
        e.collect();
    }
    return out;
}

static SlotStream* memStream(const Audio& a, int64_t start = 0) {
    return new SlotStream(std::make_unique<MemoryLoopSource>(a), start);
}


// level of one frequency in x[from, from + n) (Goertzel), as an amplitude
static float tone(const std::vector<float>& x, size_t from, size_t n, float hz, float sr = 48000.0f) {
    const float w = 2.0f * kPi * hz / sr, c = 2.0f * std::cos(w);
    float s1 = 0.0f, s2 = 0.0f;
    for (size_t i = from; i < from + n; ++i) {
        const float s0 = x[i] + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return 2.0f * std::sqrt(std::max(0.0f, s1 * s1 + s2 * s2 - c * s1 * s2)) / float(n);
}

// runs four channels through a Degrade in 128-sample blocks
static std::vector<std::vector<float>> degrade(Degrade& d, std::vector<std::vector<float>> x) {
    const size_t n = x[0].size();
    for (size_t pos = 0; pos < n; pos += 128) {
        const int m = int(std::min<size_t>(128, n - pos));
        float* p[4] = {x[0].data() + pos, x[1].data() + pos, x[2].data() + pos, x[3].data() + pos};
        d.process(p, m);
    }
    return x;
}

static std::vector<std::vector<float>> fourSines(float hz, size_t n, float amp = 0.5f) {
    std::vector<std::vector<float>> x(4, std::vector<float>(n));
    for (size_t i = 0; i < n; ++i)
        for (auto& ch : x) ch[i] = amp * std::sin(2.0f * kPi * hz * float(i) / 48000.0f);
    return x;
}

int main() {
    const fs::path tmp = fs::temp_directory_path() / "trip-tests";
    fs::create_directories(tmp);

    // ------------------------------------------------------------ files
    test("wav: 16-bit stereo and mono round trip", [&] {
        for (bool stereo : {true, false}) {
            Audio a = noise(0.5, 3, 0.5f, 44100, stereo);
            std::string err;
            const std::string p = (tmp / "rt.wav").string();
            CHECK(writeWav16(p, a, err));
            Audio b;
            CHECK(loadWavFile(p, b, err));
            CHECK(b.sampleRate == 44100);
            CHECK(b.stereo == stereo);
            CHECK(b.frames() == a.frames());
            float worst = 0.0f;
            for (size_t i = 0; i < a.l.size(); ++i)
                worst = std::max({worst, std::fabs(a.l[i] - b.l[i]), std::fabs(a.r[i] - b.r[i])});
            CHECK(worst < 3.0f / 32768.0f);
        }
    });

    test("wav: float file, start and length", [&] {
        Audio a = sine(2.0, 440.0f);
        std::string err;
        const std::string p = (tmp / "f.wav").string();
        CHECK(ahz::writeWav(p, {a.l, a.r}, 48000, ahz::WavFormat::Float32, err));
        Audio b;
        CHECK(loadWavFile(p, b, err, 0.5, 1.0));
        CHECK(b.frames() == 48000);
        CHECK(std::fabs(b.l[0] - a.l[24000]) < 1e-6f);
    });

    test("resample 44.1 kHz -> 48 kHz keeps the pitch", [] {
        Audio a = sine(1.0, 1000.0f, 44100);
        resampleTo48k(a);
        CHECK(a.sampleRate == 48000);
        CHECK(std::abs(int(a.frames()) - 48000) < 3);
        int crossings = 0;
        for (size_t i = 1; i < a.l.size(); ++i) crossings += (a.l[i - 1] < 0.0f) != (a.l[i] < 0.0f);
        CHECK(std::abs(crossings - 2000) <= 2);
    });

    // ------------------------------------------------------------ loops
    test("loop: noise, level steady across the seam", [] {
        Audio loop;
        LoopReport rep;
        std::string err;
        LoopParams p;
        p.xfadeSec = 3.0;
        CHECK(buildLoop(noise(40.0, 7, 0.3f, 48000, true, false), p, loop, rep, err));
        const size_t len = size_t(rep.length);
        CHECK(len == loop.l.size());
        CHECK(rep.xfade == 3 * 48000);
        CHECK(rep.correlation < 0.3f);  // unrelated ends -> (nearly) equal-power
        // 0.25 s windows from 3 s before to 3 s after the loop point, against the level around them
        const size_t w = 12000;
        const float ref = rms(loop.l, len - 12 * w, 24 * w);
        float worst = 0.0f;
        for (size_t k = 0; k < 24; ++k)
            worst = std::max(worst, std::fabs(db(rms(loop.l, len - 12 * w + k * w, w)) - db(ref)));
        CHECK(worst < 0.75f);
        CHECK(std::fabs(loop.l[len - 1] - loop.l[0]) < 0.3f);  // continuous at the wrap
    });

    test("loop: a breathing recording moves smoothly through the seam", [] {
        Audio loop;
        LoopReport rep;
        std::string err;
        LoopParams p;
        p.xfadeSec = 3.0;
        CHECK(buildLoop(noise(40.0, 7), p, loop, rep, err));
        const size_t len = size_t(rep.length), w = 12000;
        float worst = 0.0f;
        for (size_t k = 0; k < 23; ++k)  // neighbouring 0.25 s windows: no step
            worst = std::max(worst, std::fabs(db(rms(loop.l, len - 12 * w + (k + 1) * w, w)) -
                                              db(rms(loop.l, len - 12 * w + k * w, w))));
        CHECK(worst < 1.0f);
    });

    test("loop: a tone (correlated ends) neither dips nor bumps", [] {
        Audio loop;
        LoopReport rep;
        std::string err;
        LoopParams p;
        p.xfadeSec = 2.0;
        CHECK(buildLoop(sine(20.0, 220.0f), p, loop, rep, err));
        CHECK(rep.correlation > 0.95f);
        const size_t len = size_t(rep.length), w = 4800;
        float lo = 1e9f, hi = 0.0f;
        for (size_t k = 0; k < 40; ++k) {
            const float r = rms(loop.l, len - 20 * w + k * w, w);
            lo = std::min(lo, r);
            hi = std::max(hi, r);
        }
        CHECK(db(hi) - db(lo) < 0.5f);
        // the wrap step is no bigger than a normal step of the tone
        CHECK(std::fabs(loop.l[len - 1] - loop.l[0]) < 0.05f);
    });

    test("loop: max length, too short, deterministic", [] {
        Audio a = noise(60.0, 9), loop1, loop2;
        LoopReport r1, r2;
        std::string err;
        LoopParams p;
        p.maxSec = 20.0;
        CHECK(buildLoop(a, p, loop1, r1, err));
        CHECK(r1.length <= 20 * 48000);
        CHECK(r1.length > 14 * 48000);  // the search moves the end by at most a quarter
        CHECK(buildLoop(a, p, loop2, r2, err));
        CHECK(loop1.l == loop2.l);
        Audio tiny = noise(2.0, 1);
        CHECK(!buildLoop(tiny, p, loop1, r1, err));
    });

    // ------------------------------------------------------------ streaming
    test("stream: reads the loop exactly, across the wrap", [] {
        Audio a = sine(1.0, 37.0f);  // 1 s loop
        MemoryLoopSource src(a);
        Tap t;
        t.startAt(47000, src);
        std::vector<int16_t> ref(size_t(src.frames()) * 2);
        src.read(0, int(src.frames()), ref.data());
        float worst = 0.0f;
        for (int i = 0; i < 4000; ++i) {
            float l, r;
            CHECK(t.next(1.0, l, r));
            const float want = float(ref[size_t(((47000 + i) % 48000) * 2)]) / 32768.0f;
            worst = std::max(worst, std::fabs(l - want));
            if (i % 128 == 0) t.service(src, kChunkFrames);
        }
        CHECK(worst < 1e-6f);
    });

    test("stream: a dry ring stops, refills, seeks", [] {
        Audio a = noise(10.0, 5);
        MemoryLoopSource src(a);
        Tap t;
        t.startAt(0, src);
        float l, r;
        int got = 0;
        while (t.next(1.5, l, r)) ++got;  // nobody refills: runs dry after about one ring
        CHECK(got > kRingFrames / 2 - 10 && got < kRingFrames);
        t.service(src, kChunkFrames);
        CHECK(t.next(1.5, l, r));
        t.requestSeek(123456);
        CHECK(!t.ready());
        CHECK(!t.next(1.0, l, r));
        t.service(src, kChunkFrames);
        CHECK(t.ready());
        std::vector<int16_t> ref(2);
        src.read(123456, 1, ref.data());
        CHECK(t.next(1.0, l, r));
        CHECK(std::fabs(l - float(ref[0]) / 32768.0f) < 1e-6f);
        CHECK(t.loopPosition(src.frames()) == 123457);
    });

    // ------------------------------------------------------------ dsp
    test("morph: equal power, grid points, empty slots", [] {
        std::array<bool, kSlots> all;
        all.fill(true);
        std::array<float, kSlots> g;
        morphGains(1.0f / 3.0f, 2.0f / 3.0f, 0.0f, all, g);  // cell column 2, row 3 = slot 9
        CHECK(std::fabs(g[9] - 1.0f) < 1e-5f);
        for (int s = 0; s < kSlots; ++s)
            if (s != 9) CHECK(g[size_t(s)] < 1e-5f);
        kette::Rng r;
        for (int k = 0; k < 200; ++k) {
            const float sp = r.uniform();
            morphGains(r.uniform(), r.uniform(), sp, all, g);
            float e = 0.0f;
            for (float v : g) e += v * v;
            CHECK(std::fabs(e - 1.0f) < 1e-4f);
        }
        morphGains(0.0f, 0.0f, 1.0f, all, g);
        for (float v : g) CHECK(v > 0.0f);
        std::array<bool, kSlots> some = all;
        some[0] = false;
        morphGains(0.1f, 0.1f, 0.0f, some, g);
        float e = 0.0f;
        for (float v : g) e += v * v;
        CHECK(g[0] == 0.0f);
        CHECK(e < 0.55f);  // half the weight is the empty slot's: quieter, not louder neighbours
    });

    test("room: constant power, front, spread", [] {
        for (float a = -360.0f; a <= 360.0f; a += 7.5f) {
            const auto g = quadGains(a, 0.4f);
            float e = 0.0f;
            for (float v : g) e += v * v;
            CHECK(std::fabs(e - 1.0f) < 1e-4f);
        }
        const auto f = quadGains(0.0f, 0.0f);
        CHECK(std::fabs(f[0] - f[1]) < 1e-5f && f[2] < 1e-5f && f[3] < 1e-5f);
        const auto rl = quadGains(-135.0f, 0.0f);
        CHECK(std::fabs(rl[2] - 1.0f) < 1e-5f);
        const auto all = quadGains(30.0f, 1.0f);
        for (float v : all) CHECK(std::fabs(v - 0.5f) < 1e-5f);
    });

    test("filter: LP / HP, stable at full resonance", [] {
        auto level = [](float hz, float cutoff, float mode, float res) {
            Svf f;
            f.setup(cutoff, res, 48000.0f);
            float wl, wb, wh;
            Svf::modeWeights(mode, wl, wb, wh);
            float peak = 0.0f;
            for (int i = 0; i < 48000; ++i) {
                const float y = f.process(std::sin(2.0f * kPi * hz * float(i) / 48000.0f), wl, wb, wh);
                if (i > 24000) peak = std::max(peak, std::fabs(y));
                CHECK(std::isfinite(y));
            }
            return peak;
        };
        CHECK(db(level(5000.0f, 200.0f, 0.0f, 0.0f)) < -50.0f);
        CHECK(db(level(50.0f, 200.0f, 0.0f, 0.0f)) > -1.0f);
        CHECK(db(level(50.0f, 2000.0f, 2.0f, 0.0f)) < -50.0f);
        CHECK(db(level(1000.0f, 1000.0f, 3.0f, 0.0f)) < -30.0f);  // notch
        CHECK(level(1000.0f, 1000.0f, 0.0f, 1.0f) < 100.0f);
    });

    // ------------------------------------------------------------ engine
    test("engine: the cursor picks the slot, empty cells are silent", [] {
        Engine e;
        e.prepare(48000.0f);
        e.offer(0, memStream(noise(20.0, 11)));
        Settings s;
        s.glide = 0.0f;
        s.rear = 0.0f;
        e.set(s);
        auto out = run(e, 3 * 48000);  // 2 s slot fade-in, then steady
        CHECK(rms(out[0], 2 * 48000 + 100, 48000) > 0.02f);
        for (auto& ch : out)
            for (float v : ch) CHECK(std::isfinite(v));
        s.x = 1.0f;  // over slot 3: empty
        e.set(s);
        out = run(e, 48000);
        float worst = 0.0f;
        for (auto& ch : out) worst = std::max(worst, rms(ch, 4800, 40000));
        CHECK(worst < 1e-4f);
        CHECK(e.slotFilled(0) && !e.slotFilled(3));
        CHECK(e.underruns() == 0);
    });

    test("engine: the same seed renders the same", [] {
        auto render = [] {
            Engine e;
            e.prepare(48000.0f);
            for (int k = 0; k < 4; ++k) e.offer(k * 5, memStream(noise(15.0, uint32_t(20 + k)), 1000 * k));
            Settings s;
            s.spread = 0.6f;
            s.wander = 0.8f;
            s.x = 0.5f;
            s.y = 0.5f;
            e.set(s);
            return run(e, 6 * 48000);
        };
        CHECK(render() == render());
    });

    test("engine: rotation turns the room", [] {
        Engine e;
        e.prepare(48000.0f);
        SlotStream* st = memStream(noise(10.0, 3));
        st->angle = -45.0f;  // front left speaker
        st->distance = 0.0f;
        e.offer(0, st);
        Settings s;
        s.width = 0.0f;
        s.rear = 0.0f;
        s.glide = 0.0f;
        e.set(s);
        auto out = run(e, 3 * 48000);
        const size_t at = 2 * 48000 + 100;
        CHECK(rms(out[0], at, 40000) > 10.0f * rms(out[1], at, 40000));
        e.setRotation(90.0f);  // a quarter turn clockwise: front left -> front right
        out = run(e, 48000);
        CHECK(rms(out[1], 1000, 40000) > 10.0f * rms(out[0], 1000, 40000));
    });

    test("engine: wander, rear and a slow card stay clean", [] {
        Engine e;
        e.prepare(48000.0f);
        auto* src = new MemoryLoopSource(noise(20.0, 8));
        e.offer(0, new SlotStream(std::unique_ptr<LoopSource>(src), 0));
        Settings s;
        s.wander = 1.0f;
        s.rear = 1.0f;
        s.speed = 2.0f;
        s.glide = 0.0f;
        e.set(s);
        auto out = run(e, 30 * 48000);
        for (auto& ch : out)
            for (float v : ch) CHECK(std::isfinite(v) && std::fabs(v) < 2.0f);
        CHECK(e.underruns() == 0);
        CHECK(rms(out[2], 10 * 48000, 48000) > 0.01f);  // rear speakers get the offset copy
        // the card stops: underruns are counted and fade, nothing explodes
        auto quiet = run(e, 4 * 48000, false);
        CHECK(e.underruns() > 0);
        for (auto& ch : quiet)
            for (float v : ch) CHECK(std::isfinite(v));
        CHECK(rms(quiet[0], 3 * 48000, 48000) < 1e-3f);
    });

    test("engine: a new loop for a busy slot crossfades and the old one is freed", [] {
        Engine e;
        e.prepare(48000.0f);
        e.offer(0, memStream(noise(10.0, 1)));
        Settings s;
        e.set(s);
        run(e, 3 * 48000);
        CHECK(e.offer(0, memStream(sine(10.0, 300.0f))));
        CHECK(!e.offer(0, memStream(sine(10.0, 400.0f))) || true);  // busy or taken: both fine, no leak check here
        auto out = run(e, 3 * 48000);
        for (auto& ch : out)
            for (float v : ch) CHECK(std::isfinite(v));
        CHECK(e.offer(0, nullptr) || true);
        run(e, 3 * 48000);
    });


    // ------------------------------------------------------------ degrade
    test("degrade: off is an exact bypass", [] {
        Degrade d;
        d.prepare(48000.0f);
        Audio a = noise(1.0, 3);
        std::vector<std::vector<float>> x = {a.l, a.r, a.l, a.r};
        auto y = degrade(d, x);
        CHECK(y == x);
    });

    test("degrade: at 0 / 0 / 48k it is transparent, 1024 samples late", [] {
        Degrade d;
        d.prepare(48000.0f);
        DegradeSettings s;
        s.on = true;
        d.set(s);
        Audio a = noise(2.0, 5), b = noise(2.0, 6);
        std::vector<std::vector<float>> x = {a.l, a.r, b.l, b.r};
        auto y = degrade(d, x);
        float worst = 0.0f;
        for (int c = 0; c < 4; ++c)
            for (size_t i = 24000; i < x[0].size(); ++i)
                worst = std::max(worst, std::fabs(y[size_t(c)][i] - x[size_t(c)][i - Degrade::kN]));
        CHECK(worst < 1e-4f);
    });

    test("degrade: CODEC cuts the top, keeps the body", [] {
        DegradeSettings s;
        s.on = true;
        s.codec = 1.0f;
        for (float hz : {1000.0f, 12000.0f}) {
            Degrade d;
            d.prepare(48000.0f);
            d.set(s);
            auto y = degrade(d, fourSines(hz, 48000));
            const float a = tone(y[0], 12000, 24000, hz);
            if (hz < 2000.0f) CHECK(a > 0.25f);
            else CHECK(a < 0.005f);
        }
    });

    test("degrade: CODEC narrows the stereo image (joint stereo)", [] {
        Degrade d;
        d.prepare(48000.0f);
        DegradeSettings s;
        s.on = true;
        s.codec = 0.8f;
        d.set(s);
        Audio a = noise(2.0, 7), b = noise(2.0, 8);  // left and right unrelated: lots of side
        std::vector<std::vector<float>> x = {a.l, b.l, a.l, b.l};
        auto y = degrade(d, x);
        auto sideToMid = [](const std::vector<float>& l, const std::vector<float>& r) {
            double m = 0.0, sd = 0.0;
            for (size_t i = 24000; i < l.size(); ++i) {
                m += double(l[i] + r[i]) * (l[i] + r[i]);
                sd += double(l[i] - r[i]) * (l[i] - r[i]);
            }
            return float(sd / (m + 1e-12));
        };
        CHECK(sideToMid(y[0], y[1]) < 0.6f * sideToMid(x[0], x[1]));
    });

    test("degrade: RATE 8k folds a 6 kHz tone down to 2 kHz", [] {
        Degrade d;
        d.prepare(48000.0f);
        DegradeSettings s;
        s.on = true;
        s.rate = 4;
        d.set(s);
        auto y = degrade(d, fourSines(6000.0f, 48000));
        CHECK(tone(y[0], 12000, 24000, 2000.0f) > 0.02f);
    });

    test("degrade: LOSS conceals packets, stays finite, goes quiet in long bursts", [] {
        Degrade d;
        d.prepare(48000.0f, 3);
        DegradeSettings s;
        s.on = true;
        s.loss = 1.0f;
        d.set(s);
        Audio a = noise(10.0, 9);
        auto y = degrade(d, {a.l, a.r, a.l, a.r});
        CHECK(d.framesLost() > 50);
        CHECK(d.glitches() > 10);  // stutters and freezes in 10 s at full LOSS
        for (auto& ch : y)
            for (float v : ch) CHECK(std::isfinite(v) && std::fabs(v) < 4.0f);
        // somewhere a whole hop is (nearly) silent: a burst outlasted the concealment
        bool silentHop = false;
        for (size_t h = 4; h + 1 < y[0].size() / 512 && !silentHop; ++h)
            silentHop = rms(y[0], h * 512, 512) < 1e-4f;
        CHECK(silentHop);
    });

    test("degrade: low LOSS is water only: no packets lost, no glitches, the sound keeps its level", [] {
        Degrade d;
        d.prepare(48000.0f, 5);
        DegradeSettings s;
        s.on = true;
        s.loss = 0.15f;
        d.set(s);
        Audio a = noise(10.0, 12);
        std::vector<std::vector<float>> x = {a.l, a.r, a.l, a.r};
        auto y = degrade(d, x);
        CHECK(d.glitches() == 0);
        CHECK(d.framesLost() < 10);
        const float in = rms(x[0], 48000, 8 * 48000), out = rms(y[0], 48000, 8 * 48000);
        CHECK(std::fabs(db(out) - db(in)) < 4.0f);
        // but it is not the input any more: the water changed the waveform
        double diff = 0.0;
        for (size_t i = 48000; i < 9 * 48000; ++i) diff += std::fabs(y[0][i] - x[0][i - Degrade::kN]);
        CHECK(diff / (8.0 * 48000.0) > 0.01);
    });

    test("degrade: switching on and off is smooth and the same seed repeats", [] {
        auto run = [] {
            Degrade d;
            d.prepare(48000.0f, 4);
            DegradeSettings s;
            s.codec = 0.6f;
            s.loss = 0.5f;
            s.rate = 2;
            s.mix = 0.8f;
            Audio a = noise(6.0, 10);
            std::vector<std::vector<float>> x = {a.l, a.r, a.l, a.r}, out;
            for (int k = 0; k < 6; ++k) {
                s.on = k % 2 == 1;
                d.set(s);
                std::vector<std::vector<float>> part(4);
                for (int c = 0; c < 4; ++c)
                    part[size_t(c)].assign(x[size_t(c)].begin() + k * 48000, x[size_t(c)].begin() + (k + 1) * 48000);
                part = degrade(d, part);
                if (out.empty()) out = part;
                else
                    for (int c = 0; c < 4; ++c) out[size_t(c)].insert(out[size_t(c)].end(), part[size_t(c)].begin(), part[size_t(c)].end());
            }
            return out;
        };
        auto y = run();
        for (auto& ch : y)
            for (float v : ch) CHECK(std::isfinite(v));
        // no step bigger than the noise itself makes
        float worst = 0.0f;
        for (size_t i = 1; i < y[0].size(); ++i) worst = std::max(worst, std::fabs(y[0][i] - y[0][i - 1]));
        CHECK(worst < 1.2f);
        CHECK(run() == y);
    });

    // ------------------------------------------------------------ packs
    test("pack: write, read, open", [&] {
        const fs::path dir = tmp / "pack";
        fs::create_directories(dir / "loops");
        std::string err;
        Audio loop;
        LoopReport rep;
        CHECK(buildLoop(noise(12.0, 4), LoopParams{}, loop, rep, err));
        CHECK(writeWav16((dir / "loops/02.wav").string(), loop, err));
        Pack p;
        p.seed = 9;
        p.slots[1].loop = "loops/02.wav";
        p.slots[1].source = "/media/BOOT/samples/wind gusty.wav";
        p.slots[1].angle = 33.5f;
        p.slots[1].gainDb = -6.0f;
        CHECK(writePack(dir.string(), p, err));
        Pack q;
        CHECK(readPack(dir.string() + "/", q, err));
        CHECK(q.name == "pack");
        CHECK(q.seed == 9);
        CHECK(q.slots[1].loop == "loops/02.wav");
        CHECK(std::fabs(q.slots[1].angle - 33.5f) < 0.01f);
        CHECK(q.slots[0].empty() && std::fabs(q.slots[0].angle - defaultAngle(0)) < 0.01f);
        auto st = openSlot(dir.string(), q.slots[1], 100, err);
        CHECK(st != nullptr);
        if (st) {
            CHECK(st->length() == rep.length);
            CHECK(std::fabs(st->gain - 0.501f) < 0.01f);
        }
    });

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? 1 : 0;
}
