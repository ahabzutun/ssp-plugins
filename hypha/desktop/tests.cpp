// Engine tests on a synthetic pack. No framework: each test prints ok / FAIL.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "schwarm/Engine.h"
#include "schwarm/Pack.h"
#include "schwarm/PackMaker.h"

using namespace schwarm;

namespace {

int failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                   \
            return;                                                       \
        }                                                                 \
    } while (0)

constexpr float kSr = 48000.0f;

// n fragments of decaying tones and noise, homes on a loose grid.
Pack makePack(int n = 24) {
    Pack p;
    p.sampleRate = kSr;
    uint32_t noise = 1234;
    for (int i = 0; i < n; ++i) {
        Fragment f;
        f.start = uint32_t(p.audio.size());
        f.length = uint32_t(kSr * (0.1f + 0.05f * float(i % 6)));
        f.source = i % 2;
        const float hz = 80.0f * float(1 + i % 7);
        for (uint32_t k = 0; k < f.length; ++k) {
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            const float t = float(k) / kSr;
            const float tone = std::sin(6.2831853f * hz * t);
            const float nz = float(noise >> 8) / 8388608.0f - 1.0f;
            p.audio.push_back((i % 3 ? tone : nz) * std::exp(-t * 12.0f) * 0.8f);
        }
        f.feat = { 0.5f, float(i % 5) / 4.0f, float(i % 3 == 0), float(i % 6) / 5.0f, 0.0f };
        f.homeX = 0.1f + 0.8f * float(i % 6) / 5.0f;
        f.homeY = 0.1f + 0.8f * float((i / 6) % 5) / 4.0f + 0.03f * float(i / 30);  // stays inside for big packs
        p.fragments.push_back(f);
    }
    return p;
}

struct Run {
    std::vector<float> l, r;
    uint64_t hits = 0;
};

// Renders `seconds`, touching the attractor every `touchEvery` seconds and clocking 16ths at 120 BPM.
Run render(Engine& e, float seconds, float touchEvery = 0.5f) {
    Run out;
    const int block = 64;
    const int total = int(seconds * kSr);
    const int stepLen = int(kSr * 60.0f / 120.0f / 4.0f);
    const int touchLen = touchEvery > 0 ? int(kSr * touchEvery) : 0;
    std::vector<float> L(block), R(block);
    for (int s = 0; s < total; s += block) {
        if (s % stepLen < block) e.clockStep();
        if (touchLen && s % touchLen < block) e.touch(e.params.attrX, e.params.attrY, 0.9f);
        e.process(L.data(), R.data(), block);
        out.l.insert(out.l.end(), L.begin(), L.end());
        out.r.insert(out.r.end(), R.begin(), R.end());
        e.clearHits();
    }
    out.hits = e.totalHits();
    return out;
}

float peak(const Run& r) {
    float p = 0.0f;
    for (size_t i = 0; i < r.l.size(); ++i) p = std::max(p, std::max(std::fabs(r.l[i]), std::fabs(r.r[i])));
    return p;
}

bool finite(const Run& r) {
    for (size_t i = 0; i < r.l.size(); ++i)
        if (!std::isfinite(r.l[i]) || !std::isfinite(r.r[i])) return false;
    return true;
}

void parsesFragmentsAndSkipsBadLines() {
    std::vector<Fragment> f;
    std::string err;
    const std::string text =
        "# comment\n"
        "0 1000 0 0.5 0.5 0.5 0.5 0 0.2 0.3\n"
        "900 1000 0 0.5 0.5 0.5 0.5 0 0.2 0.3\n"   // runs past the audio: skipped
        "1000 10 0 0.5 0.5 0.5 0.5 0 0.2 0.3\n"    // too short: skipped
        "1000 800 1 2 -1 0.5 0.5 0 1.5 0.3\n";     // out-of-range values: clamped
    CHECK(parseFragments(text, 1800, f, err));
    CHECK(f.size() == 2);
    CHECK(f[1].feat[0] == 1.0f && f[1].feat[1] == 0.0f && f[1].homeX == 1.0f);
    CHECK(!parseFragments("nothing here\n", 1800, f, err));
}

