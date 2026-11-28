// Thrum: a 2-4 band downward compressor for the quad bus (FL FR RL RR).
// Plain C++17: no JUCE, no SSP code; the same engine runs on the SSP, in the tests and the renderer.
//
// Shape of the work:
//   - All four channels travel as the four lanes of one F4 (one NEON register), with one set of
//     coefficients: four channels cost what one would.
//   - Per sample: the crossover (2 SVFs per split, + 1 allpass SVF per band that skips a split), a
//     level catch per band (peak: running max, RMS: running sum of squares), and a gain ramp.
//   - Per tick (3 kHz: 16 samples at 48 kHz, 32 at 96, 64 at 192): linking, log2, the gain curve,
//     attack / release, makeup, mix, solo, exp2. Coefficients are cached when settings change.
//   - A tick is processed in two passes over its samples (filter + detect, then gain), so the gain
//     of a tick already answers that tick's own level: no lag, no added latency.
//   - Mix is free: the dry signal is the bands' sum at unity (phase-identical to the wet bands),
//     so mix folds into each band's gain. Input / output gain fold in the same way.
//   - Every hand-set gain (makeup, mix, in / out, band bypass, solo) glides over ~15 ms, and the
//     global bypass crossfades, so turning or switching them never clicks.
//
// Real-time rules: no allocation, no locks, no I/O after prepare().
#pragma once

#include <array>
#include <cstdint>

#include "thrum/Crossover.h"
#include "thrum/F4.h"

namespace thrum {

constexpr int kLanes = 4;    // FL FR RL RR
constexpr int kMaxBands = 4;
constexpr float kTickHz = 3000.0f;
constexpr int kMaxTick = 128;  // samples per tick at most (sample rates up to 384 kHz)
constexpr float kGrFullScaleDb = 24.0f;  // GR CV outputs: 0 dB -> 0.0, 24 dB -> 1.0 (+5 V)

enum class Link { Independent = 0, FrontRear, LeftRight, All };
enum class Detect { Peak = 0, Rms };

struct BandSettings {
    float thresholdDb = -18.0f;  // -60..0
    float ratio = 3.0f;          // 1..20; 100 and above = infinity
    float attackMs = 10.0f;      // 0.3..200
    float releaseMs = 150.0f;    // 10..2000
    float makeupDb = 0.0f;       // -12..+24
    bool bypass = false;         // band passes at 0 dB
    bool solo = false;           // when any band is soloed, the others are muted
    float liftDb = 0.0f;         // upward compression: below threshold the ratio works in reverse,
                                 // raising quiet material by at most this much (0 = off, ..18)
    float rangeDb = 48.0f;       // most reduction in this band (and never more than Settings::rangeDb)
};

struct Settings {
    int bands = 3;                                    // 2, 3 or 4
    std::array<float, 3> xover{ { 150.0f, 1500.0f, 6000.0f } };  // Hz; X1 < X2 < X3 (kept 1/3 oct apart)
    std::array<BandSettings, kMaxBands> band{};
    float inputDb = 0.0f;
    float outputDb = 0.0f;
    float mix = 1.0f;                // 0 = dry (the bands' sum at unity), 1 = compressed
    Link link = Link::FrontRear;
    float linkAmount = 1.0f;         // 0 = each lane alone .. 1 = fully linked by the mode
    Detect detect = Detect::Peak;
    float kneeDb = 6.0f;             // soft knee width, 0..24
    float rangeDb = 48.0f;           // most reduction any band applies (each band also has its own)
    float autoRelease = 0.0f;        // 0..1: program-dependent release. Short peaks release up to 6x
                                     // faster than the set time, sustained reduction at the set time
    float thresholdOffsetDb = 0.0f;  // added to every band's threshold (THR CV)
    bool bypass = false;             // everything off: input passes untouched
};

struct Meters {
    std::array<std::array<float, kLanes>, kMaxBands> grDb{};     // reduction per band and lane (>= 0), now
    std::array<std::array<float, kLanes>, kMaxBands> grMaxDb{};  // the most since the last clearPeaks()
    std::array<float, kLanes> inPeak{}, outPeak{};             // linear, since the last clearPeaks()
    std::array<float, kMaxBands> levelDb{};  // what each band's curve sees now (input gain included; loudest lane)
    std::array<float, kMaxBands> liftDb{};   // each band's upward gain now (loudest lane, >= 0)
};

class Compressor {
public:
    void prepare(float sampleRate);
    void reset();                    // clears filters and envelopes
    void set(const Settings& s);     // once per block on the audio thread
    const Settings& settings() const { return s_; }

