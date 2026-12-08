// Schwarm engine: fragments as particles in a 2D field that set each other off.
// Plain C++17, no JUCE, no SSP. Fixed memory after construction; process() never
// allocates, locks or touches files.
//
// Time: everything is counted in samples. Events, control (motion 120 Hz, links 30 Hz)
// and grain spawning are handled at the start of 32-sample chunks.
#pragma once

#include <array>
#include <cmath>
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

enum Pattern {
    P_REST, P_ORBIT, P_CLUSTERS, P_TIDE, P_BREATHE, P_LATTICE, P_SWIRL, P_SCATTER,
    // added in 0.3 (appended, so saved patches keep their pattern)
    P_RING, P_SPIRAL, P_PENDULUM, P_LANES, P_SPLIT, P_PULSE, P_SNAKE, P_BLOB,
    P_SHEAR, P_VORTEX, P_RAIN, P_PLANETS, P_WEAVE, P_MIRROR, P_TANGLE, P_COLUMNS
};
const char* patternName(int p);

enum class State { Apart, Merging, Returning };

// How a trigger plays at the play point (MYCEL's MODE)
enum PlayMode { M_NETWORK, M_POINT, M_RING, M_PATH };
const char* modeName(int m);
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
    float pull = 0.5f;    // 0..1: gravity of the play point (0.75 = before 0.5)
    // 0.7 (MYCEL's controls)
    int mode = M_NETWORK;   // NETWORK: plays near the point and the hit runs through the links;
                            // POINT: near the point, no chain; RING: round the point's radius, a step
                            // per trigger; PATH: from fragment to the most similar next one
    float memory = 0.4f;    // 0..1: links that carry hits are remembered (preferred, kept) and fade
    float explore = 0.5f;   // 0..1: Auto: 0 = stay close to what played, 1 = always something new
    float chopMs = 2000.0f; // 20..2000: how much of each fragment is read (ms of the recording)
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
    float pointHeat = 0.0f;  // flashes when the play point is triggered
    float stretchNow = 1.0f, mixNow = 0.0f;
    int patternFrom = 0;   // while Motion blends between patterns: from patternFrom to pattern
    float blend = 1.0f;
    int mode = 0;  // over the sounding voices: mean stretch, mean exchange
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
    void setGate(float db) { gate_ = std::pow(10.0f, db / 20.0f); }  // onsets need this level
    float level() const { return level_; }       // 0..1
    float brightness() const { return bright_; }  // 0..1