void silentWithoutPack() {
    Engine e;
    e.prepare(kSr);
    e.touch(0.5f, 0.5f, 1.0f);
    auto r = render(e, 0.5f);
    CHECK(peak(r) == 0.0f);
}

void touchMakesSoundAndChains() {
    Pack p = makePack();
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.spread = 1.0f;
    auto r = render(e, 4.0f);
    CHECK(finite(r));
    CHECK(peak(r) > 0.05f);
    CHECK(r.hits > 8 * 2);  // 8 touches plus chain hits
}

void sameSeedSameOutput() {
    Pack p = makePack();
    Engine a, b;
    for (Engine* e : { &a, &b }) {
        e->prepare(kSr);
        e->setPack(&p);
        e->params.stretch = 0.6f;
        e->params.borrow = 0.8f;
        e->params.autoOn = true;
    }
    auto ra = render(a, 6.0f), rb = render(b, 6.0f);
    CHECK(ra.l == rb.l && ra.r == rb.r);
}

void denseSettingsStayBounded() {
    Pack p = makePack(64);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.spread = 1.5f;
    e.params.rest = 0.02f;
    e.params.delay = 0.0f;
    e.params.reach = 6;
    e.params.stretch = 1.0f;
    e.params.swell = 1.0f;
    e.params.borrow = 1.0f;
    e.params.level = 2.0f;
    uint64_t lastHits = 0;
    for (int sec = 0; sec < 20; ++sec) {
        auto r = render(e, 1.0f, 0.05f);
        CHECK(finite(r));
        CHECK(peak(r) <= 1.0f);
        CHECK(e.activeVoices() <= kVoices);
        // 20 touches a second plus at most kMaxHitsPerSecond chain hits; the first second may also
        // spend the full starting allowance
        CHECK(r.hits - lastHits <= uint64_t(20 + kMaxHitsPerSecond * (sec == 0 ? 2 : 1) + 2));
        lastHits = r.hits;
    }
}

void chainsDieOutWithoutInput() {
    Pack p = makePack();
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.spread = 1.0f;
    e.touch(0.5f, 0.5f, 1.0f);
    render(e, 6.0f, 0.0f);
    auto quiet = render(e, 1.0f, 0.0f);
    CHECK(peak(quiet) < 1e-6f);
    CHECK(e.activeVoices() == 0);
}

void stretchMakesItLonger() {
    auto length = [](float stretch) {
        Pack p = makePack(6);
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.spread = 0.0f;
        e.params.swell = 1.0f;
        e.params.stretch = stretch;
        e.touchFragment(1, 1.0f);
        Run r = render(e, 4.0f, 0.0f);
        size_t last = 0;
        for (size_t i = 0; i < r.l.size(); ++i)
            if (std::fabs(r.l[i]) + std::fabs(r.r[i]) > 1e-4f) last = i;
        return float(last) / kSr;
    };
    const float plain = length(0.0f), stretched = length(1.0f);
    CHECK(plain > 0.05f);
    CHECK(stretched > plain * 2.0f);
}

void motionMovesParticlesWithinField() {
    Pack p = makePack();
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    Snapshot before, after;
    e.snapshot(before);
    e.params.pattern = P_SWIRL;
    e.params.motion = 1.0f;
    e.params.rate = 3.0f;
    render(e, 5.0f, 0.0f);
    e.snapshot(after);
    float moved = 0.0f;
    for (int i = 0; i < after.n; ++i) {
        CHECK(after.x[i] >= 0.0f && after.x[i] <= 1.0f && after.y[i] >= 0.0f && after.y[i] <= 1.0f);
        moved += std::fabs(after.x[i] - before.x[i]) + std::fabs(after.y[i] - before.y[i]);
    }
    CHECK(moved > 0.5f);
}

