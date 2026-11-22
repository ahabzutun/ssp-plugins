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
    };
    for (auto& t : tests) {
        int before = failures;
        t.fn();
        std::printf("%s %s\n", failures == before ? "ok  " : "FAIL", t.name);
    }
    std::printf("%s\n", failures ? "SOME TESTS FAILED" : "all tests passed");
    return failures ? 1 : 0;
}
