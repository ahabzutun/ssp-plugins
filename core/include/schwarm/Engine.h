// Schwarm engine: fragments as particles in a 2D field that set each other off.
// Plain C++17, no JUCE, no SSP. Fixed memory after construction; process() never
// allocates, locks or touches files.
//
// Time: everything is counted in samples. Events, control (motion 120 Hz, links 30 Hz)
// and grain spawning are handled at the start of 32-sample chunks.
#pragma once

#include <array>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng
#include "schwarm/Pack.h"

namespace schwarm {

constexpr int kMaxLinks = 6;
constexpr int kVoices = 24;      // voices that may sound at once
constexpr int kVoiceSlots = 30;  // + room for voices fading out
constexpr int kGrains = 4;
constexpr int kQueue = 256;
constexpr int kMaxHops = 12;
constexpr float kMinStimulus = 0.05f;
constexpr int kChunk = 32;
constexpr int kPatterns = 24;
constexpr int kPhraseSteps = 16;
constexpr int kHistory = 8;
constexpr int kCandidates = 8;
constexpr int kMaxHitsPerSecond = 24;
constexpr int kRings = 6;

enum Pattern {
    P_REST, P_ORBIT, P_CLUSTERS, P_TIDE, P_BREATHE, P_LATTICE, P_SWIRL, P_SCATTER,
    // added in 0.3 (appended, so saved patches keep their pattern)
    P_RING, P_SPIRAL, P_PENDULUM, P_LANES, P_SPLIT, P_PULSE, P_SNAKE, P_BLOB,
    P_SHEAR, P_VORTEX, P_RAIN, P_PLANETS, P_WEAVE, P_MIRROR, P_TANGLE, P_COLUMNS
};
const char* patternName(int p);

enum class State { Apart, Merging, Returning };
const char* stateName(State s);

// Set by the host before each process() call.
struct Params {
    // network
    int reach = 3;            // links per particle, 2..6
    float likeness = 0.3f;    // 0..1: how much sound similarity counts in "near"
    float spread = 0.8f;      // 0..1.5: share of a hit passed on
    float rest = 0.15f;       // seconds a particle rests after firing
    float delay = 0.4f;       // 0..1: scales propagation delay (20 ms .. 1 s)
    bool sync = false;        // snap arrivals to the clock's 16th grid
    // motion
    int pattern = P_ORBIT;
    float motion = 0.5f;      // 0..1: pattern pull against home
    float rate = 1.0f;        // 0.15..3
    bool motionSync = false;  // motion speed follows the clock: rate 1 = 120 bpm
    float swell = 0.3f;       // 0..1
    // sound
    float stretch = 0.0f;     // 0..1 -> 1x..8x (times particle size)
    float grainMs = 60.0f;    // 20..120
    float grainSpread = 0.3f; // 0..1
    float borrow = 0.3f;      // 0..1
    float pitch = 0.0f;       // semitones, -24..24
    float level = 1.0f;       // 0..2
    bool pan = true;
    // play
    float attrX = 0.5f, attrY = 0.5f;  // 0..1
    float radius = 0.2f;               // 0.02..0.6
    float velocity = 0.8f;             // touch velocity 0..1
    bool mute = false;  // nothing new sounds (STOP gate held)
    // depth (0.4): how deep the swarm is. 0 = flat; 1 = full depth, and a particle at the back
    // sounds quieter and darker. attrZ: the attractor's depth (0 = front, 1 = back)
    float depth = 0.5f;
    float attrZ = 0.5f;
    // rings (0.5): ring 1 is the attractor (attrX/Y/Z); rings 2..6 have their own centre. Each
    // ring has a trigger point on its edge at `angle` (turns, 0 = right, counter-clockwise),
    // moved in towards the centre by `inset` and turned by `orbit` (turns per bar).
    struct Ring {
        float x = 0.5f, y = 0.5f, z = 0.5f, angle = 0.0f;
    };
    std::array<Ring, kRings> ring{};  // ring[0].x/y/z unused: ring 1 sits at attrX/Y/Z
    int rings = 1;        // rings in use, 1..6 (the others neither pull nor play)
    float inset = 0.0f;   // 0 = trigger point on the edge .. 1 = at the centre
    float orbit = 0.0f;   // -2..2 turns per bar (120 bpm without a clock)
    float pull = 0.5f;    // 0..1: gravity of each ring (0.75 = before 0.5)
    // autonomous
    bool autoOn = false;
    bool hold = false;
    int phraseBars = 4;  // 1..16
};

struct Snapshot {
    int n = 0;
    std::array<float, kMaxFragments> x{}, y{}, z{}, size{}, act{};
    std::array<std::array<uint8_t, kMaxLinks>, kMaxFragments> links{};
    int nLinks = 0;
    struct Borrow {
        uint8_t from, to;
        float amount;
    };
    std::array<Borrow, kVoices> borrows{};
    int nBorrows = 0;
    float attrX = 0.5f, attrY = 0.5f, radius = 0.2f;
    float energy = 1.0f;
    int state = 0;
    int phraseStep = 0;
    uint32_t phraseIndex = 0;
    int activeVoices = 0;
    bool autoOn = false, hold = false;
    int pattern = 0;
    float tempo = 1.0f;  // motion speed factor from the clock (1 without Motion sync)
    float depth = 0.5f, attrZ = 0.5f;
    int rings = 1;
    std::array<float, kRings> ringX{}, ringY{}, ringZ{}, pointX{}, pointY{}, pointZ{}, ringHeat{};
};

struct HitInfo {
    uint64_t time;  // engine sample time
    int frag;
    float x, y, velocity;
    int hops;  // 0 = touched / phrase step, >0 = passed on by a chain
};

// Audio-input follower for FOLLOW: level, brightness and onsets of a stereo signal.
class Follower {
public:
    void prepare(float sr);
    bool process(float l, float r);  // true on an onset
    float level() const { return level_; }       // 0..1
    float brightness() const { return bright_; }  // 0..1

private:
    float aAtt_ = 0, aRel_ = 0, aSlow_ = 0, aLp_ = 0, aBr_ = 0;
    float env_ = 0, slow_ = 0, lp_ = 0, brEnv_ = 0, level_ = 0, bright_ = 0;
    bool armed_ = true;
    int gap_ = 0, minGap_ = 0;
};

class Engine {
public:
    Engine();