void restoreAutoReplaysPhrases() {
    Engine a, b;
    a.restoreAuto(77, 1);
    for (int i = 0; i < 9; ++i) {
        a.nextPhrase();
        a.params.autoOn = false;  // no pack: just advance via restore below
    }
    b.restoreAuto(77, 10);
    Engine c;
    c.restoreAuto(77, 10);
    CHECK(b.phraseIndex() == 10);
    // same seed + count -> same phrase: compare by playing both on the same pack
    Pack p = makePack();
    for (Engine* e : { &b, &c }) {
        e->prepare(kSr);
        e->setPack(&p);
        e->params.autoOn = true;
        e->params.hold = true;
    }
    auto rb = render(b, 3.0f, 0.0f), rc = render(c, 3.0f, 0.0f);
    CHECK(rb.l == rc.l);
    CHECK(peak(rb) > 0.01f);  // the phrase plays by itself
}

void autonomousStatesCycle() {
    Pack p = makePack(48);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.autoOn = true;
    e.params.spread = 1.2f;
    e.params.stretch = 0.8f;
    e.params.borrow = 0.6f;
    bool merged = false, returned = false, apartAgain = false;
    for (int sec = 0; sec < 180 && !apartAgain; ++sec) {
        render(e, 1.0f, 0.0f);
        if (e.state() == State::Merging) merged = true;
        if (merged && e.state() == State::Returning) returned = true;
        if (returned && e.state() == State::Apart) apartAgain = true;
    }
    CHECK(merged);
    CHECK(returned);
    CHECK(apartAgain);
}

void followerFindsOnsets() {
    Follower f;
    f.prepare(kSr);
    int onsets = 0;
    for (int beat = 0; beat < 8; ++beat)
        for (int s = 0; s < int(kSr * 0.25f); ++s) {
            const float t = float(s) / kSr;
            const float x = std::sin(6.2831853f * 220.0f * t) * std::exp(-t * 30.0f) * 0.8f;
            onsets += f.process(x, x);
        }
    CHECK(onsets == 8);
}

}  // namespace

// motion speed follows the clock with Motion sync: 240 bpm runs the motion about twice as fast
void motionSyncFollowsClock() {
    Pack p = makePack();
    float tempo[2];
    for (int k = 0; k < 2; ++k) {
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.motionSync = true;
        const int stepLen = int(kSr * 60.0f / (k ? 240.0f : 120.0f) / 4.0f);
        std::vector<float> L(64), R(64);
        for (int s = 0; s < int(4.0f * kSr); s += 64) {
            if (s % stepLen < 64) e.clockStep();
            e.process(L.data(), R.data(), 64);
            e.clearHits();
        }
        Snapshot snap;
        e.snapshot(snap);
        tempo[k] = snap.tempo;
    }
    CHECK(std::fabs(tempo[0] - 1.0f) < 0.1f);
    CHECK(std::fabs(tempo[1] - 2.0f) < 0.2f);
}

void stopSilencesAndMuteHolds() {
    Pack p = makePack();
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.spread = 1.2f;
    render(e, 0.5f, 0.1f);
    e.stop();
    std::vector<float> L(64), R(64);
    for (int s = 0; s < int(0.01f * kSr); s += 64) e.process(L.data(), R.data(), 64);  // 10 ms: fades done
    float tail = 0.0f;
    for (int s = 0; s < int(0.5f * kSr); s += 64) {
        e.process(L.data(), R.data(), 64);
        for (int i = 0; i < 64; ++i) tail = std::max(tail, std::fabs(L[i]) + std::fabs(R[i]));
    }
    CHECK(tail == 0.0f);  // no voices and no chains left
    e.params.mute = true;
    e.touch(0.5f, 0.5f, 1.0f);
    auto r = render(e, 0.3f, 0.05f);
    CHECK(peak(r) == 0.0f);
}

void writeWav16(const std::string& path, const std::vector<float>& mono, int rate, int channels) {
    std::ofstream f(path, std::ios::binary);
    auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
    auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
    const uint32_t bytes = uint32_t(mono.size() * 2 * channels);
    f.write("RIFF", 4);
    u32(36 + bytes);
    f.write("WAVEfmt ", 8);
    u32(16);
    u16(1);
    u16(uint16_t(channels));
    u32(uint32_t(rate));
    u32(uint32_t(rate * 2 * channels));
    u16(uint16_t(2 * channels));
    u16(16);
    f.write("data", 4);
    u32(bytes);
    for (float v : mono)
        for (int c = 0; c < channels; ++c) u16(uint16_t(int16_t(std::lround(v * 30000.0f))));
}

