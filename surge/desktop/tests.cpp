// Engine tests. No framework: each test returns true/false and prints what failed.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "kette/Engine.h"
#include "kette/Kit.h"
#include "kette/KitMaker.h"
#include "kette/Performer.h"
#include "kette/Preset.h"

using namespace kette;

namespace {

int failures = 0;
#define CHECK(cond)                                                    \
    do {                                                               \
        if (!(cond)) {                                                 \
            std::printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                \
            return;                                                    \
        }                                                              \
    } while (0)

const char* kExample = R"(
seed 1
lock 4
seeds 1 x.......x.......
wire 1 3 80 2 90
wire 1 2 60 4 100
wire 3 4 30 1 80
wire 2 5 40 3 80
wire 5 1 25 2 80
)";

// One bar as a string: per step, a digit mask of the boxes that fired.
std::string renderBar(Engine& e) {
    std::string out;
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps; ++s) {
        int n = e.step(hits);
        unsigned mask = 0;
        for (int i = 0; i < n; ++i) mask |= 1u << hits[i].box;
        out += std::to_string(mask) + ",";
    }
    return out;
}

std::vector<std::string> renderBars(Engine& e, int bars) {
    std::vector<std::string> v;
    for (int i = 0; i < bars; ++i) v.push_back(renderBar(e));
    return v;
}

Engine fromText(const char* text) {
    Engine e;
    auto err = parsePreset(text, e.graph, e.globals);
    if (err.line) std::printf("  preset error line %d: %s\n", err.line, err.message.c_str());
    return e;
}

void seedsFireOnTheirSteps() {
    Engine e;
    e.graph.seeds[0] = (1u << 0) | (1u << 8);
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps; ++s) {
        int n = e.step(hits);
        if (s == 0 || s == 8) {
            CHECK(n == 1);
            CHECK(hits[0].box == 0);
            CHECK(hits[0].velocity == 1.0f);
            CHECK(hits[0].hops == 0);
        } else {
            CHECK(n == 0);
        }
    }
}

void certainWireArrivesAfterDelay() {
    Engine e;
    e.graph.seeds[0] = 1u;
    e.graph.wires[0][1] = Wire{ true, 1.0f, 3, 0.5f };
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps; ++s) {
        int n = e.step(hits);
        if (s == 3) {
            CHECK(n == 1);
            CHECK(hits[0].box == 1);
            CHECK(hits[0].velocity == 0.5f);
            CHECK(hits[0].hops == 1);
        } else if (s != 0) {
            CHECK(n == 0);
        }
    }
}

void zeroDelayLayersOnSameStep() {
    Engine e;
    e.graph.seeds[0] = 1u;
    e.graph.wires[0][1] = Wire{ true, 1.0f, 0, 1.0f };
    e.graph.wires[1][2] = Wire{ true, 1.0f, 0, 1.0f };
    Hit hits[kBoxes];
    int n = e.step(hits);
    CHECK(n == 3);
}

void sameSeedSamePattern() {
    Engine a = fromText(kExample), b = fromText(kExample);
    a.globals.lockBars = b.globals.lockBars = 0;
    CHECK(renderBars(a, 16) == renderBars(b, 16));
}

void differentSeedDifferentPattern() {
    Engine a = fromText(kExample), b = fromText(kExample);
    a.globals.lockBars = b.globals.lockBars = 0;
    b.globals.masterSeed = 99;
    CHECK(renderBars(a, 16) != renderBars(b, 16));
}

void lockRepeatsFromSecondLoop() {
    // Hits still in flight from the last bar carry into the next loop, so the loop
    // is exact from its second pass on.
    Engine e = fromText(kExample);
    e.globals.lockBars = 4;
    auto bars = renderBars(e, 16);
    for (int i = 4; i < 12; ++i) CHECK(bars[i] == bars[i + 4]);
}

void unlockedDoesNotRepeat() {
    Engine e = fromText(kExample);
    e.globals.lockBars = 0;
    e.globals.chaos = 0.3f;
    auto bars = renderBars(e, 16);
    bool allSame = true;
    for (int i = 4; i < 12; ++i) allSame = allSame && bars[i] == bars[i + 4];
    CHECK(!allSame);
}

void loopsCannotRunAway() {
    // Every box wired to every box at 100 %, delay 0 and 1: worst case.
    Engine e;
    e.graph.seeds[0] = 0xFFFF;
    for (int a = 0; a < kBoxes; ++a)
        for (int b = 0; b < kBoxes; ++b) e.graph.wires[a][b] = Wire{ true, 1.0f, (a + b) % 2, 1.0f };
    e.globals.density = 2.0f;
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps * 64; ++s) {
        int n = e.step(hits);
        CHECK(n <= kBoxes);
        for (int i = 0; i < n; ++i) CHECK(hits[i].hops <= kMaxHops);
    }
}

