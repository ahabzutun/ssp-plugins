// Engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

#include "ahz/Files.h"
#include "ahz/Wav.h"
#include "tmpl/Engine.h"
#include "tmpl/Sound.h"

using namespace tmpl;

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

// one bar of steps, 6000 samples (1/8 s at 48 kHz) per step; returns the left channel
static std::vector<float> renderBar(Engine& e) {
    std::vector<float> out, l(6000), r(6000);
    for (int k = 0; k < kSteps; ++k) {
        e.step();
        e.render(l.data(), r.data(), int(l.size()));
        out.insert(out.end(), l.begin(), l.end());
    }
    return out;
}

int main() {
    test("silent without triggers", [] {
        Engine e;
        e.prepare(48000.0f);
        std::vector<float> l(4800), r(4800);
        e.render(l.data(), r.data(), 4800);
        for (float v : l) CHECK(v == 0.0f);
    });

    test("trigger makes sound that decays to silence", [] {
        Engine e;
        e.prepare(48000.0f);
        Settings s;
        s.decay = 0.1f;
        e.set(s);
        e.trigger(1.0f);
        std::vector<float> l(48000), r(48000);
        e.render(l.data(), r.data(), 48000);
        float early = 0, late = 0;
        for (int i = 0; i < 2400; ++i) early = std::max(early, std::fabs(l[size_t(i)]));
        for (int i = 40000; i < 48000; ++i) late = std::max(late, std::fabs(l[size_t(i)]));
        CHECK(early > 0.1f);
        CHECK(late < 1e-4f);
        for (float v : l) CHECK(std::isfinite(v));
    });

    test("same seed, same pattern", [] {
        Engine a, b;
        a.prepare(48000.0f);
        b.prepare(48000.0f);
        Settings s;
        s.seed = 42;
        a.set(s);
        b.set(s);
        CHECK(renderBar(a) == renderBar(b));
    });

    test("other seed, other pattern", [] {
        int differ = 0;
        Engine a;
        a.prepare(48000.0f);
        Settings s;
        s.seed = 1;
        a.set(s);
        for (uint32_t seed = 2; seed < 10; ++seed) {
            Engine b;
            b.prepare(48000.0f);
            s.seed = seed;
            b.set(s);
            for (int k = 0; k < kSteps; ++k) differ += a.stepFires(k) != b.stepFires(k);
        }
        CHECK(differ > 0);
    });

    test("chance 0 never fires, chance 1 always", [] {
        Engine e;
        e.prepare(48000.0f);
        Settings s;
        s.chance = 0.0f;
        e.set(s);
        renderBar(e);
        CHECK(e.hits() == 0);
        s.chance = 1.0f;
        e.set(s);
        renderBar(e);
        CHECK(e.hits() == uint32_t(kSteps));
    });

    test("reset goes back to step 1", [] {
        Engine e;
        e.prepare(48000.0f);
        e.step();
        e.step();
        CHECK(e.currentStep() == 2);
        e.reset();
        CHECK(e.currentStep() == 0);
    });

    // ---- sounds ----
    const std::string tmp = "/tmp/tmpl-tests";
    ahz::makeDirs(tmp);
    auto sine = [](float hz, float seconds, int rate) {
        std::vector<float> v(size_t(seconds * float(rate)));
        for (size_t i = 0; i < v.size(); ++i) v[i] = 0.25f * std::sin(6.2831853f * hz * float(i) / float(rate));
        return v;
    };

    test("make a sound from two WAVs, load it", [&] {
        std::string err;
        CHECK(ahz::writeWavMono(tmp + "/a.wav", sine(440, 1.0f, 48000), 48000, ahz::WavFormat::Float32, err));
        CHECK(ahz::writeWavMono(tmp + "/b.wav", sine(220, 0.5f, 44100), 44100, ahz::WavFormat::Pcm16Dither, err));
        const auto r = makeSound({ tmp + "/a.wav", tmp + "/b.wav", tmp + "/missing.wav" }, tmp + "/out/ab.wav");
        CHECK(r.ok);
        CHECK(r.sources == 2);
        CHECK(r.error == "1 file not readable");
        CHECK(std::fabs(r.seconds - 1.5f) < 0.01f);  // 44.1 kHz resampled to 48 kHz
        const auto s = loadSound(tmp + "/out/ab.wav", err);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->name == "ab");
        CHECK(s->sampleRate == kSoundRate);
        float peak = 0;
        for (float v : s->audio) peak = std::max(peak, std::fabs(v));
        CHECK(std::fabs(peak - 0.891f) < 0.01f);  // normalised to -1 dBFS
        CHECK(std::fabs(s->audio.front()) < 1e-3f);  // faded in
    });

    test("making stops at 20 s", [&] {
        std::string err;
        CHECK(ahz::writeWavMono(tmp + "/long.wav", sine(100, 15.0f, 48000), 48000, ahz::WavFormat::Float32, err));
        const auto r = makeSound({ tmp + "/long.wav", tmp + "/long.wav" }, tmp + "/out/long.wav");
        CHECK(r.ok);
        CHECK(std::fabs(r.seconds - kMaxSoundSeconds) < 0.01f);
        CHECK(r.error == "cut at 20 s");
    });

    test("nothing readable: no sound", [&] {
        const auto r = makeSound({ tmp + "/missing.wav" }, tmp + "/out/none.wav");
        CHECK(!r.ok);
        std::string err;
        CHECK(loadSound(tmp + "/missing.wav", err) == nullptr);
        CHECK(!err.empty());
    });

    test("a ping plays the sound, at the octave up twice as fast", [&] {
        Sound s;
        s.audio.assign(4800, 0.5f);  // 0.1 s of DC
        Engine e;
        e.prepare(48000.0f);
        Settings set;
        set.decay = 10.0f;
        e.set(set);
        e.setSound(&s);
        e.trigger(1.0f);
        std::vector<float> l(9600), r(9600);
        e.render(l.data(), r.data(), 9600);
        auto length = [&] {
            int n = 0;
            while (n < 9600 && std::fabs(l[size_t(n)]) > 0.1f) ++n;
            return n;
        };
        CHECK(std::abs(length() - 4799) <= 2);
        e.trigger(1.0f, 12.0f);
        e.render(l.data(), r.data(), 9600);
        CHECK(std::abs(length() - 2400) <= 2);
        e.setSound(nullptr);  // back to sines, voices stopped
        e.render(l.data(), r.data(), 9600);
        for (float v : l) CHECK(v == 0.0f);
    });

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