void packMakerRoundTrip() {
    // a hit every 250 ms (44.1 kHz stereo) and a slow noisy pad (48 kHz mono)
    std::vector<float> hits(44100 * 4), pad(48000 * 3);
    uint32_t noise = 99;
    for (size_t i = 0; i < hits.size(); ++i) {
        const float t = float(i % 11025) / 44100.0f;
        hits[i] = std::sin(6.2831853f * 180.0f * t) * std::exp(-t * 30.0f);
    }
    for (size_t i = 0; i < pad.size(); ++i) {
        noise ^= noise << 13;
        noise ^= noise >> 17;
        noise ^= noise << 5;
        pad[i] = 0.3f * (float(noise >> 8) / 8388608.0f - 1.0f) * std::sin(3.14159f * float(i) / float(pad.size()));
    }
    writeWav16("/tmp/schwarm-test-hits.wav", hits, 44100, 2);
    writeWav16("/tmp/schwarm-test-pad.wav", pad, 48000, 1);
    CHECK(std::fabs(ahz::wavSeconds("/tmp/schwarm-test-hits.wav") - 4.0) < 0.01);

    MakeSettings set;
    set.fragments = 24;
    set.name = "test made";
    const auto r = buildPack({ "/tmp/schwarm-test-hits.wav", "/tmp/schwarm-test-pad.wav", "/tmp/nope.wav" },
                             "/tmp/schwarm-test-pack", set);
    CHECK(r.ok);
    CHECK(r.sources == 2);
    CHECK(r.fragments >= 12 && r.fragments <= 24);
    CHECK(r.error.find("nope.wav") != std::string::npos);  // the missing file is reported, not fatal
    std::string err;
    auto pack = loadPack("/tmp/schwarm-test-pack", err);
    CHECK(pack != nullptr);
    CHECK(int(pack->fragments.size()) == r.fragments);
    CHECK(pack->name == "test made");
    int fromHits = 0;
    for (const auto& f : pack->fragments) {
        CHECK(f.homeX >= 0.0f && f.homeX <= 1.0f && f.homeY >= 0.0f && f.homeY <= 1.0f);
        fromHits += f.source == 0;
    }
    CHECK(fromHits >= 8);  // the 4 s file gets more fragments than the 3 s one, cut at the hits
}

// every pattern keeps particles in the field, and each one places them differently from all others
void allPatternsBoundedAndDistinct() {
    Pack p = makePack(kMaxFragments);
    std::vector<std::vector<float>> where;
    for (int pat = 0; pat < kPatterns; ++pat) {
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.pattern = pat;
        e.params.motion = 1.0f;
        std::vector<float> xy;  // positions at four moments, so a pattern passing near another once still differs
        for (int k = 0; k < 4; ++k) {
            render(e, 3.0f, 0.0f);
            Snapshot s;
            e.snapshot(s);
            CHECK(s.n == kMaxFragments);
            for (int i = 0; i < s.n; ++i) {
                CHECK(std::isfinite(s.x[i]) && std::isfinite(s.y[i]));
                CHECK(s.x[i] >= 0.0f && s.x[i] <= 1.0f && s.y[i] >= 0.0f && s.y[i] <= 1.0f);
                CHECK(s.z[i] >= 0.0f && s.z[i] <= 1.0f && std::isfinite(s.z[i]));
                xy.push_back(s.x[i]);
                xy.push_back(s.y[i]);
            }
        }
        where.push_back(xy);
    }
    for (int a = 0; a < kPatterns; ++a)
        for (int b = a + 1; b < kPatterns; ++b) {
            float d = 0.0f;
            for (size_t k = 0; k < where[a].size(); ++k) d += std::fabs(where[a][k] - where[b][k]);
            if (d / float(where[a].size()) < 0.02f) std::printf("  patterns %s and %s look alike\n", patternName(a), patternName(b));
            CHECK(d / float(where[a].size()) >= 0.02f);
        }
}