void velocityDecayEndsLoops() {
    // A two-box ping-pong at 100 % with velocity 50 % dies out after a few passes.
    Engine e;
    e.fire(0, 1.0f);
    e.graph.wires[0][1] = Wire{ true, 1.0f, 1, 0.5f };
    e.graph.wires[1][0] = Wire{ true, 1.0f, 1, 0.5f };
    Hit hits[kBoxes];
    int total = 0;
    for (int s = 0; s < kSteps * 4; ++s) total += e.step(hits);
    CHECK(total == 4);  // 1.0, 0.5, 0.25, 0.125 -> next would be 0.0625 < 0.1
}

void densityZeroSilencesWires() {
    Engine e = fromText(kExample);
    e.globals.density = 0.0f;
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps * 8; ++s) {
        int n = e.step(hits);
        for (int i = 0; i < n; ++i) CHECK(hits[i].box == 0 && hits[i].hops == 0);
    }
}

void externalFireLandsOnNextStep() {
    Engine e;
    Hit hits[kBoxes];
    e.step(hits);
    e.fire(5, 0.7f);
    int n = e.step(hits);
    CHECK(n == 1);
    CHECK(hits[0].box == 5);
    CHECK(hits[0].velocity == 0.7f);
}

void presetRoundTrip() {
    Graph g;
    Globals gl;
    CHECK(parsePreset(kExample, g, gl).line == 0);
    std::string text = writePreset(g, gl);
    Graph g2;
    Globals gl2;
    CHECK(parsePreset(text, g2, gl2).line == 0);
    CHECK(writePreset(g2, gl2) == text);
    CHECK(g2.seeds[0] == g.seeds[0]);
    CHECK(g2.wires[0][2].on && g2.wires[0][2].delay == 2);
}

void presetErrorsNameTheLine() {
    Graph g;
    Globals gl;
    auto err = parsePreset("seed 1\nwire 1 9 50 1 100\n", g, gl);
    CHECK(err.line == 2);
    err = parsePreset("lock 3\n", g, gl);
    CHECK(err.line == 1);
}


// ---- kits ----

std::vector<uint8_t> makeWav(uint16_t format, uint16_t channels, uint32_t rate, uint16_t bits,
                             const std::vector<double>& frames /* per frame, same value on all channels */) {
    std::vector<uint8_t> b;
    auto put = [&](uint32_t v, int n) { for (int i = 0; i < n; ++i) b.push_back(uint8_t(v >> (8 * i))); };
    auto tag = [&](const char* t) { b.insert(b.end(), t, t + 4); };
    const uint16_t bps = bits / 8, align = uint16_t(channels * bps);
    const uint32_t dataLen = uint32_t(frames.size() * align);
    tag("RIFF"); put(4 + 8 + 16 + 8 + 4 + 8 + dataLen, 4); tag("WAVE");
    tag("LIST"); put(4, 4); tag("INFO");  // an unrelated chunk before fmt, as real files have
    tag("fmt "); put(16, 4); put(format, 2); put(channels, 2); put(rate, 4); put(rate * align, 4); put(align, 2); put(bits, 2);
    tag("data"); put(dataLen, 4);
    for (double v : frames)
        for (int c = 0; c < channels; ++c) {
            if (format == 3) {
                float f = float(v);
                uint32_t u;
                std::memcpy(&u, &f, 4);
                put(u, 4);
            } else if (bits == 16) {
                put(uint16_t(int16_t(v * 32767.0)), 2);
            } else if (bits == 24) {
                put(uint32_t(int32_t(v * 8388607.0)) & 0xFFFFFF, 3);
            }
        }
    return b;
}

void decodesPcmAndFloat() {
    const std::vector<double> frames = { 0.0, 0.5, -0.5, 0.25 };
    struct { uint16_t fmt, ch, bits; } cases[] = { { 1, 1, 16 }, { 1, 2, 16 }, { 1, 2, 24 }, { 3, 1, 32 }, { 3, 2, 32 } };
    for (auto c : cases) {
        auto bytes = makeWav(c.fmt, c.ch, 44100, c.bits, frames);
        Sample s;
        std::string err;
        CHECK(decodeWav(bytes.data(), bytes.size(), s, err));
        CHECK(s.data.size() == frames.size());
        CHECK(s.sampleRate == 44100.0f);
        for (size_t i = 0; i < frames.size(); ++i) CHECK(std::fabs(s.data[i] - float(frames[i])) < 0.001f);
    }
}

void rejectsBadWavs() {
    Sample s;
    std::string err;
    const uint8_t junk[] = "this is not a wav file at all";
    CHECK(!decodeWav(junk, sizeof junk, s, err));
    auto adpcm = makeWav(2, 1, 44100, 16, { 0.1, 0.2 });
    CHECK(!decodeWav(adpcm.data(), adpcm.size(), s, err));
}

void capsLongSamples() {
    std::vector<double> frames(1000, 0.1);
    auto bytes = makeWav(1, 1, 100, 16, frames);  // 10 s at 100 Hz
    Sample s;
    std::string err;
    CHECK(decodeWav(bytes.data(), bytes.size(), s, err, 2.0f));
    CHECK(s.data.size() == 200);
}