private:
    float aAtt_ = 0, aRel_ = 0, aSlow_ = 0, aLp_ = 0, aBr_ = 0;
    float env_ = 0, slow_ = 0, lp_ = 0, brEnv_ = 0, level_ = 0, bright_ = 0;
    bool armed_ = true;
    float gate_ = 0.022f;  // -33 dB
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
    // the play point (attrX/Y/Z): a particle inside its radius (in 3D), by dice weighted to the
    // centre, preferring ones that are not resting
    void touchPoint(float velocity, float pitch = 0.0f);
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
        uint8_t nearest = 0;     // nearest other particle in 3D (updated with the links)
        float nearestDist = 1.0f;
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
        // exchange: the same window also reads the neighbour's audio, mixed in by `mix`
        const float* nbData = nullptr;
        double nbLen = 0, nbPos = 0;
        uint32_t nbIlen = 0;
        float mix = 0;
        // fast reading: sample at local position p (0 .. span) is base[+-int(p)], interpolated;
        // backwards for a reversed voice. Both stay inside their fragments by construction.
        const float* base = nullptr;
        const float* nbBase = nullptr;
        float p = 0, pInc = 1;
    };
    struct Voice {
        bool on = false, fading = false, granular = false, reverse = false, plainOn = true;
        int frag = 0;
        float vel = 0, gL = 0.7071f, gR = 0.7071f, rate = 1;
        float lp = 0, lpA = 1;  // depth: one-pole low-pass (lpA 1 = open)
        double plainPos = 0, cursor = 0;
        float plainFade = 1, stretchSm = 1, stretchFactor = 1, share = 0;
        int age = 0, grainTimer = 0, borrowFrag = -1;
        float mix = 0, mixTarget = 0;  // exchange with borrowFrag, smoothed per chunk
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
    void updateLinks(int from = 0, int to = -1);  // particles from .. to-1 (-1: all)
    void updateAuto(float dt);
    void stepMotion(float dt);               // the tick's motion settings (mf_); particles move in slices
    void moveParticles(int from, int to);    // particles from .. to-1, one 1/120 s step with mf_
    void controlSlice();                     // every chunk: the next share of motion and links
    // network
    void stimulate(int i, float s, int hops, float pitch);
    void fire(int i, float s, int hops, bool forced, float pitchOffset, bool reverse, bool pass = true);
    int pickPath(float velocity);
    void pickAutoPattern();
    void decayMemory(int from = 0, int to = -1);  // rows from .. to-1 (-1: all)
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
    // positions again, packed (kept equal to p_[i].x/y/z wherever those are written): the link
    // search reads all of them for every particle, and 1.5 kB stays in the cache where 13 kB of
    // particles kept being pushed out of it on the SSP
    alignas(16) std::array<float, kMaxFragments> px_{}, py_{}, pz_{};
    uint64_t queueNext_ = 0;  // no event in queue_ is due before this (0: scan)
    std::array<std::array<float, kMaxFragments>, kMaxFragments> featDist_{};
    std::array<float, kMaxFragments> homeZ_{};  // quieter fragments sit further back
    std::array<Event, kQueue> queue_{};
    std::array<Voice, kVoiceSlots> voices_{};
    kette::Rng rng_;

    uint64_t now_ = 0;
    int chunkLeft_ = 0;
    int attackLen_ = 960, plainFadeLen_ = 480;  // 20 ms, 10 ms at the current rate
    float chunkCoef_ = 0.0130429f, mixStep_ = 0.0333333f;  // set by prepare()
    double ctlAcc_ = 0;
    int ctlCount_ = 0;
    // Control work is spread over the chunks between two ticks (Dec 2026): a tick used to move
    // every particle and relink a quarter of them in one chunk, and that chunk's block was the
    // slowest by far. Now each chunk moves 1/ctlSlices_ of the particles and relinks its share;
    // a tick first finishes whatever the last one left.
    struct MotionFrame {
        float dt = 1.0f / 120.0f, b = 1, t = 0, motion = 0, ax = 0.5f, ay = 0.5f, az = 0.5f, radius = 0.2f;
        float pull = 0, dScale = 0, damp = 1, merge = 0;
        int from = 0, to = 0;
        bool one = true;
    };
    MotionFrame mf_{};
    int ctlSlices_ = 12;                 // chunks between ticks (12 at 48 kHz)
    int motionCursor_ = kMaxFragments;   // next particle to move this tick (none before the first)
    int linkCursor_ = 0, linkEnd_ = 0;   // particles still to relink this tick
    float tokens_ = float(kMaxHitsPerSecond);

    // motion
    double motionTime_ = 0;
    float tempoScale_ = 1.0f;
    float pointHeat_ = 0.0f;
    float panMid_ = 0.5f, panSpread_ = 0.25f;
    // modes
    float ringTurn_ = 0.0f;
    int pathCur_ = -1, pathLen_ = 0;
    std::array<int, 8> pathHist_{};
    float pathAx_ = -1, pathAy_ = -1, pathAz_ = -1;
    // memory: how much each link i -> j has been used lately (0..1)
    std::array<std::array<float, kMaxFragments>, kMaxFragments> mem_{};
    // Auto chooses the pattern: base (params.pattern) or one fitting the state
    int autoPattern_ = -1;
    std::array<int, 3> recentPat_{ { -1, -1, -1 } };
    State patState_ = State::Apart;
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