// the attractor gathers particles: more inside its circle after a while, and breathe centres on it
void attractorGathers() {
    Pack p = makePack(48);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.pattern = P_REST;
    e.params.attrX = 0.25f;
    e.params.attrY = 0.6f;
    e.params.radius = 0.25f;
    auto inside = [&] {
        Snapshot s;
        e.snapshot(s);
        int c = 0;
        for (int i = 0; i < s.n; ++i) c += std::hypot(s.x[i] - 0.25f, s.y[i] - 0.6f) < 0.25f;
        return c;
    };
    const int before = inside();
    render(e, 4.0f, 0.0f);
    CHECK(inside() > before + 3);

    Engine b;
    b.prepare(kSr);
    b.setPack(&p);
    b.params.pattern = P_BREATHE;
    b.params.motion = 1.0f;
    b.params.radius = 0.02f;  // no gravity: only the pattern's centre counts
    b.params.attrX = 0.3f;
    b.params.attrY = 0.5f;
    render(b, 4.0f, 0.0f);
    Snapshot s;
    b.snapshot(s);
    float mx = 0.0f;
    for (int i = 0; i < s.n; ++i) mx += s.x[i];
    CHECK(mx / float(s.n) < 0.4f);  // the swarm's middle moved left with the attractor
}

// repeated touches on one spot, and on the circle, play several different fragments
void touchesVary() {
    Pack p = makePack(48);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.pattern = P_REST;
    e.params.spread = 0.0f;
    e.params.rest = 1.0f;
    std::vector<int> spot, circle;
    std::vector<float> L(64), R(64);
    for (int k = 0; k < 16; ++k) {
        e.touch(0.2f, 0.3f, 0.9f);
        spot.push_back(e.hit(e.hitCount() - 1).frag);
        e.clearHits();
        e.params.attrX = 0.6f;
        e.params.attrY = 0.5f;
        e.params.radius = 0.25f;
        e.touchCircle(0.9f);
        const auto& h = e.hit(e.hitCount() - 1);
        CHECK(std::hypot(h.x - 0.6f, h.y - 0.5f) < 0.25f);
        circle.push_back(h.frag);
        e.clearHits();
        for (int s = 0; s < int(0.25f * kSr); s += 64) e.process(L.data(), R.data(), 64);
    }
    auto distinct = [](std::vector<int> v) {
        std::sort(v.begin(), v.end());
        return int(std::unique(v.begin(), v.end()) - v.begin());
    };
    CHECK(distinct(spot) >= 3);
    CHECK(distinct(circle) >= 3);
}

// depth: a fragment at the back sounds quieter (and darker) with Depth up, unchanged with Depth 0
void depthIsHeard() {
    Pack p = makePack(12);
    for (auto& f : p.fragments) f.feat[0] = 0.0f;  // all quiet: all at the back
    float peaks[2];
    for (int k = 0; k < 2; ++k) {
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.pattern = P_REST;
        e.params.spread = 0.0f;
        e.params.depth = k ? 1.0f : 0.0f;
        e.touchFragment(3, 1.0f);
        std::vector<float> L(64), R(64);
        float pk = 0.0f;
        for (int s = 0; s < int(0.3f * kSr); s += 64) {
            e.process(L.data(), R.data(), 64);
            for (int i = 0; i < 64; ++i) pk = std::max(pk, std::fabs(L[i]) + std::fabs(R[i]));
        }
        peaks[k] = pk;
    }
    CHECK(peaks[0] > 0.01f);
    CHECK(peaks[1] < peaks[0] * 0.6f);
}

// the play point plays inside its radius, in 3D
void pointPlaysInsideRadius() {
    Pack p = makePack(48);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.pattern = P_REST;
    e.params.spread = 0.0f;
    e.params.pull = 0.0f;
    e.params.depth = 0.0f;
    e.params.attrX = 0.2f;
    e.params.attrY = 0.7f;
    e.params.radius = 0.15f;
    for (int k = 0; k < 8; ++k) {
        e.clearHits();
        e.touchPoint(0.9f);
        CHECK(e.hitCount() > 0);
        const auto& h = e.hit(e.hitCount() - 1);
        CHECK(std::hypot(h.x - 0.2f, h.y - 0.7f) < 0.15f);
    }
}

