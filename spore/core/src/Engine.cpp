#include "spore/Engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SPORE_NEON 1
#endif

namespace spore {

namespace {
constexpr float kTwoPi = 6.28318530718f;
constexpr float kPi = 3.14159265359f;
constexpr float kMaxRadius = 1.6f;  // partials further out are pulled back to this

float laneX(int l) { return float(l) / float(kLanes - 1); }  // 0 = lowest lane, 1 = highest

// ~tanh, linear near 0, +-1 at the ends
float saturate(float x) {
    if (x > 3.0f) return 1.0f;
    if (x < -3.0f) return -1.0f;
    const float x2 = x * x;
    return std::clamp(x * (27.0f + x2) / (27.0f + 9.0f * x2), -1.0f, 1.0f);  // rounding can pass 1
}
// clean up to +-0.5, then a smooth knee into +-1 (reached at +-2)
float softClip(float x) {
    const float ax = std::fabs(x);
    if (ax <= 0.5f) return x;
    const float y = 0.5f + 0.5f * saturate((ax - 0.5f) * 2.0f);
    return x < 0.0f ? -y : y;
}

// Cheap 2^x and log2(x) for the control-rate shaping (relative error ~1e-5). Pitch itself never
// goes through these unless Stretch is on.
float fastExp2(float x) {
    x = std::clamp(x, -126.0f, 126.0f);
    const float fi = std::floor(x), f = x - fi;
    const float p = 1.0f + f * (0.6931472f + f * (0.2402265f + f * (0.0555041f + f * (0.0096181f + f * 0.0013334f))));
    const int32_t bits = (int32_t(fi) + 127) << 23;
    float scale;
    std::memcpy(&scale, &bits, 4);
    return p * scale;
}
float fastLog2(float x) {  // x > 0
    uint32_t bits;
    std::memcpy(&bits, &x, 4);
    const float e = float(int((bits >> 23) & 255u) - 127);
    bits = (bits & 0x7FFFFFu) | 0x3F800000u;
    float m;
    std::memcpy(&m, &bits, 4);  // 1..2
    const float t = (m - 1.0f) / (m + 1.0f), t2 = t * t;
    return e + 2.8853901f * t * (1.0f + t2 * (0.33333333f + t2 * (0.2f + t2 * (0.14285714f + t2 * 0.11111111f))));
}
// sin and cos of w in 0..pi, via the half angle (series accurate to ~1e-7 there)
void sinCos(float w, float& s, float& c) {
    const float h = 0.5f * w, h2 = h * h;
    const float sh = h * (1.0f - h2 / 6.0f * (1.0f - h2 / 20.0f * (1.0f - h2 / 42.0f * (1.0f - h2 / 72.0f * (1.0f - h2 / 110.0f)))));
    const float ch = 1.0f - h2 / 2.0f * (1.0f - h2 / 12.0f * (1.0f - h2 / 30.0f * (1.0f - h2 / 56.0f * (1.0f - h2 / 90.0f))));
    s = 2.0f * sh * ch;
    c = ch * ch - sh * sh;
}
}  // namespace

// ---- chords ----
namespace {
struct ChordDef {
    const char* name;
    int count;
    int notes[6];
};
constexpr ChordDef kChords[kChordTypes] = {
    { "octaves", 3, { 0, 12, 24 } },         { "fifths", 4, { 0, 7, 12, 19 } },
    { "sus2", 3, { 0, 2, 7 } },              { "sus4", 3, { 0, 5, 7 } },
    { "major", 3, { 0, 4, 7 } },             { "minor", 3, { 0, 3, 7 } },
    { "maj7", 4, { 0, 4, 7, 11 } },          { "min7", 4, { 0, 3, 7, 10 } },
    { "dom7", 4, { 0, 4, 7, 10 } },          { "dim", 4, { 0, 3, 6, 9 } },
    { "aug", 3, { 0, 4, 8 } },               { "add9", 4, { 0, 4, 7, 14 } },
    { "min9", 5, { 0, 3, 7, 10, 14 } },      { "quartal", 4, { 0, 5, 10, 15 } },
    { "cluster", 4, { 0, 1, 2, 3 } },        { "harmonics", 6, { 0, 12, 19, 24, 28, 31 } },
};
constexpr int kHarmonicsChord = kChordTypes - 1;  // snap: to whole multiples of the root
}  // namespace

const char* chordName(int type) {
    return kChords[std::clamp(type, 0, kChordTypes - 1)].name;
}

int chordNotes(int type, const int** semitones) {
    const ChordDef& c = kChords[std::clamp(type, 0, kChordTypes - 1)];
    *semitones = c.notes;
    return c.count;
}

// The spectrum as a whole: chord, shift, formant, contrast, blur. In: mf_ / ma_ (map or freeze);
// out: shF_ (Hz, before Doppler and shimmer) and shA_ (level). All neutral = a plain copy.
void Engine::shapeSpectrum(int live, float fund, float pitchMul) {
    const Settings& s = settings_;
    const float stretchK = 1.0f + 0.15f * s.stretch;
    for (int l = 0; l < live; ++l) {
        const size_t i = size_t(l);
        const float r = std::max(mf_[i], 1e-3f) / fund;
        shF_[i] = s.stretch != 0.0f ? fund * pitchMul * fastExp2(stretchK * fastLog2(r)) : mf_[i] * pitchMul;
        shA_[i] = ma_[i];
    }
    const bool split = s.chord > 0.0f && s.chordMode == ChordMode::Split;
    const bool resample = s.formant != 0.0f || split;  // levels read from the spectrum's envelope
    if (s.chord <= 0.0f && s.shift == 0.0f && !resample && s.contrast == 0.0f && s.blur <= 0.0f) return;

    // the envelope before anything moves: (log2 Hz, level) of the sounding partials, by pitch
    float ex[kLanes], ey[kLanes];
    int ne = 0;
    if (resample)
        for (int l = 0; l < live; ++l) {
            const size_t i = size_t(l);
            if (!(ma_[i] > 1e-6f) || !(shF_[i] > 1.0f)) continue;
            const float x = fastLog2(shF_[i]);
            int k = ne++;
            while (k > 0 && ex[k - 1] > x) {  // insertion sort: lanes are nearly in order already
                ex[k] = ex[k - 1];
                ey[k] = ey[k - 1];
                --k;
            }
            ex[k] = x;
            ey[k] = ma_[i];
        }

    // chord: snap each partial to the nearest chord note, or transpose it to its voice of the chord
    if (s.chord > 0.0f) {
        const int* notes;
        const int count = chordNotes(s.chordType, &notes);
        const float root = fund * pitchMul * std::exp2(float(s.chordRoot) / 12.0f);
        for (int l = 0; l < live; ++l) {
            const size_t i = size_t(l);
            const float f = shF_[i];
            if (!(f > 1.0f)) continue;
            float semis = 0.0f;  // how far to move, in semitones
            if (split) {
                semis = float(notes[l % count]);
            } else if (s.chordType == kHarmonicsChord) {
                const float n = std::max(1.0f, std::round(f / root));
                semis = 12.0f * std::log2(n * root / f);
            } else {
                const float at = 12.0f * fastLog2(f / root);  // semitones above the root
                const float oct = 12.0f * std::floor(at / 12.0f);
                float best = 1e9f;
                for (int k = 0; k < count; ++k)
                    for (int o = -12; o <= 12; o += 12) {
                        const float d = oct + float(o) + float(notes[k] % 12) - at;
                        if (std::fabs(d) < std::fabs(best)) best = d;
                    }
                semis = best;
            }
            shF_[i] = f * std::exp2(s.chord * semis / 12.0f);  // exact: chords must be in tune
        }
    }
    // shift: the same number of Hz added to every partial (following the pitch)
    if (s.shift != 0.0f) {
        const float hz = s.shift * fund * pitchMul;
        for (int l = 0; l < live; ++l) shF_[size_t(l)] = std::max(1.0f, shF_[size_t(l)] + hz);
    }

    double before = 0.0, after = 0.0;
    for (int l = 0; l < live; ++l) before += double(shA_[size_t(l)]) * shA_[size_t(l)];
    // formant (and split chords, so each voice keeps the sound's colour): every partial takes the
    // level the original envelope has at its new pitch, moved by Formant octaves
    if (resample && ne >= 2) {
        for (int l = 0; l < live; ++l) {
            const size_t i = size_t(l);
            if (!(ma_[i] > 1e-6f)) continue;
            const float x = fastLog2(std::max(shF_[i], 1.0f)) - s.formant;
            float y;
            if (x <= ex[0]) y = ey[0];
            else if (x >= ex[ne - 1]) y = ey[ne - 1];
            else {
                int lo = 0, hi = ne - 1;
                while (hi - lo > 1) {
                    const int mid = (lo + hi) / 2;
                    (ex[mid] <= x ? lo : hi) = mid;
                }
                const float u = ex[hi] > ex[lo] ? (x - ex[lo]) / (ex[hi] - ex[lo]) : 0.0f;
                y = ey[lo] + (ey[hi] - ey[lo]) * u;
            }
            shA_[i] = y;
        }
    }
    // contrast: level ^ p, p from 0.35 (flat) to 2.8 (peaks only)
    if (s.contrast != 0.0f) {
        const float p = fastExp2(1.5f * s.contrast);
        for (int l = 0; l < live; ++l) {
            float& a = shA_[size_t(l)];
            a = a > 1e-6f ? fastExp2(p * fastLog2(a)) : 0.0f;
        }
    }
    // blur: each partial takes some of its neighbours' level (lanes run low to high)
    if (s.blur > 0.0f && live > 2) {
        const int passes = 1 + int(s.blur * 3.0f);
        const float w = 0.6f * s.blur;
        float tmp[kLanes];
        for (int p = 0; p < passes; ++p) {
            for (int l = 0; l < live; ++l) {
                const float left = shA_[size_t(std::max(l - 1, 0))], right = shA_[size_t(std::min(l + 1, live - 1))];
                tmp[l] = (1.0f - w) * shA_[size_t(l)] + w * 0.5f * (left + right);
            }
            for (int l = 0; l < live; ++l) shA_[size_t(l)] = tmp[l];
        }
    }
    // loudness as before
    for (int l = 0; l < live; ++l) after += double(shA_[size_t(l)]) * shA_[size_t(l)];
    if (after > 1e-12 && before > 0.0) {
        const float g = float(std::sqrt(before / after));
        for (int l = 0; l < live; ++l) shA_[size_t(l)] *= g;
    }
}

// The output limiter. Each sample needs gain min(1, ceiling / peak of the four outputs); the
// gain used for the sample leaving the delay is the smallest any of the next limAhead_ samples
// needs (sliding minimum), reached by a fast one-pole and left by a slow one. So peaks are turned
// down before they arrive instead of clipped. Drive then saturates under the ceiling, and a hard
// clamp catches the last fraction of a dB the attack may leave.
void Engine::limit(float* o0, float* o1, float* o2, float* o3, int n, float drivePre) {
    float* ch[kOutputs] = { o0, o1, o2, o3 };
    const float ceil = std::pow(10.0f, settings_.ceilingDb / 20.0f);
    const bool drive = drivePre > 1.0f;
    float minGain = 1.0f;
    for (int j = 0; j < n; ++j) {
        float peak = 0.0f;
        for (int k = 0; k < kOutputs; ++k) peak = std::max(peak, std::fabs(ch[k][j]));
        const float req = peak > ceil ? ceil / peak : 1.0f;
        // sliding minimum over the last limAhead_ + 1 requests
        while (limQSize_ > 0 && limReq_[size_t(limQ_[size_t((limQHead_ + limQSize_ - 1) % kLimBuf)] % kLimBuf)] >= req) --limQSize_;
        limQ_[size_t((limQHead_ + limQSize_) % kLimBuf)] = limN_;
        ++limQSize_;
        limReq_[size_t(limN_ % kLimBuf)] = req;
        while (limQ_[size_t(limQHead_)] <= limN_ - limAhead_ - 1) {
            limQHead_ = (limQHead_ + 1) % kLimBuf;
            --limQSize_;
        }
        const float target = limReq_[size_t(limQ_[size_t(limQHead_)] % kLimBuf)];
        limGain_ += (target < limGain_ ? limAtk_ : limRel_) * (target - limGain_);
        minGain = std::min(minGain, limGain_);
        // delay by the look-ahead, apply the gain
        const size_t w = size_t(limN_ % kLimBuf), r = size_t((limN_ - limAhead_ + kLimBuf * 64) % kLimBuf);
        for (int k = 0; k < kOutputs; ++k) {
            limDelay_[size_t(k)][w] = ch[k][j];
            float y = limDelay_[size_t(k)][r] * limGain_;
            if (drive) y = ceil * softClip(y / ceil * drivePre);
            ch[k][j] = std::clamp(y, -ceil, ceil);
        }
        ++limN_;
    }
    limDb_ = std::min(limDb_, 20.0f * std::log10(std::max(minGain, 1e-4f)));
}

void Engine::prepare(float sampleRate) {
    sr_ = sampleRate > 0.0f ? sampleRate : 48000.0f;
    // noise band of each partial: uniform noise through a one-pole low-pass at ~400 Hz, scaled to
    // variance 1/2, as in Loris bandwidth enhancement: a full noise band has the power of the sine
    noiseA_ = 1.0f - std::exp(-kTwoPi * 400.0f / sr_);
    noiseScale_ = 0.70710678f / std::sqrt(noiseA_ / (2.0f - noiseA_) / 3.0f);
    rng_.seed(settings_.seed * 2654435761u + 1u);
    for (int l = 0; l < kLanes; ++l) {
        const size_t i = size_t(l);
        const float ph = kTwoPi * rng_.uniform();  // spread starting phases: no big peak at the start
        oc_[i] = std::cos(ph);
        os_[i] = std::sin(ph);
        rc_[i] = 1.0f;
        rs_[i] = 0.0f;
        noiseState_[i] = 0x9E3779B9u ^ (uint32_t(l + 1) * 0x85EBCA6Bu);
        noiseLp_[i] = 0.0f;
        env_[i] = lpg_[i] = 0.0f;
        head_[i] = 0.0f;
        g_[i].fill(0.0f);
        dg_[i].fill(0.0f);
        active_[i] = false;
        phase_[i] = 0.0f;
        dop_[i] = 1.0f;
        fx_[i] = fy_[i] = 0.0f;
        pulseEnv_[i] = 0.0f;
        pulseUp_[i] = false;
        pc_[i] = 1.0f;
        ps_[i] = 0.0f;
        mc_[i] = 1.0f;
        ms_[i] = 0.0f;
        mrc_[i] = 1.0f;
        mrs_[i] = 0.0f;
        modOn_[i] = false;
        shim_[i] = 0.0f;
    }
    ringC_ = 1.0f;
    ringS_ = ringRc_ = ringRs_ = 0.0f;
    ringRc_ = 1.0f;
    ringOn_ = false;
    frozen_ = false;
    // limiter
    limAhead_ = std::clamp(int(std::lround(0.0015 * sr_)), 8, kLimBuf - 2);
    limAtk_ = 1.0f - std::exp(-4.0f / float(limAhead_));  // ~98 % of the way within the look-ahead
    limRel_ = 1.0f - std::exp(-1.0f / (0.15f * sr_));
    for (auto& d : limDelay_) d.fill(0.0f);
    limReq_.fill(1.0f);
    limQHead_ = limQSize_ = 0;
    limN_ = 0;
    limGain_ = 1.0f;
    noiseSm_ = -1.0f;
    noiseK_ = 1.0f - std::exp(-float(kControlBlock) / (0.03f * sampleRate));  // ~30 ms glide
    limDb_ = 0.0f;
    ctrlLeft_ = 0;
    fieldTime_ = 0.0f;
    cache(settings_, true);
    homes();
    resetSpace();
}

void Engine::set(const Settings& in) {
    Settings s = in;
    s.time = std::clamp(s.time, -4.0f, 4.0f);
    s.position = std::clamp(s.position, 0.0f, 1.0f);
    s.tilt = std::clamp(s.tilt, -12.0f, 12.0f);
    s.oddEven = std::clamp(s.oddEven, -1.0f, 1.0f);
    s.count = std::clamp(s.count, 1, kLanes);
    s.stretch = std::clamp(s.stretch, -1.0f, 1.0f);
    s.slew = std::clamp(s.slew, 0.0f, 1.0f);
    s.skew = std::clamp(s.skew, -1.0f, 1.0f);
    s.noise = std::clamp(s.noise, 0.0f, 2.0f);
    s.attack = std::clamp(s.attack, 0.0005f, 10.0f);
    s.decay = std::clamp(s.decay, 0.005f, 30.0f);
    s.spread = std::clamp(s.spread, -1.0f, 1.0f);
    s.speed = std::clamp(s.speed, -1.0f, 1.0f);
    s.scale = std::clamp(s.scale, 0.0f, 2.0f);
    s.distance = std::clamp(s.distance, 0.0f, 1.0f);
    s.doppler = std::clamp(s.doppler, 0.0f, 1.0f);
    s.air = std::clamp(s.air, 0.0f, 1.0f);
    s.level = std::clamp(s.level, 0.0f, 1.0f);
    s.drive = std::clamp(s.drive, 0.0f, 1.0f);
    s.pulseAmount = std::clamp(s.pulseAmount, 0.0f, 1.0f);
    s.pulseCenter = std::clamp(s.pulseCenter, 0.0f, 1.0f);
    s.pulseWidth = std::clamp(s.pulseWidth, 0.02f, 1.0f);
    s.modRatio = std::clamp(s.modRatio, 0.25f, 8.0f);
    s.modIndex = std::clamp(s.modIndex, 0.0f, 1.0f);
    s.shimmer = std::clamp(s.shimmer, 0.0f, 1.0f);
    s.image = std::clamp(s.image, 0.0f, 1.0f);
    s.ceilingDb = std::clamp(s.ceilingDb, -24.0f, 0.0f);
    s.formant = std::clamp(s.formant, -2.0f, 2.0f);
    s.shift = std::clamp(s.shift, -1.0f, 1.0f);
    s.contrast = std::clamp(s.contrast, -1.0f, 1.0f);
    s.blur = std::clamp(s.blur, 0.0f, 1.0f);
    s.chord = std::clamp(s.chord, 0.0f, 1.0f);
    s.chordType = std::clamp(s.chordType, 0, kChordTypes - 1);
    s.chordRoot = std::clamp(s.chordRoot, -24, 24);
    if (s.chordMode != ChordMode::Split) s.chordMode = ChordMode::Snap;
    s.cutoff = std::clamp(s.cutoff, -2.0f, 8.0f);
    s.slope = std::clamp(s.slope, 6.0f, 48.0f);
    s.resonance = std::clamp(s.resonance, 0.0f, 1.0f);
    if (int(s.filter) < 0 || int(s.filter) >= int(Filter::Count)) s.filter = Filter::Off;
    if (s.mod != Mod::Ring) s.mod = Mod::Fm;
    if (int(s.home) < 0 || int(s.home) >= int(Home::Count)) s.home = Home::Ring;
    if (int(s.field) < 0 || int(s.field) >= int(Field::Count)) s.field = Field::Rotate;
    const bool newHome = int(s.home) != homeShape_ || s.seed != homeSeed_;
    const Settings old = settings_;
    settings_ = s;
    cache(old, false);
    if (newHome) {
        homes();
        resetSpace();
    }
}

// constants that only change with the settings: computed here, not 1500 times a second per lane
void Engine::cache(const Settings& old, bool all) {
    const Settings& s = settings_;
    const float dt = float(kControlBlock) / sr_;
    if (all || s.skew != old.skew)
        for (int l = 0; l < kLanes; ++l) rate_[size_t(l)] = std::exp2(s.skew * (2.0f * laneX(l) - 1.0f));
    if (all || s.decay != old.decay || s.spread != old.spread)
        for (int l = 0; l < kLanes; ++l) {
            const float decay = s.decay * std::pow(4.0f, s.spread * (2.0f * laneX(l) - 1.0f));
            decayMul_[size_t(l)] = std::exp(-dt * 6.9f / decay);  // -60 dB after `decay` seconds
        }
    if (all || s.speed != old.speed) {
        const float a = kTwoPi * s.speed * dt;
        rotC_ = std::cos(a);
        rotS_ = std::sin(a);
        for (int l = 0; l < kLanes; ++l) {  // orbit: high lanes turn faster
            const float al = a * (0.5f + 1.5f * laneX(l));
            orbitC_[size_t(l)] = std::cos(al);
            orbitS_[size_t(l)] = std::sin(al);
        }
    }
    if (all || s.attack != old.attack) attackK_ = 1.0f - std::exp(-dt / (s.attack / 3.0f));
    if (all || s.slew != old.slew) slewK_ = s.slew <= 0.0f ? 1.0f : 1.0f - std::exp(-dt / (0.5f * s.slew * s.slew));
    if (all) {
        dopK_ = 1.0f - std::exp(-dt / 0.05f);
        lpgUp_ = 1.0f - std::exp(-dt / 0.001f);
        lpgDown_ = 1.0f - std::exp(-dt / 0.04f);
    }
}

void Engine::setMap(const Map* map) {
    map_ = (map && map->frames >= 2) ? map : nullptr;
}

void Engine::gate(bool on) {
    if (on && !gate_) gateRise_ = true;
    gate_ = on;
}

float Engine::pulseChance(int lane) const {
    const float d = (laneX(lane) - settings_.pulseCenter) / (0.5f * settings_.pulseWidth);
    return settings_.pulseAmount * std::exp(-0.5f * d * d);
}

int Engine::pulse() {
    if (!settings_.pulses || !map_) return 0;
    const int live = std::min(settings_.count, map_->lanes);
    int fired = 0;
    for (int l = 0; l < live; ++l)
        if (rng_.uniform() < pulseChance(l)) {
            pulseUp_[size_t(l)] = true;
            ++fired;
        }
    return fired;
}

// The partials as they sound now (map values after slew). Their loudness (sqrt of the summed
// squares) is set to 1, as maps are normalised (Map.cpp), but by at most x4 / at least x1/4, so a
// quiet moment comes up to the map's level without a dense one going over it.
void Engine::capture() {
    double e = 0.0;
    for (int l = 0; l < kLanes; ++l) e += double(ma_[size_t(l)]) * ma_[size_t(l)];
    const float loud = float(std::sqrt(e));
    fzEmpty_ = loud <= 1e-5f;
    const float norm = fzEmpty_ ? 1.0f : std::clamp(1.0f / loud, 0.25f, 4.0f);
    for (int l = 0; l < kLanes; ++l) {
        fzF_[size_t(l)] = mf_[size_t(l)];
        fzA_[size_t(l)] = ma_[size_t(l)] * norm;
        fzB_[size_t(l)] = mb_[size_t(l)];
    }
}

void Engine::frozenSpectrum(float* f, float* a, float* b) const {
    for (int l = 0; l < kLanes; ++l) {
        f[l] = fzF_[size_t(l)];
        a[l] = fzEmpty_ ? 0.0f : fzA_[size_t(l)];
        b[l] = fzB_[size_t(l)];
    }
}

void Engine::restoreFrozen(const float* f, const float* a, const float* b) {
    float loud = 0.0f;
    for (int l = 0; l < kLanes; ++l) {
        fzF_[size_t(l)] = f[l];
        fzA_[size_t(l)] = a[l];
        fzB_[size_t(l)] = b[l];
        loud += a[l];
    }
    fzEmpty_ = loud <= 0.0f;
    frozen_ = !fzEmpty_;  // FREEZE stays on only if the setting says so (next control frame)
}

void Engine::homes() {
    homeShape_ = int(settings_.home);
    homeSeed_ = settings_.seed;
    kette::Rng r;
    r.seed(settings_.seed * 7919u + 17u);
    for (int l = 0; l < kLanes; ++l) {
        float x = 0.0f, y = 0.0f;
        switch (settings_.home) {
            case Home::Ring: {  // lowest lane in front, going clockwise
                const float a = kTwoPi * float(l) / float(kLanes);
                x = 0.7f * std::sin(a);
                y = 0.7f * std::cos(a);
                break;
            }
            case Home::Line:  // across the front, low left to high right
                x = -0.9f + 1.8f * laneX(l);
                y = 0.6f;
                break;
            case Home::Grid:  // 8 x 8, low lanes in front
                x = -0.875f + 0.25f * float(l % 8);
                y = 0.875f - 0.25f * float(l / 8);
                break;
            case Home::Cluster: {  // a small cloud in front of the listener
                const float a = kTwoPi * r.uniform(), d = 0.15f * std::sqrt(r.uniform());
                x = d * std::sin(a);
                y = 0.6f + d * std::cos(a);
                break;
            }
            default:  // Random
                x = 2.0f * r.uniform() - 1.0f;
                y = 2.0f * r.uniform() - 1.0f;
                break;
        }
        hx_[size_t(l)] = x;
        hy_[size_t(l)] = y;
    }
}

void Engine::resetSpace() {
    for (int l = 0; l < kLanes; ++l) {
        px_[size_t(l)] = hx_[size_t(l)];
        py_[size_t(l)] = hy_[size_t(l)];
        vx_[size_t(l)] = vy_[size_t(l)] = 0.0f;
        radius_[size_t(l)] = -1.0f;  // no Doppler from the jump
    }
}

// Constant-power panning (VBAP) between the two speakers either side of the partial's direction;
// close to the listener the partial spreads over all speakers. Quad: 0 FL, 1 FR, 2 RL, 3 RR at the
// corners. Stereo: 0 L, 1 R by left/right position, 2 and 3 silent.
void Engine::speakerGains(float x, float y, float* g) const {
    g[0] = g[1] = g[2] = g[3] = 0.0f;
    const float r = std::sqrt(x * x + y * y);
    const float w = std::min(r / 0.4f, 1.0f);  // 0 at the listener: fully spread
    const float ux = r > 1e-6f ? x / r : 0.0f, uy = r > 1e-6f ? y / r : 1.0f;
    if (settings_.quad) {
        int a, b;
        float ga, gb;
        if (uy >= std::fabs(ux)) {  // front: FL, FR
            a = 0, b = 1, ga = uy - ux, gb = uy + ux;
        } else if (ux >= std::fabs(uy)) {  // right: FR, RR
            a = 1, b = 3, ga = ux + uy, gb = ux - uy;
        } else if (-uy >= std::fabs(ux)) {  // rear: RL, RR
            a = 2, b = 3, ga = -uy - ux, gb = -uy + ux;
        } else {  // left: FL, RL
            a = 0, b = 2, ga = uy - ux, gb = -ux - uy;
        }
        const float n = 1.0f / std::sqrt(ga * ga + gb * gb);
        const float spread = (1.0f - w) * 0.5f;
        for (int k = 0; k < 4; ++k) g[k] = spread;
        g[a] += w * ga * n;
        g[b] += w * gb * n;
    } else {
        const float u = 0.5f * (ux + 1.0f);
        g[0] = w * std::sqrt(1.0f - u) + (1.0f - w) * 0.70710678f;
        g[1] = w * std::sqrt(u) + (1.0f - w) * 0.70710678f;
    }
}

void Engine::control() {
    const Settings& s = settings_;
    // Noise feels even across its range: the noise band's level follows the knob (its power the
    // knob squared), and changes glide so turning it gives no steps
    const float noiseTarget = s.noise * s.noise;
    noiseSm_ = noiseSm_ < 0.0f ? noiseTarget : noiseSm_ + noiseK_ * (noiseTarget - noiseSm_);
    const float dt = float(kControlBlock) / sr_;
    const float nyquist = 0.45f * sr_;

    // freeze: capture on the rising edge; while frozen a new gate does not restart the playheads
    if (s.hold && (!frozen_ || fzEmpty_)) capture();
    frozen_ = s.hold;
    if (gateRise_) {
        if (!frozen_) head_.fill(0.0f);
        gateRise_ = false;
    }

    // --- space: move the partials (before reading them out) ---
    if (!s.freeze) {
        // double gyre: two counter-rotating cells left and right whose border sways, so
        // partials get handed between them (the room's x -1..1 -> 0..2, y -1..1 -> 0..1)
        const float gyreEps = 0.25f * std::sin(kTwoPi * 0.1f * fieldTime_ * (0.2f + 2.0f * std::fabs(s.speed)));
        const float gyreA = 0.25f * s.speed;
        for (int l = 0; l < kLanes; ++l) {
            const size_t i = size_t(l);
            float& x = px_[i];
            float& y = py_[i];
            switch (s.field) {
                case Field::Rotate: {  // clockwise for speed > 0
                    const float nx = x * rotC_ + y * rotS_, ny = -x * rotS_ + y * rotC_;
                    x = nx;
                    y = ny;
                    break;
                }
                case Field::Orbit: {  // each lane turns at its own speed: high lanes faster
                    const float nx = x * orbitC_[i] + y * orbitS_[i], ny = -x * orbitS_[i] + y * orbitC_[i];
                    x = nx;
                    y = ny;
                    break;
                }
                case Field::Drift: {  // random walk on a spring to home; speed sets how restless
                    // the random force is smoothed (~0.3 s), so the motion and its Doppler glide
                    const float amt = std::fabs(s.speed) * 2.0f, kf = dt / 0.3f;
                    fx_[i] += kf * ((rng_.uniform() - 0.5f) * 4.0f - fx_[i]);
                    fy_[i] += kf * ((rng_.uniform() - 0.5f) * 4.0f - fy_[i]);
                    vx_[i] = 0.995f * (vx_[i] + (fx_[i] * amt + (hx_[i] - x)) * dt);
                    vy_[i] = 0.995f * (vy_[i] + (fy_[i] * amt + (hy_[i] - y)) * dt);
                    x += vx_[i] * dt;
                    y += vy_[i] * dt;
                    break;
                }
                case Field::Wave: {  // lanes swing front/back around home, the wave travels up the lanes
                    phase_[i] = fieldTime_ * kTwoPi * s.speed + 0.35f * float(l);
                    x = hx_[i];
                    y = hy_[i] + 0.35f * std::sin(phase_[i]);
                    break;
                }
                default: {  // Gyre
                    const float X = x + 1.0f, Y = 0.5f * (y + 1.0f);
                    const float a = gyreEps, b = 1.0f - 2.0f * gyreEps;
                    const float f = a * X * X + b * X, df = 2.0f * a * X + b;
                    const float u = -kPi * gyreA * std::sin(kPi * f) * std::cos(kPi * Y);
                    const float v = kPi * gyreA * std::cos(kPi * f) * std::sin(kPi * Y) * df;
                    x += u * dt * 4.0f;
                    y += 2.0f * v * dt * 4.0f;
                    break;
                }
            }
            const float r2 = x * x + y * y;
            if (r2 > kMaxRadius * kMaxRadius) {
                const float k = kMaxRadius / std::sqrt(r2);
                x *= k;
                y *= k;
            }
        }
        fieldTime_ += dt;
    }

    // --- per lane: map, shaping, envelope, space -> oscillator settings and speaker gains ---
    const float dur = map_ ? map_->duration() : 0.0f;
    const float offset = s.position * dur;
    const bool wrap = s.loop == Loop::On || (s.loop == Loop::Gate && gate_);
    const float pitchMul = std::exp2((s.pitch + 0.01f * s.fine + voct_) / 12.0f);
    const float fund = map_ ? map_->fundamental : 110.0f;
    const float log2Fund200 = std::log2(fund / 200.0f);
    const float ct = std::cos(s.theta), st = std::sin(s.theta);
    // speed of sound in room units per second (1 unit ~ 2 m): real at 0, a slow-motion world at 1
    const float invC = (1.0f + 15.0f * s.doppler) / 170.0f / dt;
    const float tiltK = s.tilt * 0.16609640f;  // dB/oct -> log2 gain per octave (log2(10) / 20)
    const float airK = s.air * 1.442695f / 4000.0f;
    const float distK = 3.0f * s.distance;
    const int live = map_ ? std::min(s.count, map_->lanes) : 0;
    const float step = s.hold ? 0.0f : dt * s.time;
    const float order = s.slope / 6.0f;  // filter: 6 dB/oct per order
    const float logCut = std::log2(std::max(fund * pitchMul, 1.0f)) + s.cutoff + cutoffCv_;
    const float shimK = dt / 0.25f;                                   // shimmer: ~0.25 s smoothing
    const float shimNorm = 1.0f / std::sqrt(shimK / (2.0f - shimK) / 3.0f);  // -> about unit RMS
    float envSum = 0.0f, fSum = 0.0f, loSum = 0.0f;

    // pass 1: playheads, and the map (or the freeze) read for every sounding lane
    for (int l = 0; l < kLanes; ++l) {
        const size_t i = size_t(l);
        float head = head_[i] + step * rate_[i];
        float t = head + offset;
        bool inside = dur > 0.0f;
        if (dur > 0.0f) {
            if (wrap) {
                t = std::fmod(t, dur);
                if (t < 0.0f) t += dur;
                if (std::fabs(head) > 4.0f * dur) head = std::fmod(head, dur);
            } else {
                inside = t >= 0.0f && t <= dur;
                head = std::clamp(head, -dur - 1.0f, dur + 1.0f);
            }
        }
        head_[i] = head;
        if (l >= live) continue;
        if (frozen_ && !fzEmpty_) {  // the captured partials are the sound
            mf_[i] = fzF_[i];
            ma_[i] = fzA_[i];
            mb_[i] = fzB_[i];
        } else {
            // map values at t (linear between frames), slewed
            const float fpos = std::clamp(t, 0.0f, dur) * kMapFrameRate;
            const int f0 = std::min(int(fpos), map_->frames - 2);
            const float u = fpos - float(f0);
            const float f = map_->f(f0, l) + (map_->f(f0 + 1, l) - map_->f(f0, l)) * u;
            float a = 0.0f, b = 0.0f;
            if (inside) {
                a = map_->a(f0, l) + (map_->a(f0 + 1, l) - map_->a(f0, l)) * u;
                b = map_->b(f0, l) + (map_->b(f0 + 1, l) - map_->b(f0, l)) * u;
            }
            if (mf_[i] <= 0.0f) mf_[i] = f;  // first frame: no glide up from 0 Hz
            mf_[i] += slewK_ * (f - mf_[i]);
            ma_[i] += slewK_ * (a - ma_[i]);
            mb_[i] += slewK_ * (b - mb_[i]);
        }
    }
    // pass 2: the spectrum as a whole (SHAPE and CHORD pages)
    shapeSpectrum(live, fund, pitchMul);

    // pass 3: per lane: gates, filter, space -> oscillator settings and speaker gains
    for (int l = 0; l < kLanes; ++l) {
        const size_t i = size_t(l);

        // envelope (ASR on the gate)
        env_[i] = gate_ ? env_[i] + attackK_ * (1.0f - env_[i]) : env_[i] * decayMul_[i];
        // pulse envelope (AD: the gate's attack, then its decay); the louder of the two excites
        if (pulseUp_[i]) {
            pulseEnv_[i] += attackK_ * (1.05f - pulseEnv_[i]);
            if (pulseEnv_[i] >= 1.0f) {
                pulseEnv_[i] = 1.0f;
                pulseUp_[i] = false;
            }
        } else {
            pulseEnv_[i] *= decayMul_[i];
        }
        const float exc = std::max(env_[i], pulseEnv_[i]);

        // speaker position (theta, scale) and its distance; tracked for silent lanes too, so a
        // lane that comes in gets no Doppler jump
        const float ox = (px_[i] * ct + py_[i] * st) * s.scale;
        const float oy = (-px_[i] * st + py_[i] * ct) * s.scale;
        const float dist = std::sqrt(ox * ox + oy * oy);
        const float dop = radius_[i] >= 0.0f ? std::clamp(1.0f / (1.0f + (dist - radius_[i]) * invC), 0.5f, 2.0f) : 1.0f;
        radius_[i] = dist;
        dop_[i] += dopK_ * (dop - dop_[i]);  // glide: no steps at control rate

        float amp = 0.0f, playFreq = 0.0f, bw = 0.0f;
        if (l < live) {
            const float r = std::max(mf_[i], 1e-3f) / fund;  // partial / fundamental
            const float log2r = fastLog2(r);

            // LPG: vactrol (quick to open, slow tail); high partials close first
            float gateGain = exc;
            if (s.lpg) {
                lpg_[i] += (exc > lpg_[i] ? lpgUp_ : lpgDown_) * (exc - lpg_[i]);
                const float hi = std::clamp((log2r + log2Fund200) / 7.0f, 0.0f, 1.0f);
                gateGain = lpg_[i] > 1e-9f ? fastExp2((1.0f + 2.0f * hi) * fastLog2(lpg_[i])) : 0.0f;
            }

            // spectral shaping: tilt, odd/even
            float shape = s.tilt != 0.0f ? fastExp2(tiltK * log2r) : 1.0f;
            const int n = int(r + 0.5f);
            if (n >= 1 && std::fabs(r - float(n)) < 0.2f) {
                const bool even = (n & 1) == 0;
                if (s.oddEven > 0.0f && even) shape *= 1.0f - s.oddEven;
                if (s.oddEven < 0.0f && !even && n > 1) shape *= 1.0f + s.oddEven;
            }

            // frequency: pitch, stretch, Doppler
            const float freq = shF_[i];  // pitch, stretch, chord, shift (shapeSpectrum)
            float shimMul = 1.0f;
            if (s.shimmer > 0.0f) {  // slow random detune: smoothed noise, about +-1, up to 25 cents
                shim_[i] += shimK * ((rng_.uniform() * 2.0f - 1.0f) * shimNorm - shim_[i]);
                shimMul = fastExp2(s.shimmer * 25.0f / 1200.0f * std::clamp(shim_[i], -2.0f, 2.0f));
            }
            playFreq = freq * dop_[i] * shimMul;

            // spectral filter: octaves of this partial above the cutoff -> gain
            float filterGain = 1.0f;
            if (s.filter != Filter::Off && playFreq > 0.0f) {
                const float o = fastLog2(playFreq) - logCut;
                if (s.filter == Filter::Lowpass) filterGain = 1.0f / std::sqrt(1.0f + fastExp2(std::min(2.0f * order * o, 60.0f)));
                else if (s.filter == Filter::Highpass) filterGain = 1.0f / std::sqrt(1.0f + fastExp2(std::min(-2.0f * order * o, 60.0f)));
                else filterGain = fastExp2(-order * std::fabs(o));  // bandpass: falls Slope dB/oct each side
                if (s.resonance > 0.0f) filterGain *= 1.0f + 3.0f * s.resonance * fastExp2(-23.08f * o * o);  // ~1/4 oct wide, up to x4
            }

            const float distGain = 1.0f / (1.0f + distK * dist * dist);
            const float airGain = s.air > 0.0f ? fastExp2(-airK * dist * playFreq) : 1.0f;
            // stereo has no speakers behind: partials there get quieter and darker, so turning
            // around you still reads as movement
            float rearGain = 1.0f;
            if (!s.quad && dist > 1e-4f) {
                const float rear = std::clamp(-oy / dist, 0.0f, 1.0f) * std::min(dist / 0.4f, 1.0f);
                if (rear > 0.0f) rearGain = (1.0f - 0.35f * rear) * fastExp2(-rear * playFreq / 3000.0f);
            }
            amp = shA_[i] * shape * gateGain * distGain * airGain * filterGain * rearGain;
            if (playFreq < 10.0f || playFreq > nyquist || !(amp > 1e-6f)) amp = 0.0f;
            bw = std::clamp(mb_[i] * noiseSm_, 0.0f, 1.0f);
        } else {
            lpg_[i] = 0.0f;
            pulseEnv_[i] = 0.0f;
            pulseUp_[i] = false;
        }

        // oscillator: rotation per sample, renormalised once per frame
        modOn_[i] = false;
        if (amp > 0.0f) {
            sinCos(kTwoPi * playFreq / sr_, rs_[i], rc_[i]);
            const float k = 1.5f - 0.5f * (oc_[i] * oc_[i] + os_[i] * os_[i]);
            oc_[i] *= k;
            os_[i] *= k;
            sine_[i] = std::sqrt(1.0f - bw);
            nz_[i] = std::sqrt(2.0f * bw) * noiseScale_;
            // modulator at ratio x the partial, if it stays below Nyquist
            const float modFreq = playFreq * s.modRatio;
            if (s.mod == Mod::Fm && l < kFmLanes && s.modIndex > 0.0f && modFreq < nyquist) {
                modOn_[i] = true;
                sinCos(kTwoPi * modFreq / sr_, mrs_[i], mrc_[i]);
                const float km = 1.5f - 0.5f * (mc_[i] * mc_[i] + ms_[i] * ms_[i]);
                mc_[i] *= km;
                ms_[i] *= km;
            }
        }

        // speaker gains ramp to their targets over the next control frame
        float g[kOutputs] = {0.0f, 0.0f, 0.0f, 0.0f};
        if (amp > 0.0f) {
            speakerGains(ox, oy, g);
            // timing cue: the right side hears the partial up to 0.35 ms early, the left up to
            // 0.35 ms late (0.7 ms apart at Image 1), as a phase offset of half of it each way
            const float side = dist > 1e-4f ? (ox / dist) * std::min(dist / 0.4f, 1.0f) : 0.0f;
            float half = kPi * playFreq * s.image * 0.0007f * side;  // = 2 pi f dt / 2
            half = half - kTwoPi * std::floor(half * (1.0f / kTwoPi) + 0.5f);  // -pi .. pi (std::remainder is slow on the SSP)
            float hs, hc;
            sinCos(std::fabs(half), hs, hc);
            pc_[i] = hc;
            ps_[i] = half < 0.0f ? -hs : hs;
        }
        bool on = false;
        for (int k = 0; k < kOutputs; ++k) {
            const float target = amp * g[k];
            dg_[i][size_t(k)] = (target - g_[i][size_t(k)]) / float(kControlBlock);
            on = on || target > 1e-7f || g_[i][size_t(k)] > 1e-7f;
        }
        active_[i] = on;

        view_[i] = {ox, oy, amp, playFreq, bw, pulseEnv_[i]};
        envSum += amp;
        fSum += amp * playFreq;
        if (l < kLanes / 2) loSum += amp;
    }
    envOut_ = envSum;
    loOut_ = loSum;
    hiOut_ = envSum - loSum;
    centroid_ = envSum > 1e-6f ? fSum / envSum : 0.0f;

    // ring modulator: one sine at ratio x the played fundamental, multiplied into the whole sound
    const float ringFreq = fund * pitchMul * s.modRatio;
    ringOn_ = s.mod == Mod::Ring && s.modIndex > 0.0f && ringFreq < nyquist;
    if (ringOn_) {
        sinCos(kTwoPi * ringFreq / sr_, ringRs_, ringRc_);
        const float k = 1.5f - 0.5f * (ringC_ * ringC_ + ringS_ * ringS_);
        ringC_ *= k;
        ringS_ *= k;
    }
}

#if SPORE_NEON
// Four samples of one lane at a time (the SSP's Cortex-A17 and Apple's chips): the oscillator is
// rotated by 1, 2, 3 and 4 steps from the last sample, so the four outputs come in one vector.
struct Rot4 {
    float32x4_t c, s;  // cos / sin of 1..4 steps
    Rot4(float rc, float rs) {
        const float c2 = rc * rc - rs * rs, s2 = 2.0f * rc * rs;
        const float c3 = c2 * rc - s2 * rs, s3 = c2 * rs + s2 * rc;
        const float c4 = c2 * c2 - s2 * s2, s4 = 2.0f * c2 * s2;
        const float cv[4] = { rc, c2, c3, c4 }, sv[4] = { rs, s2, s3, s4 };
        c = vld1q_f32(cv);
        s = vld1q_f32(sv);
    }
};
// the next four (cos, sin) after (vc, vs) (all lanes the last sample); returns them in C, S
inline void step4(const Rot4& r, float32x4_t vc, float32x4_t vs, float32x4_t& C, float32x4_t& S) {
    C = vmlsq_f32(vmulq_f32(vc, r.c), vs, r.s);
    S = vmlaq_f32(vmulq_f32(vc, r.s), vs, r.c);
}
inline float32x4_t lastAll(float32x4_t v) { return vdupq_lane_f32(vget_high_f32(v), 1); }
inline float32x4_t ramp4(float g, float d) {
    const float v[4] = { g, g + d, g + 2.0f * d, g + 3.0f * d };
    return vld1q_f32(v);
}
inline void mix4(float* o, float32x4_t x, float32x4_t& g, float32x4_t d) {
    vst1q_f32(o, vmlaq_f32(vld1q_f32(o), x, g));
    g = vaddq_f32(g, d);
}
#endif

void Engine::render(float* const* out, int n) {
    // without the limiter: level and drive into the soft clipper, as it always was. With it: level,
    // then the limiter (which also applies Drive's saturation under the ceiling)
    const float pre = settings_.limiter ? settings_.level : settings_.level * (1.0f + 4.0f * settings_.drive);
    limDb_ = 0.0f;
    int done = 0;
    while (done < n) {
        if (ctrlLeft_ == 0) {
            control();
            ctrlLeft_ = kControlBlock;
        }
        const int m = std::min(ctrlLeft_, n - done);
        float* o0 = out[0] + done;
        float* o1 = out[1] + done;
        float* o2 = out[2] + done;
        float* o3 = out[3] + done;
        std::fill(o0, o0 + m, 0.0f);
        std::fill(o1, o1 + m, 0.0f);
        std::fill(o2, o2 + m, 0.0f);
        std::fill(o3, o3 + m, 0.0f);
        for (int l = 0; l < kLanes; ++l) {
            const size_t i = size_t(l);
            auto& g = g_[i];
            const auto& dg = dg_[i];
            if (!active_[i]) continue;  // silent now and at the end of the frame
            float c = oc_[i], sn = os_[i], lp = noiseLp_[i];
            uint32_t ns = noiseState_[i];
            const float cr = rc_[i], sr = rs_[i], sine = sine_[i], nz = nz_[i], a = noiseA_;
            const float pc = pc_[i], ps = ps_[i];
            float g0 = g[0], g1 = g[1], g2 = g[2], g3 = g[3];
            const float d0 = dg[0], d1 = dg[1], d2 = dg[2], d3 = dg[3];
            int j = 0;
#if SPORE_NEON
            const int m4 = m & ~3;
            const Rot4 rot(cr, sr);
            float32x4_t vc = vdupq_n_f32(c), vs = vdupq_n_f32(sn);
            float32x4_t G0 = ramp4(g0, d0), G1 = ramp4(g1, d1), G2 = ramp4(g2, d2), G3 = ramp4(g3, d3);
            const float32x4_t D0 = vdupq_n_f32(4.0f * d0), D1 = vdupq_n_f32(4.0f * d1), D2 = vdupq_n_f32(4.0f * d2),
                              D3 = vdupq_n_f32(4.0f * d3);
            // L / R: the lane's left (late) and right (early) signals for four samples, into the outputs
            auto out4 = [&](float32x4_t L, float32x4_t R) {
                mix4(o0 + j, L, G0, D0);
                mix4(o1 + j, R, G1, D1);
                mix4(o2 + j, L, G2, D2);
                mix4(o3 + j, R, G3, D3);
            };
            auto back = [&] {  // the vector state back into the scalars, for the last samples
                c = vgetq_lane_f32(vc, 3);
                sn = vgetq_lane_f32(vs, 3);
                g0 = vgetq_lane_f32(G0, 0);
                g1 = vgetq_lane_f32(G1, 0);
                g2 = vgetq_lane_f32(G2, 0);
                g3 = vgetq_lane_f32(G3, 0);
            };
#endif
            if (modOn_[i]) {  // with the modulator (and the noise band)
                float mc = mc_[i], ms = ms_[i];
                const float mcr = mrc_[i], msr = mrs_[i];
                const float index = 3.0f * settings_.modIndex;
#if SPORE_NEON
                {
                    const Rot4 mrot(mcr, msr);
                    float32x4_t vmc = vdupq_n_f32(mc), vms = vdupq_n_f32(ms);
                    const float32x4_t one = vdupq_n_f32(1.0f);
                    for (; j < m4; j += 4) {
                        float ev[4];
                        for (int k = 0; k < 4; ++k) {
                            ns ^= ns << 13;
                            ns ^= ns >> 17;
                            ns ^= ns << 5;
                            lp += a * (float(int32_t(ns)) * 4.6566129e-10f - lp);
                            ev[k] = sine + nz * lp;
                        }
                        float32x4_t C, S, MC, MS;
                        step4(rot, vc, vs, C, S);
                        step4(mrot, vmc, vms, MC, MS);
                        vc = lastAll(C), vs = lastAll(S), vmc = lastAll(MC), vms = lastAll(MS);
                        const float32x4_t x = vmulq_n_f32(MS, index), x2 = vmulq_f32(x, x);
                        float32x4_t t = vmlsq_n_f32(one, x2, 1.0f / 110.0f);  // the series as in the scalar loop
                        t = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 72.0f), t);
                        t = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 42.0f), t);
                        t = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 20.0f), t);
                        t = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 6.0f), t);
                        const float32x4_t sx = vmulq_f32(x, t);
                        float32x4_t u = vmlsq_n_f32(one, x2, 1.0f / 90.0f);
                        u = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 56.0f), u);
                        u = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 30.0f), u);
                        u = vmlsq_f32(one, vmulq_n_f32(x2, 1.0f / 12.0f), u);
                        const float32x4_t cx = vmlsq_f32(one, vmulq_n_f32(x2, 0.5f), u);
                        const float32x4_t car = vmlaq_f32(vmulq_f32(S, cx), C, sx), carC = vmlsq_f32(vmulq_f32(C, cx), S, sx);
                        const float32x4_t E = vld1q_f32(ev), cp = vmulq_n_f32(car, pc);
                        out4(vmulq_f32(vmlsq_n_f32(cp, carC, ps), E), vmulq_f32(vmlaq_n_f32(cp, carC, ps), E));
                    }
                    mc = vgetq_lane_f32(vmc, 3);
                    ms = vgetq_lane_f32(vms, 3);
                    back();
                }