void assignsNumberedFilesFirst() {
    auto boxes = assignKitFiles({ "zap.wav", "3-snare.wav", "1_kick.WAV", "readme.txt", "._1-kick.wav", "hat.wav", "8 perc.wav" });
    CHECK(boxes[0] == "1_kick.WAV");
    CHECK(boxes[1] == "hat.wav");  // free boxes filled alphabetically
    CHECK(boxes[2] == "3-snare.wav");
    CHECK(boxes[3] == "zap.wav");
    CHECK(boxes[4].empty());
    CHECK(boxes[7] == "8 perc.wav");
}

void playerFallsBackToTestVoices() {
    Kit kit;
    kit.samples[0].data.assign(100, 0.5f);
    kit.samples[0].sampleRate = 48000.0f;
    KitPlayer p;
    p.setSampleRate(48000.0f);
    p.setKit(&kit);
    p.trigger(0, 1.0f);
    CHECK(std::fabs(p.tick() - 0.5f) < 1e-6f);  // the sample, not the test kick (which starts at 0)
    p.setKit(nullptr);                          // switching kits stops sample voices
    CHECK(p.tick() == 0.0f);
    p.trigger(2, 1.0f);                         // no kit: closed-hat test noise
    float energy = 0.0f;
    for (int i = 0; i < 100; ++i) energy += std::fabs(p.tick());
    CHECK(energy > 0.0f);
}

void resamplesToOutputRate() {
    Kit kit;
    kit.samples[1].data.assign(24000, 1.0f);  // 1 s at 24 kHz
    kit.samples[1].sampleRate = 24000.0f;
    KitPlayer p;
    p.setSampleRate(48000.0f);
    p.setKit(&kit);
    p.trigger(1, 1.0f);
    int n = 0;
    while (p.tick() != 0.0f && n < 100000) ++n;
    CHECK(n > 47990 && n < 48010);  // lasts 1 s at the output rate
}

// ---- kit maker ----

// drum-like test sounds at 48 kHz
enum Drum { KICK, SNARE, HAT, CLAP, RIM, TOM, OPENHAT, COWBELL };
std::vector<double> drum(int kind, double seconds, uint32_t seed) {
    Rng r;
    r.seed(seed);
    const size_t n = size_t(seconds * 48000);
    std::vector<double> x(n);
    double lp = 0, bp1 = 0, bp2 = 0, ph = 0;
    const double tau = 2.0 * 3.14159265;
    for (size_t i = 0; i < n; ++i) {
        const double t = double(i) / 48000.0, noise = r.uniform() * 2.0 - 1.0;
        double v = 0;
        switch (kind) {
            case KICK:  // falling sine
                ph += tau * (50.0 + 120.0 * std::exp(-t * 30.0)) / 48000.0;
                v = std::sin(ph) * std::exp(-t * 7.0);
                break;
            case SNARE:  // tone + noise
                v = (0.5 * std::sin(tau * 190.0 * t) + 0.7 * noise) * std::exp(-t * 18.0);
                break;
            case HAT:
            case OPENHAT:  // high-passed noise
                lp += 0.3 * (noise - lp);
                v = (noise - lp) * std::exp(-t * (kind == HAT ? 60.0 : 7.0));
                break;
            case CLAP: {  // three noise bursts 10 ms apart, band-passed around 1.2 kHz, then a tail
                // state-variable filter, f = 1.2 kHz, q = 1
                const double fc = 2.0 * std::sin(3.14159265 * 1200.0 / 48000.0);
                bp2 += fc * bp1;                       // low
                const double hpv = noise - bp2 - bp1;  // high
                bp1 += fc * hpv;                       // band
                const double band = 2.0 * bp1;
                double env = std::exp(-t * 25.0) * 0.5;
                for (int k = 0; k < 3; ++k) {
                    const double tk = t - 0.011 * k;
                    if (tk >= 0 && tk < 0.009) env = std::max(env, std::exp(-tk * 400.0));
                }
                v = 3.0 * band * env;
                break;
            }
            case RIM:  // short click + 1.7 kHz ping
                v = (0.8 * std::sin(tau * 1700.0 * t) + (t < 0.002 ? noise : 0.0)) * std::exp(-t * 90.0);
                break;
            case TOM:  // tonal, 140 Hz falling a little
                ph += tau * (130.0 + 40.0 * std::exp(-t * 20.0)) / 48000.0;
                v = std::sin(ph) * std::exp(-t * 9.0);
                break;
            case COWBELL:  // two metallic square-ish tones
                v = 0.5 * (std::tanh(4.0 * std::sin(tau * 540.0 * t)) + std::tanh(4.0 * std::sin(tau * 800.0 * t))) *
                    std::exp(-t * 14.0);
                break;
        }
        x[i] = 0.8 * v;
    }
    return x;
}

void writeWav(const std::string& path, const std::vector<double>& x) {
    const auto b = makeWav(1, 1, 48000, 16, x);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), long(b.size()));
}