// exchange: a particle's sound takes on its neighbour's as they come close in 3D
float goertzel(const std::vector<float>& x, float hz) {
    const float w = 6.2831853f * hz / kSr, c = 2.0f * std::cos(w);
    float s1 = 0, s2 = 0;
    for (float v : x) {
        const float s0 = v + c * s1 - s2;
        s2 = s1;
        s1 = s0;
    }
    return std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / float(x.size());
}

void exchangeFollowsDistance() {
    auto run = [&](float apart) {
        Pack p;
        p.sampleRate = kSr;
        const float hz[2] = { 220.0f, 1320.0f };
        for (int i = 0; i < 2; ++i) {
            Fragment f;
            f.start = uint32_t(p.audio.size());
            f.length = uint32_t(kSr * 0.6f);
            for (uint32_t k = 0; k < f.length; ++k) p.audio.push_back(0.5f * std::sin(6.2831853f * hz[i] * float(k) / kSr));
            f.feat = { 0.8f, 0.5f, 0.0f, 0.5f, 0.0f };
            f.homeX = 0.5f + (i ? apart : 0.0f);
            f.homeY = 0.5f;
            p.fragments.push_back(f);
        }
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.pattern = P_REST;
        e.params.motion = 0.0f;
        e.params.pull = 0.0f;
        e.params.spread = 0.0f;
        e.params.borrow = 1.0f;
        e.params.stretch = 0.0f;
        std::vector<float> L(64), R(64), out;
        for (int s = 0; s < int(0.2f * kSr); s += 64) e.process(L.data(), R.data(), 64);  // settle, links
        e.touchFragment(0, 1.0f);
        for (int s = 0; s < int(0.4f * kSr); s += 64) {
            e.process(L.data(), R.data(), 64);
            if (s > int(0.1f * kSr)) out.insert(out.end(), L.begin(), L.end());
        }
        return goertzel(out, 1320.0f) / (goertzel(out, 220.0f) + 1e-6f);
    };
    const float close = run(0.03f), far = run(0.4f);
    CHECK(far < 0.05f);
    CHECK(close > 0.5f);
}

// MODE: POINT plays no chain, RING walks round the radius, PATH moves on to similar fragments
void playModes() {
    Pack p = makePack(48);
    auto make = [&](int mode, Engine& e) {
        e.prepare(kSr);
        e.setPack(&p);
        e.params.pattern = P_REST;
        e.params.pull = 0.0f;
        e.params.depth = 0.0f;
        e.params.spread = 1.2f;
        e.params.mode = mode;
        e.params.radius = 0.3f;
        std::vector<float> L(64), R(64);
        for (int s = 0; s < int(0.1f * kSr); s += 64) e.process(L.data(), R.data(), 64);
    };
    std::vector<float> L(64), R(64);
    {
        Engine e;
        make(M_POINT, e);
        const uint64_t before = e.totalHits();
        e.touchPoint(1.0f);
        for (int s = 0; s < int(1.0f * kSr); s += 64) e.process(L.data(), R.data(), 64);
        CHECK(e.totalHits() == before + 1);  // no chain
        Engine n;
        make(M_NETWORK, n);
        const uint64_t nb = n.totalHits();
        n.touchPoint(1.0f);
        for (int s = 0; s < int(1.0f * kSr); s += 64) n.process(L.data(), R.data(), 64);
        CHECK(n.totalHits() > nb + 1);  // chains
    }
    {
        Engine e;
        make(M_RING, e);
        std::vector<int> f;
        for (int k = 0; k < 8; ++k) {
            e.clearHits();
            e.touchPoint(1.0f);
            CHECK(e.hitCount() == 1);
            const auto& h = e.hit(0);
            CHECK(std::hypot(h.x - 0.5f, h.y - 0.5f) > 0.12f);  // out on the ring, not the middle
            f.push_back(h.frag);
        }
        std::sort(f.begin(), f.end());
        CHECK(std::unique(f.begin(), f.end()) - f.begin() >= 5);
    }
    {
        Engine e;
        make(M_PATH, e);
        std::vector<int> f;
        for (int k = 0; k < 10; ++k) {
            e.clearHits();
            e.touchPoint(1.0f);
            CHECK(e.hitCount() == 1);
            f.push_back(e.hit(0).frag);
        }
        for (int k = 1; k < 10; ++k) CHECK(f[size_t(k)] != f[size_t(k - 1)]);
        std::vector<int> u = f;
        std::sort(u.begin(), u.end());
        CHECK(std::unique(u.begin(), u.end()) - u.begin() >= 8);  // no quick loops
    }
}