    Params params;

    void prepare(float sampleRate);
    // Switch pack (audio thread). nullptr = silence. The previous pack is no longer read after this.
    void setPack(const Pack* pack);
    const Pack* pack() const { return pack_; }

    // Render n samples (overwrites L and R).
    void process(float* L, float* R, int n);

    // Play
    // pitch: semitones on top of Pitch, for this hit and the chain it starts
    void touch(float x, float y, float velocity, float pitch = 0.0f);  // near (x, y): nearest awake of the 4 nearest
    void touchCircle(float velocity, float pitch = 0.0f);              // a particle inside the attractor's circle
    void touchFragment(int i, float velocity, float pitch = 0.0f);
    // ring k (0..5): the fragment nearest its trigger point (in 3D); nothing if k >= rings
    void triggerRing(int k, float velocity, float pitch = 0.0f);
    void ringCentre(int k, float& x, float& y, float& z) const;
    void ringPoint(int k, float& x, float& y, float& z) const;
    void clockStep();  // a 16th-note clock step, now
    void reset();      // phrase back to step 1, scheduled events dropped
    void stop();       // silence: every voice fades out over 5 ms, chains and charges dropped

    // Autonomous mode
    void nextPhrase();                              // Next
    void restoreAuto(uint32_t seed, uint32_t count);  // seed + phrases played so far
    uint32_t autoSeed() const { return autoSeed_; }
    uint32_t phraseIndex() const { return phraseIndex_; }