    // In place: ch[0..3] are input on the way in and output on the way out (as the SSP's buffers).
    // gr (optional, entries may be null): per band, the reduction as CV, 0..1 for 0..24 dB, the
    // largest of the four lanes, ramped like the gains.
    // key (optional): an external sidechain. It goes through its own copy of the crossover, and
    // each band's detector listens to the key's band instead of the four channels (so all four
    // lanes get the same reduction; link has nothing left to do). gr may share memory with key:
    // each tick reads its key samples before it writes its GR samples.
    void process(float* const* ch, int n, float* const* gr = nullptr, const float* key = nullptr);

    int tickLength() const { return tick_; }
    const Meters& meters() const { return meters_; }
    void clearPeaks();               // resets inPeak / outPeak (the UI calls this after reading)

    // The static curve: reduction in dB (>= 0) for a level over threshold `overDb`.
    static float gainReduction(float overDb, float ratio, float kneeDb, float rangeDb);

private:
    template <int B, bool Rms> void runTick(float* const* ch, int offset, int m, float* const* gr);
    void control(int m);  // the per-tick part
    void updateXovers(int m);
    void updateCoefs();

    float sr_ = 48000.0f;
    int tick_ = 16;
    Settings s_;
    int activeBands_ = 3;

    // crossover
    std::array<float, 3> xTarget_{ { 150.0f, 1500.0f, 6000.0f } }, xNow_{}, xSet_{};
    std::array<SvfCoefs, 3> xc_{};
    // one crossover's filter states (the splits' meaning depends on the band count, see split())
    struct Bank {
        Split s1, s2, s3;  // splits
        Svf apA, apB;      // compensating allpasses
        void reset() {
            s1.reset();
            s2.reset();
            s3.reset();
            apA.reset();
            apB.reset();
        }
    };
    template <int B> void split(Bank& bank, const F4* x, int m, F4* t0, F4* t1, F4* t2, F4* t3);
    Bank audio_, keyBank_;  // the four channels; the KEY input (in every lane)
    const float* key_ = nullptr;  // this block's key, or null
    bool keyWasOn_ = false;
    bool xoverFresh_ = true;

    // per band state
    struct Band {
        F4 peak{}, sumSq{};  // this tick's level catch
        F4 power{};          // RMS: smoothed power
        F4 gr{};             // smoothed reduction, dB (negative: lift); the fast stage with auto release
        F4 grSlow{};         // auto release: the slow stage (slow attack, the set release)
        F4 g{}, inc{}, target{};  // gain ramp (linear)
        float grCv = 0.0f, grCvInc = 0.0f;
        // cached per settings change
        float thr = -18.0f, slope = 0.0f, makeup = 0.0f;
        float atk = 0.0f, rel = 0.0f;  // per-tick ballistics coefficients
        float atkMs = -1.0f, relMs = -1.0f;  // what atk / rel were computed from
        float relFast = 0.0f, autoFor = -1.0f;  // auto release: the fast stage's coefficient, for this amount
        float range = 48.0f, lift = 0.0f;
        // gliding hand-set values
        float mkS = 0.0f, muteS = 1.0f, bypS = 0.0f;
    };
    std::array<Band, kMaxBands> b_{};
    float rmsCoef_ = 0.0f;   // per tick
    float slowAtk_ = 0.0f;   // per tick: auto release's slow stage attacks over ~300 ms
    float xoverCoef_ = 0.0f; // per tick (crossover glide)
    float invTick_ = 1.0f / 16.0f;
    float io_ = 1.0f;         // input * output gain, linear (folded into the band gains)
    float ioDb_ = 0.0f;       // what io_ was computed from
    float glideCoef_ = 0.0f;  // per tick, ~15 ms
    float ioS_ = 1.0f, mixS_ = 1.0f, bypassS_ = 0.0f;  // gliding
    bool glideFresh_ = true, bypassFresh_ = true;
    bool anySolo_ = false;
    bool wasBypassed_ = false;
    F4 inPk_{}, outPk_{};

    // one tick of band audio, frames of 4 lanes
    alignas(16) std::array<std::array<F4, kMaxTick>, kMaxBands> buf_{};
    alignas(16) std::array<F4, kMaxTick> xbuf_{};  // the tick's input frames
    alignas(16) std::array<std::array<F4, kMaxTick>, kMaxBands> kbuf_{};  // the key's bands
    alignas(16) std::array<F4, kMaxTick> kxbuf_{};                        // the key, in every lane

    Meters meters_{};
};

}  // namespace thrum