// CHOP: only the first part of a fragment sounds
void chopShortens() {
    Pack p = makePack(6);
    float tail[2];
    for (int k = 0; k < 2; ++k) {
        Engine e;
        e.prepare(kSr);
        e.setPack(&p);
        e.params.spread = 0.0f;
        e.params.stretch = 0.0f;
        e.params.chopMs = k ? 30.0f : 2000.0f;
        e.touchFragment(5, 1.0f);  // 0.35 s long
        std::vector<float> L(64), R(64);
        float pk = 0.0f;
        for (int s = 0; s < int(0.3f * kSr); s += 64) {
            e.process(L.data(), R.data(), 64);
            if (s > int(0.06f * kSr))
                for (int i = 0; i < 64; ++i) pk = std::max(pk, std::fabs(L[i]));
        }
        tail[k] = pk;
    }
    CHECK(tail[0] > 0.01f);
    CHECK(tail[1] < 1e-4f);
}

// Auto moves the swarm through other patterns than the base one, and back
void autoMorphs() {
    Pack p = makePack(48);
    Engine e;
    e.prepare(kSr);
    e.setPack(&p);
    e.params.autoOn = true;
    e.params.pattern = P_ORBIT;
    e.params.explore = 0.8f;
    e.params.phraseBars = 1;
    bool other = false, base = false;
    for (int k = 0; k < 40; ++k) {
        render(e, 1.0f, 0.0f);
        Snapshot s;
        e.snapshot(s);
        other |= s.pattern != P_ORBIT;
        base |= s.pattern == P_ORBIT && k > 5;
    }
    CHECK(other);
    CHECK(base);
}

int main() {
    struct {
        const char* name;
        void (*fn)();
    } tests[] = {
        { "parses fragments, skips bad lines", parsesFragmentsAndSkipsBadLines },
        { "silent without a pack", silentWithoutPack },
        { "a touch sounds and starts chains", touchMakesSoundAndChains },
        { "same seed, same output", sameSeedSameOutput },
        { "dense settings stay bounded", denseSettingsStayBounded },
        { "chains die out without input", chainsDieOutWithoutInput },
        { "stretch makes fragments longer", stretchMakesItLonger },
        { "motion moves particles, inside the field", motionMovesParticlesWithinField },
        { "restoring auto replays the same phrase", restoreAutoReplaysPhrases },
        { "autonomous states cycle", autonomousStatesCycle },
        { "follower finds onsets", followerFindsOnsets },
        { "motion sync follows the clock", motionSyncFollowsClock },
        { "stop silences, mute holds", stopSilencesAndMuteHolds },
        { "pack maker round trip", packMakerRoundTrip },
        { "all patterns bounded and distinct", allPatternsBoundedAndDistinct },
        { "the attractor gathers, breathe centres on it", attractorGathers },
        { "touches move through the neighbourhood", touchesVary },
        { "depth is heard", depthIsHeard },
        { "the play point plays inside its radius", pointPlaysInsideRadius },
        { "exchange follows 3D distance", exchangeFollowsDistance },
        { "play modes", playModes },
        { "chop shortens", chopShortens },
        { "auto morphs patterns", autoMorphs },
    };
    for (auto& t : tests) {
        const int before = failures;
        t.fn();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
    }
    std::printf("%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