    // Output
    void snapshot(Snapshot& s) const;
    uint64_t now() const { return now_; }
    float energy() const { return energy_; }
    // tempo of the clock steps in bpm (16ths), 0 when no clock arrived lately
    float clockBpm() const {
        return haveStep_ && stepPeriod_ > 0 && now_ - lastStep_ < 4 * stepPeriod_ ? 15.0f * sr_ / float(stepPeriod_) : 0.0f;
    }
    int phraseStep() const { return stepInPhrase_; }
    State state() const { return state_; }
    int activeVoices() const;
    // Hits since the last clearHits(); at most kHitLog are kept.
    static constexpr int kHitLog = 64;
    int hitCount() const { return nHits_; }
    const HitInfo& hit(int i) const { return hits_[i]; }
    void clearHits() { nHits_ = 0; }
    uint64_t totalHits() const { return totalHits_; }

private:
    struct Particle {
        float x = 0.5f, y = 0.5f, z = 0.5f, vx = 0, vy = 0, vz = 0;
        float size = 1.0f, act = 0.0f, charge = 0.0f;
        uint8_t chargeHops = 0;
        float chargePitch = 0;
        uint64_t restUntil = 0;
        std::array<uint8_t, kMaxLinks> link{};
        std::array<float, kMaxLinks> linkDist{};  // field distance
        int nLinks = 0;
        float borrowAmt = 0.0f;
        uint8_t borrowFrom = 0;
    };
    struct Event {
        uint64_t time = 0;
        float strength = 0;
        uint8_t frag = 0, hops = 0;
        bool used = false;
        float pitch = 0;  // semitones, carried along the chain
    };
    struct Grain {
        bool on = false;
        int frag = 0;
        double pos = 0;
        float inc = 1;
        int len = 1, age = 0;
        float wPos = 0, wInc = 0;  // window phase, 0..kWindow over the grain
        const float* data = nullptr;  // the fragment's audio, its length
        double flen = 0;
        uint32_t ilen = 0;
    };
    struct Voice {
        bool on = false, fading = false, granular = false, reverse = false, plainOn = true;
        int frag = 0;
        float vel = 0, gL = 0.7071f, gR = 0.7071f, rate = 1;
        float lp = 0, lpA = 1;  // depth: one-pole low-pass (lpA 1 = open)
        double plainPos = 0, cursor = 0;
        float plainFade = 1, stretchSm = 1, stretchFactor = 1, share = 0;
        int age = 0, grainTimer = 0, borrowFrag = -1;
        float fade = 1, fadeStep = 0;
        std::array<Grain, kGrains> grains{};
    };
    struct Phrase {
        struct Step {
            bool on = false;
            float x = 0.5f, y = 0.5f, vel = 0.8f;
        };
        std::array<Step, kPhraseSteps> steps{};
        bool reverse = false;
        int pitchSet = 0;
        float stretchScale = 1.0f;
        std::array<float, 7> desc{};
    };

    // chunk / control
    void chunkStart();
    void controlTick();
    void updateLinks();
    void updateAuto(float dt);
    void stepMotion(float dt);
    // network
    void stimulate(int i, float s, int hops, float pitch);
    void fire(int i, float s, int hops, bool forced, float pitchOffset, bool reverse);
    void schedule(int i, float s, int hops, uint64_t at, float pitch);
    // voices
    void startVoice(int frag, float vel, float pitchOffset, bool reverse);
    void startFade(Voice& v, float seconds);
    void renderVoice(Voice& v, float* L, float* R, int n);  // adds n samples
    void spawnGrain(Voice& v);
    // autonomous
    Phrase makePhrase();
    void advancePhrase();
    static float descDistance(const std::array<float, 7>& a, const std::array<float, 7>& b);
    void playStep();
    int nearest(float x, float y) const;
    int nearestAwake(float x, float y) const;  // nearest that is not resting (else nearest)
    int pickNear(float x, float y, float z = -1.0f) const;  // z < 0: ignore depth

    float sr_ = 48000.0f;
    const Pack* pack_ = nullptr;
    int n_ = 0;
    std::array<Particle, kMaxFragments> p_{};
    std::array<std::array<float, kMaxFragments>, kMaxFragments> featDist_{};
    std::array<float, kMaxFragments> homeZ_{};  // quieter fragments sit further back
    std::array<Event, kQueue> queue_{};
    std::array<Voice, kVoiceSlots> voices_{};
    kette::Rng rng_;

    uint64_t now_ = 0;
    int chunkLeft_ = 0;
    int attackLen_ = 960, plainFadeLen_ = 480;  // 20 ms, 10 ms at the current rate
    double ctlAcc_ = 0;
    int ctlCount_ = 0;
    float tokens_ = float(kMaxHitsPerSecond);

    // motion
    double motionTime_ = 0;
    float tempoScale_ = 1.0f;
    double orbitPhase_ = 0;  // turns
    std::array<float, kRings> ringHeat_{};
    int patFrom_ = P_ORBIT, patTo_ = P_ORBIT;
    float blend_ = 1.0f;

    // clock
    uint64_t lastStep_ = 0;
    uint64_t stepPeriod_ = 0;
    bool haveStep_ = false;

    // autonomous
    kette::Rng autoRng_;
    uint32_t autoSeed_ = 1;
    uint32_t phraseIndex_ = 0;
    Phrase phrase_{};
    std::array<std::array<float, 7>, kHistory> history_{};
    int nHistory_ = 0, historyPos_ = 0;
    int stepInPhrase_ = 0;
    bool wantNext_ = false;
    float energy_ = 1.0f;
    State state_ = State::Apart;
    float stateTime_ = 0;
    float hitShort_ = 0, hitLong_ = 0;
    uint64_t lastTotalHits_ = 0;
    float mScale_ = 1, sScale_ = 1, bScale_ = 1, tScale_ = 1, spScale_ = 1, pull_ = 0;

    // hits
    std::array<HitInfo, kHitLog> hits_{};
    int nHits_ = 0;
    uint64_t totalHits_ = 0;
};

}  // namespace schwarm