std::vector<std::string> listWavs(const std::string& dir) {
    std::vector<std::string> out;
    for (const auto& e : std::filesystem::directory_iterator(dir)) out.push_back(e.path().filename().string());
    std::sort(out.begin(), out.end());
    return out;
}

[[maybe_unused]] double zeroCrossings(const std::string& path) {
    Sample s;
    std::string err;
    if (!loadWav(path, s, err)) return -1;
    double z = 0;
    for (size_t i = 1; i < s.data.size(); ++i) z += (s.data[i] >= 0) != (s.data[i - 1] >= 0);
    return z / double(s.data.size());
}

std::string freshDir(const char* name) {
    namespace fs = std::filesystem;
    const std::string tmp = (fs::temp_directory_path() / name).string();
    fs::remove_all(tmp);
    fs::create_directories(tmp);
    return tmp;
}

void rolesGoToTheirBoxes() {
    const std::string tmp = freshDir("surge-kitmaker-roles");
    // picked in a scrambled order, each named after something it is not
    const struct { int kind; double sec; const char* file; } in[] = {
        { HAT, 0.15, "a" }, { COWBELL, 0.4, "b" }, { TOM, 0.6, "c" }, { CLAP, 0.4, "d" },
        { KICK, 0.8, "e" }, { OPENHAT, 0.9, "f" }, { RIM, 0.1, "g" }, { SNARE, 0.4, "h" },
    };
    std::vector<std::string> files;
    for (const auto& i : in) {
        files.push_back(tmp + "/" + i.file + ".wav");
        writeWav(files.back(), drum(i.kind, i.sec, 7));
    }
    const auto r = buildKit(files, tmp + "/kit");
    CHECK(r.ok);
    CHECK(r.hits == kBoxes);
    const char* expect[kBoxes] = { "1-kick e", "2-rim g", "3-snare h", "4-clap d", "5-perc b", "6-tom c", "7-hat a", "8-open hat f" };
    for (int b = 0; b < kBoxes; ++b) {
        if (r.boxes[size_t(b)] != expect[b]) std::printf("  box %d: %s (expected %s)\n", b + 1, r.boxes[size_t(b)].c_str(), expect[b]);
        CHECK(r.boxes[size_t(b)] == expect[b]);
    }
    CHECK(assignKitFiles(listWavs(tmp + "/kit"))[6] == "7-hat a.wav");
}

void kitFromOneLoop() {
    const std::string tmp = freshDir("surge-kitmaker-loop");
    // 4 bars of kick / hat / snare / hat at 120 bpm, every hit a bit different
    std::vector<double> loop(size_t(8.0 * 48000), 0.0);
    const int kinds[4] = { KICK, HAT, SNARE, HAT };
    for (int k = 0; k < 16; ++k) {
        const auto h = drum(kinds[k % 4], 0.45, uint32_t(k + 1));
        const size_t at = size_t(k * 0.5 * 48000) + 2000;
        for (size_t i = 0; i < h.size() && at + i < loop.size(); ++i) loop[at + i] += h[i] * (0.6 + 0.025 * k);
    }
    writeWav(tmp + "/loop.wav", loop);
    const auto r = buildKit({ tmp + "/loop.wav" }, tmp + "/kit");
    CHECK(r.ok);
    CHECK(r.candidates >= 12);
    CHECK(r.hits == kBoxes);  // eight boxes filled even with three kinds of sound
    // the hit at k (0..15) is file number k + 1: kicks are 1, 5, 9, 13; snares 3, 7, ...; hats even
    auto hitNo = [](const std::string& name) { return std::atoi(name.substr(name.size() - 2).c_str()); };
    CHECK((hitNo(r.boxes[0]) - 1) % 4 == 0);  // kick
    CHECK((hitNo(r.boxes[2]) - 3) % 4 == 0);  // snare
    CHECK(hitNo(r.boxes[6]) % 2 == 0);        // hat
    Sample s;
    std::string err;
    CHECK(loadWav(tmp + "/kit/" + r.boxes[0] + ".wav", s, err));
    CHECK(s.data.size() < size_t(0.6 * 48000));  // cut at the next attack
}

void fewHitsLeaveBoxesFree() {
    const std::string tmp = freshDir("surge-kitmaker-few");
    std::vector<double> lead(4800, 0.0), hat = drum(HAT, 0.2, 3);
    hat.insert(hat.begin(), lead.begin(), lead.end());  // 100 ms of silence first: trimmed
    writeWav(tmp + "/hat.wav", hat);
    writeWav(tmp + "/kick.wav", drum(KICK, 0.8, 1));
    writeWav(tmp + "/snare.wav", drum(SNARE, 0.4, 2));
    writeWav(tmp + "/silent.wav", std::vector<double>(4800, 0.0));
    const auto r = buildKit({ tmp + "/hat.wav", tmp + "/kick.wav", tmp + "/silent.wav", tmp + "/snare.wav" }, tmp + "/kit");
    CHECK(r.ok);
    CHECK(r.hits == 3);
    CHECK(r.error.find("silent.wav") != std::string::npos);
    const auto files = listWavs(tmp + "/kit");
    CHECK(files.size() == 3);
    CHECK(files[0] == "1-kick kick.wav");
    CHECK(files[1] == "3-snare snare.wav");
    CHECK(files[2] == "7-hat hat.wav");
    Sample s;
    std::string err;
    CHECK(loadWav(tmp + "/kit/7-hat hat.wav", s, err));
    CHECK(s.data.size() < size_t(0.21 * 48000));  // leading silence gone
    float peak = 0;
    for (float v : s.data) peak = std::max(peak, std::fabs(v));
    CHECK(std::fabs(peak - 0.89f) < 0.01f);
}