#endif
                for (; j < m; ++j) {
                    const float nc = c * cr - sn * sr;
                    sn = c * sr + sn * cr;
                    c = nc;
                    const float nmc = mc * mcr - ms * msr;
                    ms = mc * msr + ms * mcr;
                    mc = nmc;
                    // phase modulation: sin(carrier + index * modulator)
                    const float x = index * ms, x2 = x * x;
                    const float sx = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f * (1.0f - x2 / 110.0f)))));  // |x| <= 3
                    const float cx = 1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f * (1.0f - x2 / 90.0f))));
                    const float car = sn * cx + c * sx, carC = c * cx - sn * sx;  // sin / cos of (carrier + x)
                    ns ^= ns << 13;
                    ns ^= ns >> 17;
                    ns ^= ns << 5;
                    const float white = float(int32_t(ns)) * 4.6566129e-10f;
                    lp += a * (white - lp);
                    const float env = sine + nz * lp;
                    const float sl = (car * pc - carC * ps) * env, sr2 = (car * pc + carC * ps) * env;
                    o0[j] += sl * g0;
                    o1[j] += sr2 * g1;
                    o2[j] += sl * g2;
                    o3[j] += sr2 * g3;
                    g0 += d0;
                    g1 += d1;
                    g2 += d2;
                    g3 += d3;
                }
                mc_[i] = mc;
                ms_[i] = ms;
            } else if (nz == 0.0f) {  // pure sines: no noise to run
#if SPORE_NEON
                for (; j < m4; j += 4) {
                    float32x4_t C, S;
                    step4(rot, vc, vs, C, S);
                    vc = lastAll(C), vs = lastAll(S);
                    const float32x4_t sp = vmulq_n_f32(S, pc);
                    out4(vmulq_n_f32(vmlsq_n_f32(sp, C, ps), sine), vmulq_n_f32(vmlaq_n_f32(sp, C, ps), sine));
                }
                back();
#endif
                for (; j < m; ++j) {
                    const float nc = c * cr - sn * sr;
                    sn = c * sr + sn * cr;
                    c = nc;
                    const float sl = (sn * pc - c * ps) * sine, sr2 = (sn * pc + c * ps) * sine;  // left late, right early
                    o0[j] += sl * g0;
                    o1[j] += sr2 * g1;
                    o2[j] += sl * g2;
                    o3[j] += sr2 * g3;
                    g0 += d0;
                    g1 += d1;
                    g2 += d2;
                    g3 += d3;
                }
            } else {
#if SPORE_NEON
                for (; j < m4; j += 4) {
                    float ev[4];
                    for (int k = 0; k < 4; ++k) {
                        ns ^= ns << 13;
                        ns ^= ns >> 17;
                        ns ^= ns << 5;
                        lp += a * (float(int32_t(ns)) * 4.6566129e-10f - lp);
                        ev[k] = sine + nz * lp;
                    }
                    float32x4_t C, S;
                    step4(rot, vc, vs, C, S);
                    vc = lastAll(C), vs = lastAll(S);
                    const float32x4_t E = vld1q_f32(ev), sp = vmulq_n_f32(S, pc);
                    out4(vmulq_f32(vmlsq_n_f32(sp, C, ps), E), vmulq_f32(vmlaq_n_f32(sp, C, ps), E));
                }
                back();
#endif
                for (; j < m; ++j) {
                    const float nc = c * cr - sn * sr;
                    sn = c * sr + sn * cr;
                    c = nc;
                    ns ^= ns << 13;
                    ns ^= ns >> 17;
                    ns ^= ns << 5;
                    const float white = float(int32_t(ns)) * 4.6566129e-10f;
                    lp += a * (white - lp);
                    const float env = sine + nz * lp;
                    const float sl = (sn * pc - c * ps) * env, sr2 = (sn * pc + c * ps) * env;
                    o0[j] += sl * g0;
                    o1[j] += sr2 * g1;
                    o2[j] += sl * g2;
                    o3[j] += sr2 * g3;
                    g0 += d0;
                    g1 += d1;
                    g2 += d2;
                    g3 += d3;
                }
            }
            oc_[i] = c;
            os_[i] = sn;
            noiseLp_[i] = lp;
            noiseState_[i] = ns;
            g = {g0, g1, g2, g3};
        }
        // lanes that went silent were skipped: their ramps ended at 0 (target 0, see control())
        if (ringOn_) {  // dry -> ring-modulated by Index
            const float mix = settings_.modIndex, dry = 1.0f - mix;
            float c = ringC_, sn = ringS_;
            for (int j = 0; j < m; ++j) {
                const float nc = c * ringRc_ - sn * ringRs_;
                sn = c * ringRs_ + sn * ringRc_;
                c = nc;
                const float k = dry + mix * sn;
                o0[j] *= k;
                o1[j] *= k;
                o2[j] *= k;
                o3[j] *= k;
            }
            ringC_ = c;
            ringS_ = sn;
        }
        for (int j = 0; j < m; ++j) {
            o0[j] = settings_.limiter ? o0[j] * pre : softClip(o0[j] * pre);
            o1[j] = settings_.limiter ? o1[j] * pre : softClip(o1[j] * pre);
            o2[j] = settings_.limiter ? o2[j] * pre : softClip(o2[j] * pre);
            o3[j] = settings_.limiter ? o3[j] * pre : softClip(o3[j] * pre);
        }
        if (settings_.limiter) limit(o0, o1, o2, o3, m, 1.0f + 4.0f * settings_.drive);
        ctrlLeft_ -= m;
        done += m;
    }
}

}  // namespace spore
