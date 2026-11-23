// Engine tests, run natively (scripts/test.sh). Plain asserts: no test framework to install.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <vector>

#include "tmpl/Engine.h"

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

    std::printf(failures ? "\n%d check(s) failed\n" : "\nall tests passed\n", failures);
    return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