// ---- CRD-style features ----

int hitsOn(Engine& e, int box, int steps, int* total = nullptr) {
    Hit hits[kBoxes];
    int n = 0, all = 0;
    for (int s = 0; s < steps; ++s) {
        const int k = e.step(hits);
        all += k;
        for (int i = 0; i < k; ++i) n += hits[i].box == box;
    }
    if (total) *total = all;
    return n;
}

void pickModeFiresOneWire() {
    const char* text = "seeds 1 x...............\nwire 1 2 100 1 100\nwire 1 3 100 1 100\nwire 1 4 100 1 100\n";
    Engine split = fromText(text), pick = fromText(text);
    pick.globals.boxes[0].mode = MODE_PICK;
    Hit hits[kBoxes];
    split.step(hits);
    pick.step(hits);
    CHECK(split.step(hits) == 3);
    CHECK(pick.step(hits) == 1);
}

void pickModeLeftoverEndsTheChain() {
    Engine e = fromText("seeds 1 x...............\nwire 1 2 30 1 100\n");
    e.globals.boxes[0].mode = MODE_PICK;
    const int n = hitsOn(e, 1, 16 * 400);
    CHECK(n > 400 * 0.2 && n < 400 * 0.4);  // about 30 % of the kicks carry on
}

void startPatternsFire() {
    Engine e;
    e.globals.boxes[2].start = START_BEATS;
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps; ++s) {
        const int n = e.step(hits);
        CHECK(n == (s % 4 == 0 ? 1 : 0));
        if (n) CHECK(hits[0].box == 2);
    }
    e.globals.boxes[2].start = START_THIRDS;
    CHECK(hitsOn(e, 2, kSteps) == 5);
}

void floodCapsPulsesInFlight() {
    Engine e = fromText("seeds 1 xxxxxxxxxxxxxxxx\nwire 1 2 100 8 100\nwire 1 3 100 9 100\nwire 1 4 100 10 100\n");
    e.globals.flood = 3;
    Hit hits[kBoxes];
    for (int s = 0; s < 64; ++s) {
        e.step(hits);
        CHECK(e.inFlight() <= 3);
    }
    e.globals.flood = 0;
    for (int s = 0; s < 32; ++s) e.step(hits);
    CHECK(e.inFlight() > 3);
}

void restartRelightsADeadChain() {
    Engine e;  // no start pattern at all: silent ...
    int total = 0;
    hitsOn(e, 0, 32, &total);
    CHECK(total == 0);
    e.globals.restart = 2;  // ... until restart lights box 4 after two quiet steps
    e.globals.startBox = 3;
    std::vector<int> at;
    Hit hits[kBoxes];
    for (int s = 0; s < 30; ++s) {
        const int n = e.step(hits);
        if (n) {
            CHECK(n == 1 && hits[0].box == 3);
            at.push_back(s);
        }
    }
    CHECK(at.size() >= 9);
    for (size_t i = 1; i < at.size(); ++i) CHECK(at[i] - at[i - 1] == 3);
}

void rollsMarkTheirHits() {
    Engine e = fromText("seeds 1 x...x...x...x...\n");
    e.globals.boxes[0].rollChance = 1.0f;
    e.globals.boxes[0].rollType = ROLL_FLAM;
    Hit hits[kBoxes];
    for (int s = 0; s < kSteps; ++s)
        if (e.step(hits)) CHECK(hits[0].roll == ROLL_FLAM);
    e.globals.boxes[0].rollChance = 0.0f;
    for (int s = 0; s < kSteps; ++s)
        if (e.step(hits)) CHECK(hits[0].roll == ROLL_NONE);
}

void pausesComeAndGo() {
    Engine e = fromText("seeds 2 xxxxxxxxxxxxxxxx\n");
    e.globals.pauses = 1.0f;
    e.globals.pauseGap = 4;
    e.globals.pauseMix = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f };  // cuts only
    e.globals.returnChance = 1.0f;                                 // kick + snare on every return
    Hit hits[kBoxes];
    int paused = 0, starts = 0, returns = 0;
    for (int s = 0; s < 16 * 32; ++s) {
        const int n = e.step(hits);
        if (e.paused() != PAUSE_NONE) {
            CHECK(e.paused() == PAUSE_CUT);
            ++paused;
        }
        starts += e.events().pauseStarted != PAUSE_NONE;
        if (e.events().returned) {
            ++returns;
            int kick = 0, snare = 0;
            for (int i = 0; i < n; ++i) kick += hits[i].box == 0, snare += hits[i].box == 2;
            CHECK(kick == 1 && snare == 1);
        }
    }
    CHECK(starts > 10);
    CHECK(paused > starts);
    CHECK(returns >= starts - 1);
}

void holdFreezesTheBar() {
    Engine e = fromText("seeds 1 x.x.x.x.x.x.x.x.\n");
    Hit hits[kBoxes];
    e.step(hits);
    e.step(hits);
    const int at = e.stepInBar();
    e.pauseNow(PAUSE_HOLD, 3);
    for (int i = 0; i < 3; ++i) {
        CHECK(e.step(hits) == 0);
        CHECK(e.stepInBar() == at);
    }
    CHECK(e.step(hits) == 1);  // resumes where it stopped: step 3 has a hit
    CHECK(e.events().returned);
    CHECK(e.stepInBar() == at + 1);
}

void presetRoundTripWithEverything() {
    const char* text = R"(
seed 7
lock 2
bpm 132
swing 0.18
damage 0.35
flood 12
restart rnd 2
pauses 0.5
pause-gap 10
pause-max 12
pause-mix 0.3 0.3 0.2 0.1 0.1 0.1
return 0.7 1 3
box 1 mode pick start beats
box 3 roll 0.25 burst tune -3 decay 0.5 level 0.8 send 0.4
reverb 0.3 0.9
wire 1 3 90 16 100
)";
    Graph g;
    Globals gl;
    CHECK(parsePreset(text, g, gl).line == 0);
    CHECK(gl.bpm == 132.0f && gl.flood == 12 && gl.restart == -1 && gl.startBox == 1);
    CHECK(gl.pauseMax == 12 && gl.returnBoxes == 0b101 && gl.boxes[0].mode == MODE_PICK);
    CHECK(gl.boxes[0].start == START_BEATS && gl.boxes[2].rollType == ROLL_BURST && gl.boxes[2].tune == -3.0f);
    CHECK(g.wires[0][2].delay == 16);
    const std::string once = writePreset(g, gl);
    Graph g2;
    Globals gl2;
    CHECK(parsePreset(once, g2, gl2).line == 0);
    CHECK(writePreset(g2, gl2) == once);
    CHECK(gl2.swing == gl.swing && gl2.pauseMix == gl.pauseMix && gl2.boxes[2].decay == 0.5f);
}

// Performer: count the sounds each box starts over some clock steps.
std::array<int, kBoxes> perform(Performer& p, int steps, int samplesPerStep, int* pausedSounds = nullptr) {
    std::array<int, kBoxes> n{};
    Performer::Frame f;
    for (int s = 0; s < steps; ++s) {
        p.clockTick();
        for (int i = 0; i < samplesPerStep; ++i) {
            p.tick(f);
            for (int b = 0; b < kBoxes; ++b) {
                if (!(f.fired & (1u << b))) continue;
                ++n[size_t(b)];
                if (pausedSounds && p.pauseShown() != PAUSE_NONE) ++*pausedSounds;
            }
        }
    }
    return n;
}

void performerPlaysGestures() {
    Performer p;
    p.setSampleRate(48000.0f);
    parsePreset("seeds 1 x...............\n", p.engine.graph, p.engine.globals);
    p.engine.globals.boxes[0].rollChance = 1.0f;
    p.engine.globals.boxes[0].rollType = ROLL_ROLL;
    CHECK(perform(p, 16, 6000)[0] == 4);
    p.engine.globals.boxes[0].rollType = ROLL_FLAM;
    CHECK(perform(p, 16, 6000)[0] == 2);
    p.engine.globals.boxes[0].rollChance = 0.0f;
    CHECK(perform(p, 16, 6000)[0] == 1);
}

void performerSwingsEverySecondStep() {
    Performer p;
    p.setSampleRate(48000.0f);
    p.engine.globals.boxes[0].start = START_EIGHTHS;  // steps 1, 3, 5: straight
    p.engine.globals.boxes[1].start = START_OFFBEATS;  // steps 3, 7: straight too
    p.engine.globals.swing = 0.25f;
    perform(p, 4, 4000);  // the clock length is learnt from the ticks
    // a box on the odd steps: none in this pattern; put one there and look where it lands
    p.reset();
    parsePreset("seeds 1 .x..............\n", p.engine.graph, p.engine.globals);
    p.engine.globals.swing = 0.25f;
    Performer::Frame f;
    int firedAt = -1, sample = 0;
    for (int s = 0; s < 3; ++s) {
        p.clockTick();
        for (int i = 0; i < 4000; ++i, ++sample) {
            p.tick(f);
            if (f.fired & 1u) firedAt = sample;
        }
    }
    CHECK(firedAt >= 4000 + 990 && firedAt <= 4000 + 1010);  // a quarter step late
}

void performerCutMutesThePause() {
    Performer p;
    p.setSampleRate(48000.0f);
    parsePreset("seeds 1 xxxxxxxxxxxxxxxx\n", p.engine.graph, p.engine.globals);
    perform(p, 2, 3000);
    p.engine.pauseNow(PAUSE_CUT, 4);
    CHECK(perform(p, 4, 3000)[0] == 0);
    CHECK(perform(p, 4, 3000)[0] == 4);
}

void performerHalfAndRush() {
    Performer p;
    p.setSampleRate(48000.0f);
    parsePreset("seeds 1 xxxxxxxxxxxxxxxx\n", p.engine.graph, p.engine.globals);
    perform(p, 2, 3000);
    p.engine.pauseNow(PAUSE_HALF, 4);  // 4 paused engine steps over 7 clocks, then normal again
    CHECK(perform(p, 8, 3000)[0] == 5);
    perform(p, 2, 3000);
    p.engine.pauseNow(PAUSE_RUSH, 8);  // 8 engine steps over 4 clocks
    CHECK(perform(p, 4, 3000)[0] == 8);
}

void damageStaysBounded() {
    Damage d;
    float peak = 0.0f, diff = 0.0f;
    for (int i = 0; i < 4800; ++i) {
        const float x = 1.5f * std::sin(float(i) * 0.05f);
        const float y = d.process(x, 0.9f);
        peak = std::max(peak, std::fabs(y));
        diff += std::fabs(y - x);
    }
    CHECK(peak <= 1.0f && diff > 100.0f);
    CHECK(d.process(0.3f, 0.0f) == 0.3f);
}

void tunedBoxPlaysFaster() {
    Sample s;
    s.data.assign(4800, 0.5f);
    Kit k;
    k.samples[0] = s;
    KitPlayer p;
    p.setSampleRate(48000.0f);
    p.setKit(&k);
    p.setBox(0, 12.0f, 1.0f, 1.0f);  // an octave up: half as long
    p.trigger(0, 1.0f);
    int n = 0;
    while (p.tick() != 0.0f && n < 10000) ++n;
    CHECK(n > 2350 && n < 2450);
    p.setBox(0, 0.0f, 0.2f, 0.5f);  // short decay, half level
    p.trigger(0, 1.0f);
    const float first = p.tick();
    CHECK(std::fabs(first - 0.25f) < 0.01f);
    float last = 0.0f;
    for (int i = 0; i < 2000; ++i) last = p.tick();
    CHECK(last < 0.25f * 0.1f);
}

// Sum of |send| and |wet| over some clock steps.
void sendAndWet(Performer& p, int steps, float& send, float& wet, float& dry) {
    Performer::Frame f;
    send = wet = dry = 0.0f;
    for (int s = 0; s < steps; ++s) {
        p.clockTick();
        for (int i = 0; i < 6000; ++i) {
            p.tick(f);
            send += std::fabs(f.send);
            wet += std::fabs(f.wetL) + std::fabs(f.wetR);
            dry += std::fabs(f.mix);
        }
    }
}

void throwSendsWhatStartsWhileHeld() {
    Performer p;
    p.setSampleRate(48000.0f);
    parsePreset("seeds 1 x...x...x...x...\n", p.engine.graph, p.engine.globals);
    float send, wet, dry;
    sendAndWet(p, 16, send, wet, dry);
    CHECK(dry > 0.0f && send == 0.0f && wet == 0.0f);  // no send, no throw: dry only
    p.setThrow(true);
    sendAndWet(p, 2, send, wet, dry);  // the hit on step 1 starts while held
    CHECK(send > 0.0f && wet > 0.0f);
    p.setThrow(false);
    float tailWet;
    sendAndWet(p, 1, send, tailWet, dry);  // the thrown hit still rings into the reverb
    CHECK(send > 0.0f);
    sendAndWet(p, 1, send, wet, dry);      // the next hit (step 5) starts after letting go: dry
    float later;
    sendAndWet(p, 8, send, later, dry);
    CHECK(send == 0.0f);
    CHECK(later < tailWet * 8.0f);  // the tail dies away
}

void boxSendFeedsTheReverb() {
    Performer p;
    p.setSampleRate(48000.0f);
    parsePreset("seeds 1 x...x...x...x...\nbox 1 send 0.5\nreverb 0.8 0.7\n", p.engine.graph, p.engine.globals);
    float send, wet, dry;
    sendAndWet(p, 16, send, wet, dry);
    CHECK(std::fabs(send / dry - 0.5f) < 0.05f);
    CHECK(wet > dry * 0.05f && wet < dry * 3.0f);  // audible, not exploding
}

// drumio: hits from outside play at once; their delayed wires count from the nearest step
void fireNowPlaysAtOnceAndChainsFromTheNearestStep() {
    for (bool next : { false, true }) {
        Engine e;
        e.graph.wires[0][1] = Wire{ true, 1.0f, 0, 0.5f };  // delay 0: sounds with it
        e.graph.wires[0][2] = Wire{ true, 1.0f, 2, 0.8f };  // two steps later
        Hit hits[kBoxes];
        e.step(hits);  // one step played (nothing)
        const int n = e.fireNow(0, 0.9f, next, hits);
        CHECK(n == 2);
        CHECK(hits[0].box == 0 && hits[0].velocity == 0.9f);
        CHECK(hits[1].box == 1 && std::fabs(hits[1].velocity - 0.45f) < 1e-6f);
        // belonging to the step just played: box 3 on the next step + 1; to the coming one: + 2
        int at = -1;
        for (int s = 1; s <= 4 && at < 0; ++s) {
            const int m = e.step(hits);
            for (int i = 0; i < m; ++i)
                if (hits[i].box == 2) at = s;
        }
        CHECK(at == (next ? 3 : 2));
    }
}

// drumio Triggers mode: no start boxes, no restarts; outside fires still chain
void patternOffLeavesOnlyOutsideHits() {
    Engine e;
    e.graph.seeds[0] = 0xFFFFu;
    e.globals.restart = 1;
    e.globals.pattern = false;
    Hit hits[kBoxes];
    int total = 0;
    for (int s = 0; s < 3 * kSteps; ++s) total += e.step(hits);
    CHECK(total == 0);
    e.fire(0, 1.0f);
    CHECK(e.step(hits) == 1);
}

// a pitched note: a hit a fifth up plays the sample faster
void pitchedHitPlaysFaster() {
    Sample smp;
    smp.sampleRate = 48000.0f;
    smp.data.assign(48000, 0.5f);  // one second of DC: how long it lasts tells the speed
    Kit kit;
    kit.samples[0] = smp;
    auto length = [&](float semis) {
        KitPlayer p;
        p.setSampleRate(48000.0f);
        p.setKit(&kit);
        p.trigger(0, 1.0f, 0, semis);
        int n = 0;
        float box[kBoxes];
        while (n < 96000) {
            p.tick(box);
            if (box[0] == 0.0f && n > 10) break;
            ++n;
        }
        return n;
    };
    const int base = length(0.0f), fifth = length(7.0f);
    CHECK(std::abs(double(base) / double(fifth) - std::pow(2.0, 7.0 / 12.0)) < 0.02);
}

}  // namespace

int main() {
    struct { const char* name; void (*fn)(); } tests[] = {
        { "seeds fire on their steps", seedsFireOnTheirSteps },
        { "certain wire arrives after its delay", certainWireArrivesAfterDelay },
        { "delay 0 layers on the same step", zeroDelayLayersOnSameStep },
        { "same seed, same pattern", sameSeedSamePattern },
        { "different seed, different pattern", differentSeedDifferentPattern },
        { "lock repeats from the second loop", lockRepeatsFromSecondLoop },
        { "unlocked does not repeat", unlockedDoesNotRepeat },
        { "loops cannot run away", loopsCannotRunAway },
        { "velocity decay ends loops", velocityDecayEndsLoops },
        { "density 0 silences wires", densityZeroSilencesWires },
        { "external fire lands on next step", externalFireLandsOnNextStep },
        { "preset round trip", presetRoundTrip },
        { "preset errors name the line", presetErrorsNameTheLine },
        { "decodes PCM and float WAVs", decodesPcmAndFloat },
        { "rejects bad WAVs", rejectsBadWavs },
        { "caps long samples", capsLongSamples },
        { "assigns numbered files first", assignsNumberedFilesFirst },
        { "player falls back to test voices", playerFallsBackToTestVoices },
        { "resamples to the output rate", resamplesToOutputRate },
        { "kit maker: each role goes to its box", rolesGoToTheirBoxes },
        { "kit maker: one loop fills all 8 boxes", kitFromOneLoop },
        { "kit maker: few hits leave boxes free", fewHitsLeaveBoxesFree },
        { "pick mode fires one wire", pickModeFiresOneWire },
        { "pick mode: the leftover ends the chain", pickModeLeftoverEndsTheChain },
        { "start patterns fire", startPatternsFire },
        { "flood caps pulses in flight", floodCapsPulsesInFlight },
        { "restart relights a dead chain", restartRelightsADeadChain },
        { "rolls mark their hits", rollsMarkTheirHits },
        { "pauses come and go, hard hit on return", pausesComeAndGo },
        { "hold freezes the bar", holdFreezesTheBar },
        { "preset round trip with every setting", presetRoundTripWithEverything },
        { "performer plays gestures", performerPlaysGestures },
        { "performer swings every second step", performerSwingsEverySecondStep },
        { "performer: cut mutes the pause", performerCutMutesThePause },
        { "performer: half time and rush", performerHalfAndRush },
        { "damage stays bounded", damageStaysBounded },
        { "tuned box plays faster, decay fades", tunedBoxPlaysFaster },
        { "throw sends what starts while held", throwSendsWhatStartsWhileHeld },
        { "box send feeds the reverb", boxSendFeedsTheReverb },
        { "fire now: at once, chains from the nearest step", fireNowPlaysAtOnceAndChainsFromTheNearestStep },
        { "pattern off: only outside hits", patternOffLeavesOnlyOutsideHits },
        { "pitched hit plays faster", pitchedHitPlaysFaster },
    };
    for (auto& t : tests) {
        int before = failures;
        t.fn();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
    }
    std::printf("%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
