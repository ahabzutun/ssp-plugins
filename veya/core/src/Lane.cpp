#include "veya/Lane.h"

#include "veya/FastMath.h"
#include "veya/FastMath4.h"

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#ifdef VEYA_PROFILE
#include <time.h>
namespace veya {
double gProf[8];  // window+FFT, per-bin, peak search, peak loop, shaping+view, inverse+OLA, notes, frames
}
static double profNow() {
    timespec ts{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
}
#define PROF_MARK(i)                       \
    do {                                   \
        const double t_ = profNow();       \
        veya::gProf[i] += t_ - profT_;     \
        profT_ = t_;                       \
    } while (0)
#define PROF_START double profT_ = profNow()
#else
#define PROF_MARK(i) \
    do {             \
    } while (0)
#define PROF_START \
    do {           \
    } while (0)
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace veya {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kTwoPi = 2.0f * kPi;
constexpr int kMaxF = 256;
constexpr int kDryLen = 512;  // >= 2 * kMaxF
constexpr float kSilence = 1e-12f;   // a frame this quiet (power) is skipped
constexpr float kAdvKeep = 0.6f;     // phase-advance average for frequency: share kept per frame (~2 frames)
constexpr float kCohKeep = 0.93f;    // ... for the tonal test (~14 frames, ~25 ms)
// Below about 3 bins (70 Hz at 48 kHz) a 2048 frame can't tell a tone's frequency reliably (its
// mirror image below 0 Hz is too close): attraction fades out between these bins, so the sub stays.
constexpr float kLowFull = 3.5f, kLowNone = 2.75f;
constexpr float kTopHz = 8000.0f;  // attraction works up to here (pitched drum content sits below); above, the spectrum passes unchanged

inline float wrapPi(float a) {
    return a - kTwoPi * float(fast::roundInt(a * (1.0f / kTwoPi)));
}

// Y[b + shift] += X[b] g gains[b] (cr + i ci), bins from .. to - 1 (complex, interleaved); gains may be
// null (= 1). How a region, or the band above kTopHz, lands where the warp and attraction send it.
inline void addTurned(float* Y, const float* X, const float* gains, float g, float cr, float ci, int from, int to,
                      int shift) {
    int b = from;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const float32x4_t gv = vdupq_n_f32(g);
    for (; b + 4 <= to; b += 4) {
        const float32x4x2_t x = vld2q_f32(X + 2 * b);
        const float32x4_t gb = gains ? vmulq_f32(gv, vld1q_f32(gains + b)) : gv;
        const float32x4_t ar = vmulq_f32(x.val[0], gb), ai = vmulq_f32(x.val[1], gb);
        float32x4x2_t y = vld2q_f32(Y + 2 * (b + shift));
        y.val[0] = vmlsq_n_f32(vmlaq_n_f32(y.val[0], ar, cr), ai, ci);
        y.val[1] = vmlaq_n_f32(vmlaq_n_f32(y.val[1], ar, ci), ai, cr);
        vst2q_f32(Y + 2 * (b + shift), y);
    }
#endif
    for (; b < to; ++b) {
        const float gb = gains ? g * gains[b] : g;
        const float ar = X[2 * b] * gb, ai = X[2 * b + 1] * gb;
        const int d = b + shift;
        Y[2 * d] += ar * cr - ai * ci;
        Y[2 * d + 1] += ar * ci + ai * cr;
    }
}

}  // namespace

int futureSamples(Speed s) {
    switch (s) {
        case kTight: return 128;
        case kWide: return 256;
        default: return 160;
    }
}

Lane::Lane() = default;

Lane::~Lane() {
    for (float* p : { waTab_[0], waTab_[1], waTab_[2], wsTab_[0], wsTab_[1], wsTab_[2], zeros_, hist_, buf_, X_, Y_, pw_, adv_, advL_, advC_, magC_, acc_, outq_, dry_, gHist_, inGain_, hold_, env_, octs_, ends_, pq_ })
        sora::Fft::freeFloats(p);
    delete[] bestOf_;
    for (int r = 0; r < kMaxLag; ++r) {
        sora::Fft::freeFloats(ring_[r]);
        sora::Fft::freeFloats(magRing_[r]);
    }
    delete[] cur_;
    delete[] bandOf_;
    delete[] prev_;
    delete[] bounds_;

}

void Lane::prepare(float sampleRate, Speed speed) {
    sr_ = sampleRate;
    fft_.init(kN);
    auto alloc = [](float*& p, int n) {
        if (!p) p = sora::Fft::allocFloats(n);
    };
    for (int sp = 0; sp < 3; ++sp) {
        alloc(waTab_[sp], kN);
        alloc(wsTab_[sp], 2 * kMaxF);
    }
    alloc(zeros_, kN);
    alloc(hist_, 2 * kN);
    alloc(buf_, kN);
    alloc(X_, kN);
    alloc(Y_, kN);
    alloc(pw_, kBins + 1);
    alloc(adv_, kN);
    alloc(advL_, kN);
    alloc(advC_, kN);
    alloc(magC_, kBins + 1);
    for (int r = 0; r < kMaxLag; ++r) {
        alloc(ring_[r], kN);
        alloc(magRing_[r], kBins + 1);
    }
    alloc(acc_, 2 * kMaxF);
    alloc(outq_, kMaxF);
    alloc(dry_, kDryLen);
    alloc(gHist_, kDryLen);
    alloc(inGain_, kBins + 1);
    alloc(hold_, kN);
    alloc(env_, kBins + 1);
    alloc(octs_, kBins + 4);
    alloc(ends_, kBins + 4);
    for (int k = 0; k < kBins + 4; ++k) {
        const float f = std::max(20.0f, float(k) * sampleRate / float(kN));
        octs_[k] = std::log2(f / 1000.0f);
        ends_[k] = std::min(1.0f, std::fabs(octs_[k]) / 4.0f);
    }
    delete[] bandOf_;
    bandOf_ = new uint8_t[kBins + 1];
    for (int k = 0; k <= kBins; ++k) {
        const float f = float(k) * sampleRate / float(kN);
        const float u = f > 0.0f ? std::log2(f / 20.0f) / 9.965784f : -1.0f;
        bandOf_[k] = u < 0.0f || u >= 1.0f ? 255 : uint8_t(u * float(kViewBands));
    }
    if (!cur_) cur_ = new Peak[kMaxPeaks];
    if (!prev_) prev_ = new Peak[kMaxPeaks];
    if (!bounds_) bounds_ = new int[kMaxPeaks + 1];
    if (!bestOf_) bestOf_ = new int[kMaxPeaks];
    alloc(pq_, kPQSlots * kPQ);

    for (int sp = 0; sp < 3; ++sp) makeWindows(Speed(sp));
    setSpeed(speed);
}

void Lane::setEconomy(int overlap, float peakFloorDb) {
    const int o = overlap == 2 ? 2 : 4;
    peakFloor_ = std::pow(10.0f, -0.1f * std::clamp(peakFloorDb, 30.0f, 90.0f));
    if (o != overlap_) {  // the synthesis windows' normalisation depends on it (rare: not real-time cheap)
        overlap_ = o;
        for (int sp = 0; sp < 3; ++sp) makeWindows(Speed(sp));
    }
    setSpeed(speed_);
}

void Lane::setSpeed(Speed speed) {
    speed_ = speed;
    F_ = futureSamples(speed);
    H_ = 2 * F_ / overlap_;  // overlap 4: F / 2, overlap 2: F
    lagHops_ = std::min(kMaxLag, int(std::lround(1280.0 / double(H_))));  // ~27 ms at 48 kHz
    expectStep_ = kTwoPi * float(H_) / float(kN);
    // windows were made for every speed in prepare(): a switch only picks them (cheap on the audio thread)
    wa_ = waTab_[speed];
    ws_ = wsTab_[speed];
    ampPerRootEnergy_ = ampTab_[speed];
    reset();
}

void Lane::setGridOffset(int samples) {
    gridOffset_ = std::max(0, samples);
    pos_ = gridOffset_ % H_;
}

void Lane::makeWindows(Speed sp) {
    const int F = futureSamples(sp);
    float* wa = waTab_[sp];
    float* ws = wsTab_[sp];
    const int p = kN - F;
    for (int n = 0; n < kN; ++n) {
        float w;
        if (n < p) {
            const float s = std::sin(0.5f * kPi * float(n) / float(p));
            w = s * s;
        } else {
            const float c = std::cos(0.5f * kPi * float(n - p) / float(F));
            w = c * c;
        }
        wa[n] = std::max(w, 1e-9f);
    }
    // a tone of amplitude A puts (N / 4) A^2 sum(wa^2) into the bins 1 .. N/2 (Parseval, pffft unscaled)
    double sw2 = 0;
    for (int n = 0; n < kN; ++n) sw2 += double(wa[n]) * wa[n];
    ampTab_[sp] = float(std::sqrt(4.0 / (double(kN) * sw2)));
    // wa x ws = a Hann window over the last 2F samples; four of them at hop F/2 sum to 2.
    // pffft's inverse is unnormalised (x N).
    const float norm = 2.0f / (float(overlap_) * float(kN));  // the Hanns sum to overlap / 2
    for (int m = 0; m < 2 * F; ++m) {
        const float s = std::sin(kPi * (float(m) + 0.5f) / float(2 * F));
        ws[m] = s * s / wa[kN - 2 * F + m] * norm;
    }
}

// The notes of the tuning from 60 Hz to kTopHz, each with its own oscillator (Focus).
// A new tuning: the sounding notes hand their level and phase to the nearest new note, so a ringing
// tone slides to its new pitch (phase continuous) instead of stopping with a click.
void Lane::buildNotes(const Tuning* t, uint32_t gen) {
    noteTuning_ = t;
    noteGen_ = gen;
    int nOld = 0;
    for (int q = 0; q < nNotes_; ++q)
        if (noteAmp_[q] > 0.0f) {
            oldCents_[nOld] = noteCents_[q];
            oldAmp_[nOld] = noteAmp_[q];
            oldPh_[nOld] = notePh_[q];
            ++nOld;
        }
    nNotes_ = 0;
    if (!t || t->count <= 0) return;
    const float lo = 1200.0f * std::log2(60.0f / t->rootHz), hi = 1200.0f * std::log2(kTopHz / t->rootHz);
    const float binHz = sr_ / float(kN);
    for (int p = int(std::floor(lo / t->period)); p <= int(std::ceil(hi / t->period)); ++p)
        for (int d = 0; d < t->count && nNotes_ < kMaxNotes; ++d) {
            const float c = float(p) * t->period + t->degrees[d];
            if (c < lo || c > hi) continue;
            noteCents_[nNotes_] = c;
            noteStep_[nNotes_] = kTwoPi * t->rootHz * std::exp2(c / 1200.0f) / binHz / float(kN);  // rad / sample
            noteCos_[nNotes_] = std::cos(noteStep_[nNotes_]);
            noteSin_[nNotes_] = std::sin(noteStep_[nNotes_]);
            noteAmp_[nNotes_] = noteE_[nNotes_] = notePh_[nNotes_] = 0.0f;
            ++nNotes_;
        }
    if (nNotes_ == 0) return;
    for (int i = 0; i < nOld; ++i) {
        const int q = nearestNote(oldCents_[i]);
        if (oldAmp_[i] > noteAmp_[q]) {
            noteAmp_[q] = oldAmp_[i];
            notePh_[q] = oldPh_[i];
        }
    }
}

int Lane::nearestNote(float c) const {
    const float* end = noteCents_ + nNotes_;
    const float* hiP = std::lower_bound(noteCents_, end, c);
    if (hiP == noteCents_) return 0;
    if (hiP == end) return nNotes_ - 1;
    return (*hiP - c < c - *(hiP - 1)) ? int(hiP - noteCents_) : int(hiP - 1 - noteCents_);
}

// Each note oscillator: its amplitude jumps up to what its energy this frame stands for and falls
// at the Ring time. The tones are played straight into the output for the next hop (H samples, the
// level ramping from the last hop's), so each sample is made once, not once per overlapping frame.
// They come out with the frame's other sound: the moved spectrum of [T - 2F, T - 2F + H) plays over
// the same hop.
void Lane::playNotes(const LaneSettings& s) {
    const float toneGain = std::min(1.0f, 1.0f + std::clamp(s.purity, -1.0f, 1.0f));  // Purity < 0 takes tones away
    notesOn_ = false;
    lastNotes_ = 0;
    if (nNotes_ == 0) return;
    const float fall = std::exp(-float(H_) / (sr_ * std::clamp(s.ring, 0.01f, 10.0f)));
    const float invH = 1.0f / float(H_);
    // amplitudes for this hop; the sounding notes are collected and played below
    int nOn = 0;
    for (int q = 0; q < nNotes_; ++q) {
        const float target = ampPerRootEnergy_ * toneGain * std::sqrt(noteE_[q]);
        noteE_[q] = 0.0f;
        const float a0 = noteAmp_[q];
        float a1 = std::max(target, a0 * fall);
        if (a1 < 1e-5f) a1 = 0.0f;  // -100 dB: silent
        noteAmp_[q] = a1;
        if (a0 > 0.0f || a1 > 0.0f) {
            onIdx_[nOn] = q;
            onA0_[nOn] = a0;
            onDa_[nOn] = (a1 - a0) * invH;
            ++nOn;
        }
    }
    lastNotes_ = nOn;
    if (nOn == 0) {
        for (int q = 0; q < nNotes_; ++q) notePh_[q] = wrapPi(notePh_[q] + noteStep_[q] * float(H_));
        return;
    }
    std::memset(noteBuf_, 0, sizeof(float) * size_t(H_));
    int i = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    // four oscillators at a time: four sums per sample, added up across at the end
    if (nOn >= 4) {
        float32x4_t sum[kMaxF];
        for (int m = 0; m < H_; ++m) sum[m] = vdupq_n_f32(0.0f);
        for (; i + 4 <= nOn; i += 4) {
            float c4[4], s4[4], rc[4], rs[4];
            for (int j = 0; j < 4; ++j) {
                const int q = onIdx_[i + j];
                fast::sincos(notePh_[q], s4[j], c4[j]);
                rc[j] = noteCos_[q];
                rs[j] = noteSin_[q];
            }
            float32x4_t cr = vld1q_f32(c4), ci = vld1q_f32(s4);
            const float32x4_t sr = vld1q_f32(rc), si = vld1q_f32(rs);
            float32x4_t a = vld1q_f32(onA0_ + i);
            const float32x4_t da = vld1q_f32(onDa_ + i);
            for (int m = 0; m < H_; ++m) {
                sum[m] = vmlaq_f32(sum[m], a, cr);
                a = vaddq_f32(a, da);
                const float32x4_t nr = vmlsq_f32(vmulq_f32(cr, sr), ci, si);
                ci = vmlaq_f32(vmulq_f32(cr, si), ci, sr);
                cr = nr;
            }
        }
        for (int m = 0; m < H_; ++m) {
            const float32x2_t h = vadd_f32(vget_low_f32(sum[m]), vget_high_f32(sum[m]));
            noteBuf_[m] = vget_lane_f32(vpadd_f32(h, h), 0);
        }
    }
#endif
    for (; i < nOn; ++i) {
        const int q = onIdx_[i];
        float cr, ci;
        fast::sincos(notePh_[q], ci, cr);
        const float sr = noteCos_[q], si = noteSin_[q];
        float a = onA0_[i];
        const float da = onDa_[i];
        for (int m = 0; m < H_; ++m) {
            noteBuf_[m] += a * cr;
            a += da;
            const float nr = cr * sr - ci * si;
            ci = cr * si + ci * sr;
            cr = nr;
        }
    }
    for (int q = 0; q < nNotes_; ++q) notePh_[q] = wrapPi(notePh_[q] + noteStep_[q] * float(H_));
    notesOn_ = true;
}

void Lane::reset() {
    std::memset(hist_, 0, sizeof(float) * 2 * kN);
    histPos_ = 0;
    std::memset(adv_, 0, sizeof(float) * kN);
    std::memset(advL_, 0, sizeof(float) * kN);
    std::memset(advC_, 0, sizeof(float) * kN);
    std::memset(magC_, 0, sizeof(float) * (kBins + 1));
    framesSinceReset_ = 0;  // the ring is not cleared (200 kB): frames older than the reset are not read
    std::memset(acc_, 0, sizeof(float) * 2 * kMaxF);
    std::memset(outq_, 0, sizeof(float) * kMaxF);
    std::memset(dry_, 0, sizeof(float) * kDryLen);
    std::memset(gHist_, 0, sizeof(float) * kDryLen);
    std::memset(hold_, 0, sizeof(float) * kN);
    std::memset(env_, 0, sizeof(float) * (kBins + 1));
    dryPos_ = 0;
    snapN_ = 0;
    fastEnv_ = slowEnv_ = gate_ = gateTop_ = lastGate_ = 0.0f;
    sinceTop_ = 1 << 20;
    armed_ = true;
    rising_ = false;
    holdLeft_ = 0;
    sinceOnset_ = 1 << 20;
    nPrev_ = 0;
    offTop_ = 0.0f;
    for (int q = 0; q < kMaxNotes; ++q) noteAmp_[q] = noteE_[q] = notePh_[q] = 0.0f;
    pos_ = gridOffset_ % H_;
    lastPeaks_ = lastMoved_ = 0;
}

void Lane::process(const float* in, float* out, int n, const LaneSettings& s) {
    const int lat = 2 * F_;
    const float wet = std::clamp(s.mix, 0.0f, 1.0f), dryG = 1.0f - wet;
    // attack pass
    const float edge = std::clamp(s.edge, 0.0f, 1.0f);
    const float fastFall = std::exp(-1.0f / (sr_ * 0.010f));
    const float slowK = 1.0f - std::exp(-1.0f / (sr_ * 0.080f));
    const float ratioDb = 20.0f - 16.0f * std::clamp(s.sensitivity, 0.0f, 1.0f);
    const float ratio = std::pow(10.0f, ratioDb / 20.0f);
    const float rearm = std::pow(10.0f, 0.5f * ratioDb / 20.0f);  // half the threshold, in dB
    const int holdN = std::max(1, int(std::clamp(s.hold, 0.001f, 0.1f) * sr_));
    const float fadeStep = 1.0f / std::max(1.0f, std::clamp(s.fade, 0.002f, 0.5f) * sr_);
    const float riseStep = 1.0f / (0.0005f * sr_);
    const int minGap = int(0.015f * sr_);
    constexpr float kOnsetFloor = 0.003f;  // -50 dB: quieter hits don't open the gate
    onsetAt_ = -1;
    int i = 0;
    while (i < n) {
        const int run = std::min(n - i, H_ - pos_);
        for (int j = 0; j < run; ++j) {
            const float x = in[i + j];
            const float y = outq_[pos_ + j];
            // the history is written twice, N apart, so the last N samples are always contiguous
            hist_[histPos_] = x;
            hist_[histPos_ + kN] = x;
            histPos_ = (histPos_ + 1) & (kN - 1);

            // onset: the fast envelope jumps over the slow one
            fastEnv_ = std::max(std::fabs(x), fastEnv_ * fastFall);
            if (sinceOnset_ < (1 << 20)) ++sinceOnset_;
            if (armed_) {
                if (fastEnv_ > kOnsetFloor && fastEnv_ > ratio * slowEnv_) {
                    armed_ = false;
                    rising_ = true;
                    holdLeft_ = holdN;
                    sinceOnset_ = 0;
                    onsetAt_ = i + j;
                }
            } else if (sinceOnset_ > minGap && fastEnv_ < rearm * slowEnv_) {
                armed_ = true;
            }
            slowEnv_ += slowK * (fastEnv_ - slowEnv_);
            // gate: rise over 0.5 ms, hold, fade
            if (rising_) {
                gate_ += riseStep;
                if (gate_ >= 1.0f) {
                    gate_ = 1.0f;
                    rising_ = false;
                }
            }
            if (holdLeft_ > 0)
                --holdLeft_;
            else if (!rising_ && gate_ > 0.0f)
                gate_ = std::max(0.0f, gate_ - fadeStep);
            // the gate rises and holds, then only falls: while it is not falling its newest value is the
            // top; once it falls, the top stays in the 2F window for 2F more samples
            if (gate_ >= lastGate_) {
                gateTop_ = gate_;
                sinceTop_ = 0;
            } else if (sinceTop_ <= lat) {
                ++sinceTop_;
            }
            lastGate_ = gate_;

            const int rd = (dryPos_ - lat + kDryLen) & (kDryLen - 1);
            const float d = dry_[rd];
            // the engine's mute: the gate's largest value over the last 2F samples
            const float gd = gHist_[rd];
            const float m = sinceTop_ <= lat ? std::max(gd, gateTop_) : gd;
            dry_[dryPos_] = x;
            gHist_[dryPos_] = gate_;
            dryPos_ = (dryPos_ + 1) & (kDryLen - 1);
            out[i + j] = edge * gate_ * x + (1.0f - edge * m) * (wet * y + dryG * d);
        }
        i += run;
        pos_ += run;
        if (pos_ == H_) {
            frame(s);
            pos_ = 0;
        }
    }
}

// Time and Energy, on the finished output spectrum (bins 1 .. K - 1). loud: the input's loudest
// bin power this frame. Each is one pass over the spectrum with no branch.
void Lane::shape(const LaneSettings& s, float loud) {
    const float e = std::clamp(s.energy, -1.0f, 1.0f), t = std::clamp(s.time, -1.0f, 1.0f);
    const int K = kBins;
    if (e != 0.0f) {
        // a bin octs_ octaves from 1 kHz, ends_ toward an end of the spectrum (|octs_| / 4, up to 1):
        // the tilt is 2^(e octs_ / 2), the squeeze moves quiet bins (lm: half the octaves of power
        // under the loudest, down to -8 = 48 dB) toward the loudest, more toward the ends:
        // 2^(-e ends_ lm / 4)
        const float invLoud = loud > 0.0f ? 1.0f / loud : 0.0f;
        const float tilt = 0.5f * e, squeeze = -0.25f * e;
        int k = 1;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        {  // the A17 does a 4-lane op in about 2 cycles: this pass is counted in ops. The power's log2
           // is Mitchell's (its bits as a fixed-point number: 0.09 octave at worst, 0.07 dB on the
           // gain); exp2 is fast::exp2Rough's.
            const float32x4_t il = vdupq_n_f32(invLoud), qlo = vdupq_n_f32(1.0f / 65536.0f), one = vdupq_n_f32(1.0f);
            const float32x4_t tiltV = vdupq_n_f32(tilt), sqV = vdupq_n_f32(0.5f * squeeze), c127 = vdupq_n_f32(127.0f);
            const float32x4_t off = vdupq_n_f32(32.0f);
            const int32x4_t bias = vdupq_n_s32(127), off32 = vdupq_n_s32(32);
            for (; k + 4 <= K; k += 4) {
                float32x4x2_t y = vld2q_f32(Y_ + 2 * k);
                const float32x4_t p = vmlaq_f32(vmulq_f32(y.val[0], y.val[0]), y.val[1], y.val[1]);
                const float32x4_t q = vminq_f32(one, vmaxq_f32(qlo, vmulq_f32(p, il)));
                const float32x4_t l2 = vsubq_f32(vcvtq_n_f32_u32(vreinterpretq_u32_f32(q), 23), c127);  // ~log2 q
                const float32x4_t x =
                    vmlaq_f32(vmulq_f32(vld1q_f32(octs_ + k), tiltV), vmulq_f32(vld1q_f32(ends_ + k), sqV), l2);
                const int32x4_t i = vsubq_s32(vcvtq_s32_f32(vaddq_f32(x, off)), off32);  // floor (x + 32 > 0)
                const float32x4_t f = vsubq_f32(x, vcvtq_f32_s32(i));
                float32x4_t pe = vmlaq_n_f32(vdupq_n_f32(0.22412644f), f, 0.07901994f);
                pe = vmlaq_f32(vdupq_n_f32(0.69683858f), f, pe);
                pe = vmlaq_f32(vdupq_n_f32(0.99981196f), f, pe);
                const float32x4_t g = vmulq_f32(vreinterpretq_f32_s32(vshlq_n_s32(vaddq_s32(i, bias), 23)), pe);
                y.val[0] = vmulq_f32(y.val[0], g);
                y.val[1] = vmulq_f32(y.val[1], g);
                vst2q_f32(Y_ + 2 * k, y);
            }
        }
#endif
        for (; k < K; ++k) {
            const float yr = Y_[2 * k], yi = Y_[2 * k + 1];
            const float lm = std::min(0.0f, std::max(-8.0f, 0.5f * fast::log2Rough((yr * yr + yi * yi) * invLoud + 1e-20f)));
            const float g = fast::exp2Rough(tilt * octs_[k] + squeeze * ends_[k] * lm);
            Y_[2 * k] = yr * g;
            Y_[2 * k + 1] = yi * g;
        }
    }
    if (t > 0.0f) {
        // hold: each held bin turns by its bin's step over a hop and falls, unless the new value is
        // louder. The turns come from a rotation (four bins on per group), not a table.
        const float holdSec = 0.05f * std::exp2(5.32f * t);  // 50 ms .. 2 s
        const float fall = std::exp(-float(H_) / (sr_ * holdSec));
        int k = 1;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        {
            float c0[4], s0[4];
            for (int q = 0; q < 4; ++q) fast::sincos(wrapPi(expectStep_ * float(k + q)), s0[q], c0[q]);
            float32x4_t rr = vmulq_n_f32(vld1q_f32(c0), fall), ri = vmulq_n_f32(vld1q_f32(s0), fall);
            float s4, c4;
            fast::sincos(wrapPi(4.0f * expectStep_), s4, c4);
            for (; k + 4 <= K; k += 4) {
                float32x4x2_t y = vld2q_f32(Y_ + 2 * k);
                const float32x4x2_t h = vld2q_f32(hold_ + 2 * k);
                const float32x4_t nr = vmlsq_f32(vmulq_f32(h.val[0], rr), h.val[1], ri);
                const float32x4_t ni = vmlaq_f32(vmulq_f32(h.val[0], ri), h.val[1], rr);
                const float32x4_t tr = vmlsq_n_f32(vmulq_n_f32(rr, c4), ri, s4);  // the next four bins' turn
                ri = vmlaq_n_f32(vmulq_n_f32(rr, s4), ri, c4);
                rr = tr;
                const float32x4_t py = vmlaq_f32(vmulq_f32(y.val[0], y.val[0]), y.val[1], y.val[1]);
                const float32x4_t pn = vmlaq_f32(vmulq_f32(nr, nr), ni, ni);
                const uint32x4_t louder = vcgeq_f32(py, pn);
                y.val[0] = vbslq_f32(louder, y.val[0], nr);
                y.val[1] = vbslq_f32(louder, y.val[1], ni);
                vst2q_f32(Y_ + 2 * k, y);
                vst2q_f32(hold_ + 2 * k, y);
            }
        }
#endif
        float rr, ri, sr1, cr1;
        fast::sincos(wrapPi(expectStep_ * float(k)), ri, rr);
        rr *= fall;
        ri *= fall;
        fast::sincos(expectStep_, sr1, cr1);
        for (; k < K; ++k) {
            const float yr = Y_[2 * k], yi = Y_[2 * k + 1];
            const float hr = hold_[2 * k], hi = hold_[2 * k + 1];
            const float nr = hr * rr - hi * ri, ni = hr * ri + hi * rr;
            const float tr = rr * cr1 - ri * sr1;  // the next bin turns one step further
            ri = rr * sr1 + ri * cr1;
            rr = tr;
            const bool louder = yr * yr + yi * yi >= nr * nr + ni * ni;
            Y_[2 * k] = hold_[2 * k] = louder ? yr : nr;
            Y_[2 * k + 1] = hold_[2 * k + 1] = louder ? yi : ni;
        }
    } else if (t < 0.0f) {
        // only what a bin has above its recent level (50 ms) stays
        const float envK = 1.0f - std::exp(-float(H_) / (sr_ * 0.05f));
        const float cut = -1.5f * t;
        for (int k = 1; k < kBins; ++k) {
            const float yr = Y_[2 * k], yi = Y_[2 * k + 1];
            const float p = yr * yr + yi * yi + 1e-30f;
            const float r = fast::rsqrt(p), m = p * r;
            const float g = std::min(1.0f, std::max(0.0f, 1.0f - cut * env_[k] * r));
            env_[k] += envK * (m - env_[k]);
            Y_[2 * k] = yr * g;
            Y_[2 * k + 1] = yi * g;
        }
    }
}

void Lane::publishView() {
    float in[kViewBands] = {}, out[kViewBands] = {};
    for (int k = 1; k < kBins; ++k) {
        const int b = bandOf_[k];
        if (b == 255) continue;
        const float pi = X_[2 * k] * X_[2 * k] + X_[2 * k + 1] * X_[2 * k + 1];
        const float po = Y_[2 * k] * Y_[2 * k] + Y_[2 * k + 1] * Y_[2 * k + 1];
        in[b] = std::max(in[b], pi);
        out[b] = std::max(out[b], po);
    }
    // bands narrower than a bin (the lows) take the bin that covers them
    float li = 0.0f, lo = 0.0f;
    for (int b = 0; b < kViewBands; ++b) {
        if (in[b] == 0.0f && out[b] == 0.0f) {
            in[b] = li;
            out[b] = lo;
        }
        li = in[b];
        lo = out[b];
        viewIn_[b].store(std::sqrt(in[b]), std::memory_order_relaxed);
        viewOut_[b].store(std::sqrt(out[b]), std::memory_order_relaxed);
    }
    for (int i = 0; i < ticks_; ++i) {
        tickFrom_[i].store(tickF_[i], std::memory_order_relaxed);
        tickTo_[i].store(tickT_[i], std::memory_order_relaxed);
    }
    nTicks_.store(ticks_, std::memory_order_relaxed);
}

void Lane::frame(const LaneSettings& s) {
    const int prevSlot = int(frames_ % uint32_t(lagHops_));
    ++frames_;
    const int K = kBins;
    const int slot = int(frames_ % uint32_t(lagHops_));  // holds the frame lagHops_ hops ago
    const float binHz = sr_ / float(kN);
    // attraction works up to kTopHz; the bins above pass unchanged and cost nothing
    const int top = std::min(K - 1, int(kTopHz / binHz));
    if (s.tuning != noteTuning_ || s.tuningGen != noteGen_) buildNotes(s.tuning, s.tuningGen);

    PROF_START;
    // ---- analysis ----
    const float* h = hist_ + histPos_;  // the last N samples, oldest first
    for (int k = 0; k < kN; ++k) buf_[k] = h[k] * wa_[k];
    fft_.forward(buf_, X_);
    PROF_MARK(0);

    // Per bin (up to top + 1): power; averaged advances X * conj(P) (one hop) and X * conj(lag)
    // (lagHops_) and |X| |lag|. The ring slot that held the frame lagHops_ ago takes this one
    // (read, then written, bin by bin).
    float loud = 0.0f;
    const float give = 1.0f - kAdvKeep, cg = 1.0f - kCohKeep;
    // after a reset the ring holds old frames: read silence until real ones have been written
    const float* P = framesSinceReset_ >= 1 ? ring_[prevSlot] : zeros_;
    float* lag = ring_[slot];
    float* lagM = magRing_[slot];
    const bool lagOk = framesSinceReset_ >= lagHops_;
    const float* lagR = lagOk ? lag : zeros_;
    const float* lagMR = lagOk ? lagM : zeros_;
    ++framesSinceReset_;
    pw_[0] = 0.0f;
    const int last = top + 1;
    int k = 1;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    // four bins at a time; |X| = p * rsqrt(p) (estimate + two Newton steps, ~1e-6 relative)
    {
        const float32x4_t keep = vdupq_n_f32(kAdvKeep), giveV = vdupq_n_f32(give);
        const float32x4_t cKeep = vdupq_n_f32(kCohKeep), cGive = vdupq_n_f32(cg);
        const float32x4_t tiny = vdupq_n_f32(1e-30f);
        float32x4_t loudV = vdupq_n_f32(0.0f);
        for (; k + 3 <= last; k += 4) {
            const float32x4x2_t x = vld2q_f32(X_ + 2 * k);
            const float32x4x2_t pv = vld2q_f32(P + 2 * k);
            const float32x4x2_t lv = vld2q_f32(lagR + 2 * k);
            const float32x4_t re = x.val[0], im = x.val[1];
            const float32x4_t p = vmlaq_f32(vmulq_f32(re, re), im, im);
            vst1q_f32(pw_ + k, p);
            loudV = vmaxq_f32(loudV, p);
            const float32x4_t ps = vmaxq_f32(p, tiny);
            float32x4_t r = vrsqrteq_f32(ps);
            r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(ps, r), r));
            r = vmulq_f32(r, vrsqrtsq_f32(vmulq_f32(ps, r), r));
            const float32x4_t m = vmulq_f32(p, r);
            // X * conj(P)
            const float32x4_t ar = vmlaq_f32(vmulq_f32(re, pv.val[0]), im, pv.val[1]);
            const float32x4_t ai = vmlsq_f32(vmulq_f32(im, pv.val[0]), re, pv.val[1]);
            float32x4x2_t a = vld2q_f32(adv_ + 2 * k);
            a.val[0] = vmlaq_f32(vmulq_f32(keep, a.val[0]), giveV, ar);
            a.val[1] = vmlaq_f32(vmulq_f32(keep, a.val[1]), giveV, ai);
            vst2q_f32(adv_ + 2 * k, a);
            // X * conj(lag)
            const float32x4_t zr = vmlaq_f32(vmulq_f32(re, lv.val[0]), im, lv.val[1]);
            const float32x4_t zi = vmlsq_f32(vmulq_f32(im, lv.val[0]), re, lv.val[1]);
            float32x4x2_t L = vld2q_f32(advL_ + 2 * k);
            L.val[0] = vmlaq_f32(vmulq_f32(keep, L.val[0]), giveV, zr);
            L.val[1] = vmlaq_f32(vmulq_f32(keep, L.val[1]), giveV, zi);
            vst2q_f32(advL_ + 2 * k, L);
            float32x4x2_t C = vld2q_f32(advC_ + 2 * k);
            C.val[0] = vmlaq_f32(vmulq_f32(cKeep, C.val[0]), cGive, zr);
            C.val[1] = vmlaq_f32(vmulq_f32(cKeep, C.val[1]), cGive, zi);
            vst2q_f32(advC_ + 2 * k, C);
            const float32x4_t lm = vld1q_f32(lagMR + k);
            vst1q_f32(magC_ + k, vmlaq_f32(vmulq_f32(cKeep, vld1q_f32(magC_ + k)), cGive, vmulq_f32(m, lm)));
            vst1q_f32(lagM + k, m);
            vst2q_f32(lag + 2 * k, x);
        }
        float l4[4];
        vst1q_f32(l4, loudV);
        loud = std::max(std::max(l4[0], l4[1]), std::max(l4[2], l4[3]));
    }
#endif
    for (; k <= last; ++k) {
        const float re = X_[2 * k], im = X_[2 * k + 1], pr = P[2 * k], pi = P[2 * k + 1];
        const float lr = lagR[2 * k], li = lagR[2 * k + 1];
        const float p = re * re + im * im;
        pw_[k] = p;
        loud = std::max(loud, p);
        const float m = std::sqrt(p);
        adv_[2 * k] = kAdvKeep * adv_[2 * k] + give * (re * pr + im * pi);
        adv_[2 * k + 1] = kAdvKeep * adv_[2 * k + 1] + give * (im * pr - re * pi);
        const float zr = re * lr + im * li, zi = im * lr - re * li;
        advL_[2 * k] = kAdvKeep * advL_[2 * k] + give * zr;
        advL_[2 * k + 1] = kAdvKeep * advL_[2 * k + 1] + give * zi;
        advC_[2 * k] = kCohKeep * advC_[2 * k] + cg * zr;
        advC_[2 * k + 1] = kCohKeep * advC_[2 * k + 1] + cg * zi;
        magC_[k] = kCohKeep * magC_[k] + cg * m * lagMR[k];
        lagM[k] = m;
        lag[2 * k] = re;
        lag[2 * k + 1] = im;
    }

    PROF_MARK(1);
    std::memset(Y_, 0, sizeof(float) * kN);
    const WarpTable* wt = s.warp && s.warp->moves ? s.warp : nullptr;
    const float* gtab = s.warp && s.warp->gains && s.warp->bins >= K ? s.warp->gain : nullptr;
    // Purity works through a gain per input bin, on top of the warp's: inGain_ starts as the warp's
    // gain, the band above kTopHz and a frame without peaks count as noise, each region is weighed
    // in the peak loop
    const float purity = std::clamp(s.purity, -1.0f, 1.0f);
    if (purity != 0.0f) {
        const float gN = std::min(1.0f, 1.0f - purity);
        if (gtab) {
            for (int b = 0; b < top; ++b) inGain_[b] = gtab[b];
            for (int b = top; b <= K; ++b) inGain_[b] = gtab[b] * gN;
        } else {
            for (int b = 0; b < top; ++b) inGain_[b] = 1.0f;
            for (int b = top; b <= K; ++b) inGain_[b] = gN;
        }
        gtab = inGain_;
    }
    const float uBin = fast::log2(binHz / kWarpLoHz);  // a bin's u = log2(bin) + uBin
    int nCur = 0, moved = 0;
    ticks_ = 0;
    snapN_ = 0;
    if (loud > kSilence) {
        // ---- peaks: the highest bin within +-2 (a +-1 test finds a peak in every wiggle of noise) ----
        const float thr = loud * peakFloor_;
        int k = 2;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        // four candidates at a time; most groups hold no peak and cost one compare chain
        {
            const float32x4_t th = vdupq_n_f32(thr);
            for (; k + 4 <= top && nCur + 4 <= kMaxPeaks; k += 4) {
                const float32x4_t p = vld1q_f32(pw_ + k);
                uint32x4_t m = vcgtq_f32(p, th);
                m = vandq_u32(m, vcgtq_f32(p, vld1q_f32(pw_ + k - 1)));
                m = vandq_u32(m, vcgeq_f32(p, vld1q_f32(pw_ + k + 1)));
                m = vandq_u32(m, vcgtq_f32(p, vld1q_f32(pw_ + k - 2)));
                m = vandq_u32(m, vcgeq_f32(p, vld1q_f32(pw_ + k + 2)));
                const uint16x4_t n = vmovn_u32(m);
                if (vget_lane_u64(vreinterpret_u64_u16(n), 0) == 0) continue;
                uint32_t lanes[4];
                vst1q_u32(lanes, m);
                for (int q = 0; q < 4; ++q)
                    if (lanes[q]) cur_[nCur++].bin = k + q;
            }
        }
#endif
        for (; k < top && nCur < kMaxPeaks; ++k) {
            const float p = pw_[k];
            if (p > thr && p > pw_[k - 1] && p >= pw_[k + 1] && p > pw_[k - 2] && p >= pw_[k + 2]) cur_[nCur++].bin = k;
        }
        // regions: from the quietest bin between two peaks; the last ends at top
        bounds_[0] = 1;
        for (int i = 0; i + 1 < nCur; ++i) {
            int m = cur_[i].bin;
            for (int k = cur_[i].bin + 1; k < cur_[i + 1].bin; ++k)
                if (pw_[k] < pw_[m]) m = k;
            bounds_[i + 1] = m;
        }
        bounds_[nCur] = top;
        PROF_MARK(2);

        const Tuning* t = s.tuning;
        const float att = (t && t->count > 0) ? std::clamp(s.attraction, 0.0f, 2.0f) : 0.0f;
        const float tonalAmt = std::min(att, 1.0f), noisyAmt = std::max(att - 1.0f, 0.0f);
        const float lagStep = expectStep_ * float(lagHops_);  // radians per bin over the lag
        const float focus = std::clamp(s.focus, 0.0f, 1.0f);
        const float gTone = std::min(1.0f, 1.0f + purity), gNoise = std::min(1.0f, 1.0f - purity);
        // glide: each continued peak moves this share of the way to its target per frame
        const float gk = s.glide > 0.0005f ? 1.0f - std::exp(-float(H_) / (sr_ * s.glide)) : 1.0f;
        // divisions done once per frame (VFP division is slow)
        const float invStep = 1.0f / expectStep_, invLagStep = 1.0f / lagStep;
        const float binPerRoot = t ? binHz / t->rootHz : 1.0f, rootPerBin = t ? t->rootHz / binHz : 1.0f;
        const float centsBin = 1200.0f * fast::log2(binPerRoot);  // a bin's cents above the root: 1200 log2(bin) + this
        // The per-peak work goes in passes, so the heavy maths (atan2, log2, exp2, sincos) runs four
        // peaks at a time without branches (FastMath4.h); the searches stay one by one.
        float* const pK = pq_;                 // the peak's bin
        float* const pAy = pq_ + 1 * kPQ;      // its one-hop advance (im, re) and lag advance
        float* const pAx = pq_ + 2 * kPQ;
        float* const pLy = pq_ + 3 * kPQ;
        float* const pLx = pq_ + 4 * kPQ;
        float* const pF = pq_ + 5 * kPQ;       // true frequency, bins
        float* const pSub = pq_ + 6 * kPQ;     // what the sub fade leaves of attraction (0 .. 1)
        float* const pLf = pq_ + 7 * kPQ;      // log2 of the frequency
        float* const pEx = pq_ + 8 * kPQ;      // the target is pBase 2^pEx, bins
        float* const pBase = pq_ + 9 * kPQ;
        float* const pAmt = pq_ + 10 * kPQ;    // how much it is pulled
        float* const pPure = pq_ + 11 * kPQ;   // Purity's tonal weight
        float* const pTc = pq_ + 12 * kPQ;     // the pulled target, cents above the root
        float* const pOff = pq_ + 13 * kPQ;    // phase offset
        float* const pS = pq_ + 14 * kPQ;      // its sin and cos
        float* const pC = pq_ + 15 * kPQ;
        float* const pRg = pq_ + 16 * kPQ;     // the region's gain (what Focus leaves)
        float* const pFoc = pq_ + 17 * kPQ;    // its share for the Focus tone
        float* const pSnap = pq_ + 18 * kPQ;   // the degree it snaps to, cents above the root (pulled peaks)

        // 1: which peak of the last frame continues each (the nearest within 2 bins), how tonal it
        //    is, how much to pull it
        int j = 0;
        for (int i = 0; i < nCur; ++i) {
            const int k = cur_[i].bin;
            while (j < nPrev_ && prev_[j].bin < k - 2) ++j;
            int best = -1, bestD = 3;
            for (int q = j; q < nPrev_ && prev_[q].bin <= k + 2; ++q) {
                const int d = std::abs(prev_[q].bin - k);
                if (d < bestD) {
                    bestD = d;
                    best = q;
                }
            }
            bestOf_[i] = best;

            // tonal peaks (a coherent long-lag advance: >= 0.85 -> 1, <= 0.5 -> 0) are pulled up to
            // 100 %, the others from 100 to 200 %
            float amt = 0.0f, tonal = 0.0f, pureTonal = 0.0f;
            if (att > 0.0f || purity != 0.0f) {
                if (tonalAmt > 0.0f || purity != 0.0f) {
                    const float cr0 = advC_[2 * k], ci0 = advC_[2 * k + 1], mc = magC_[k];
                    const float c2 = cr0 * cr0 + ci0 * ci0;
                    // (coh - 0.5) / 0.35 without a divide when clearly out of range
                    if (c2 >= 0.7225f * mc * mc)
                        tonal = 1.0f;
                    else if (c2 > 0.25f * mc * mc)
                        tonal = (std::sqrt(c2) / mc - 0.5f) / 0.35f;
                    // Purity's test is stricter: noise peaks reach a coherence of 0.9 now and then
                    // (the frames overlap; 1 % pass 0.95), steady partials sit at 0.99 and above
                    if (purity != 0.0f && c2 > 0.9025f * mc * mc)
                        pureTonal = std::min(1.0f, (std::sqrt(c2) / mc - 0.95f) * (1.0f / 0.035f));
                }
                amt = tonalAmt * tonal + noisyAmt * (1.0f - tonal);
            }
            pAmt[i] = amt;
            pPure[i] = pureTonal;
            pK[i] = float(k);
            pAy[i] = adv_[2 * k + 1];
            pAx[i] = adv_[2 * k];
            pLy[i] = advL_[2 * k + 1];
            pLx[i] = advL_[2 * k];
        }

        // 2: true frequencies, roughly from the one-hop advance, finely from the long lag; the sub
        //    fade; the warp takes a noise peak's wandering estimate from within a bin of its peak
        constexpr float kSubSpan = 1.0f / (kLowFull - kLowNone);
        const bool aiming = att > 0.0f || wt;  // otherwise no peak gets a target (2 and 3 are skipped)
        int i = aiming ? 0 : nCur;
#ifdef VEYA_NEON
        {
            const float32x4_t step = vdupq_n_f32(expectStep_), lagS = vdupq_n_f32(lagStep);
            const float32x4_t iStep = vdupq_n_f32(invStep), iLag = vdupq_n_f32(invLagStep);
            const float32x4_t zero = vdupq_n_f32(0.0f), one = vdupq_n_f32(1.0f), half = vdupq_n_f32(0.5f);
            for (; i + 4 <= nCur; i += 4) {
                const float32x4_t kf = vld1q_f32(pK + i);
                const float32x4_t a1 = fast::atan2_4(vld1q_f32(pAy + i), vld1q_f32(pAx + i));
                const float32x4_t rough = vmlaq_f32(kf, fast::wrapPi_4(vmlsq_f32(a1, step, kf)), iStep);
                const float32x4_t a2 = fast::atan2_4(vld1q_f32(pLy + i), vld1q_f32(pLx + i));
                float32x4_t fb = vmlaq_f32(rough, fast::wrapPi_4(vmlsq_f32(a2, lagS, rough)), iLag);
                const float32x4_t sub = vmulq_n_f32(vsubq_f32(fb, vdupq_n_f32(kLowNone)), kSubSpan);
                vst1q_f32(pSub + i, vminq_f32(vmaxq_f32(sub, zero), one));
                if (wt) fb = vminq_f32(vmaxq_f32(fb, vsubq_f32(kf, one)), vaddq_f32(kf, one));
                vst1q_f32(pF + i, fb);
                vst1q_f32(pLf + i, fast::log2_4(vmaxq_f32(fb, half)));
            }
        }
#endif
        for (; i < nCur; ++i) {
            const float kf = pK[i];
            const float rough = kf + wrapPi(fast::atan2(pAy[i], pAx[i]) - expectStep_ * kf) * invStep;
            float fb = rough + wrapPi(fast::atan2(pLy[i], pLx[i]) - lagStep * rough) * invLagStep;
            pSub[i] = std::clamp((fb - kLowNone) * kSubSpan, 0.0f, 1.0f);
            if (wt) fb = std::clamp(fb, kf - 1.0f, kf + 1.0f);
            pF[i] = fb;
            pLf[i] = fast::log2(std::max(fb, 0.5f));
        }

        // 3: targets (for peaks pulled or warped; the others stay: target = their bin). The warp
        //    moves a peak by r octaves; attraction works in cents of where the warp sends it.
        for (i = 0; i < nCur; ++i) {
            float amt = pAmt[i];
            pSnap[i] = kNoSnap;
            if (!aiming || (amt <= 0.0f && !wt)) {
                pF[i] = pBase[i] = pK[i];
                pEx[i] = 0.0f;
                continue;
            }
            amt *= pSub[i];  // not the sub
            pAmt[i] = amt;
            const float r = wt ? wt->ratioAt(pLf[i] + uBin) : 0.0f;
            if (amt > 0.0f) {
                const float c = 1200.0f * (pLf[i] + r) + centsBin;
                const float snap = t->nearest(c);
                const float tc = c + amt * (snap - c);
                pSnap[i] = snap;
                pTc[i] = tc;
                pEx[i] = tc * (1.0f / 1200.0f);
                pBase[i] = rootPerBin;
            } else {
                pEx[i] = r;
                pBase[i] = pF[i];
            }
            if (amt > 0.5f) ++moved;
        }
        if (aiming) fast::exp2N(pEx, pEx, nCur);

        // the two loudest notes the tuning snaps to (each note as loud as its loudest pulled peak),
        // for the Pitch / Level outputs: their Hz and their region's amplitude
        if (att > 0.0f) {
            int best[2] = { -1, -1 };
            float bp[2] = { 0.0f, 0.0f };
            for (i = 0; i < nCur; ++i) {
                if (pSnap[i] == kNoSnap) continue;
                const float p = pw_[cur_[i].bin];
                int same = -1;
                for (int q = 0; q < 2; ++q)
                    if (best[q] >= 0 && std::fabs(pSnap[best[q]] - pSnap[i]) < 1.0f) same = q;
                if (same >= 0) {
                    if (p > bp[same]) {
                        best[same] = i;
                        bp[same] = p;
                    }
                } else if (p > bp[0]) {
                    best[1] = best[0];
                    bp[1] = bp[0];
                    best[0] = i;
                    bp[0] = p;
                } else if (p > bp[1]) {
                    best[1] = i;
                    bp[1] = p;
                }
                if (bp[1] > bp[0]) {
                    std::swap(best[0], best[1]);
                    std::swap(bp[0], bp[1]);
                }
            }
            for (int q = 0; q < 2 && best[q] >= 0; ++q) {
                const int b = best[q];
                float e = 0.0f;
                for (int m = bounds_[b]; m < bounds_[b + 1]; ++m) e += pw_[m];
                snapHz_[q] = t->rootHz * std::exp2(pSnap[b] * (1.0f / 1200.0f));
                snapAmp_[q] = ampPerRootEnergy_ * std::sqrt(e);
                snapN_ = q + 1;
            }
        }

        // 4: glide, phase offsets, Purity and Focus per region
        bool turning = false;  // any offset (else 5 is skipped)
        for (i = 0; i < nCur; ++i) {
            Peak& pk = cur_[i];
            const int best = bestOf_[i];
            const float fbin = pF[i];
            float dbin = aiming ? pBase[i] * pEx[i] - fbin : 0.0f;
            const bool glided = gk < 1.0f && best >= 0;
            if (glided) dbin = prev_[best].dbin + gk * (dbin - prev_[best].dbin);
            pk.dbin = dbin;
            pk.tbin = fbin + dbin;
            // the phase offset advances by the shift every hop, from the continued peak's (wrapped
            // in 5)
            float off = 0.0f;
            if (best >= 0) off = prev_[best].off + expectStep_ * 0.5f * (dbin + prev_[best].dbin);
            pOff[i] = off;
            turning |= off != 0.0f;

            // focus: f of this region's energy goes to the oscillator of its note (playNotes); the
            // region keeps the rest
            const float f = focus * pAmt[i];
            const int lo = bounds_[i], hi = bounds_[i + 1];
            float regionGain = 1.0f;
            if (purity != 0.0f) {
                // Purity weighs whole regions: cutting a tone down to its main lobe would truncate its
                // sidelobes, and with this short synthesis window that comes back as broadband smear
                const float g = pPure[i] * gTone + (1.0f - pPure[i]) * gNoise;
                for (int b = lo; b < hi; ++b) inGain_[b] *= g;
            }
            if (f > 0.0f && nNotes_ > 0) {
                float e = 0.0f;
                for (int b = lo; b < hi; ++b) e += pw_[b];
                // f > 0: it was pulled (amt > 0), to pTc unless the glide is still on its way
                const float c = glided ? 1200.0f * fast::log2(std::max(pk.tbin, 0.5f)) + centsBin : pTc[i];
                noteE_[nearestNote(c)] += f * e;
                regionGain = std::sqrt(1.0f - f);
            }
            pRg[i] = regionGain;
            pFoc[i] = f;
        }

        // 5: the offsets wrapped, their sin and cos
        i = turning ? 0 : nCur;
#ifdef VEYA_NEON
        for (; i + 4 <= nCur; i += 4) {
            const float32x4_t o = fast::wrapPi_4(vld1q_f32(pOff + i));
            vst1q_f32(pOff + i, o);
            float32x4_t sv, cv;
            fast::sincos_4(o, sv, cv);
            vst1q_f32(pS + i, sv);
            vst1q_f32(pC + i, cv);
        }
#endif
        for (; i < nCur; ++i) {
            pOff[i] = wrapPi(pOff[i]);
            fast::sincos(pOff[i], pS[i], pC[i]);
        }
        if (!turning)
            for (i = 0; i < nCur; ++i) {
                pS[i] = 0.0f;
                pC[i] = 1.0f;
            }

        // 6: move the regions (a plain copy when one stays where it is, unturned and unfocused)
        for (i = 0; i < nCur; ++i) {
            Peak& pk = cur_[i];
            const int k = pk.bin, lo = bounds_[i], hi = bounds_[i + 1];
            pk.off = pOff[i];
            const int shift = fast::roundInt(pk.dbin);
            if (shift != 0 && ticks_ < kMaxTicks) {
                tickF_[ticks_] = k;
                tickT_[ticks_] = k + shift;
                ++ticks_;
            }
            if (shift == 0 && pOff[i] == 0.0f && pFoc[i] <= 0.0f && !gtab) {
                std::memcpy(Y_ + 2 * lo, X_ + 2 * lo, sizeof(float) * 2 * size_t(hi - lo));
                continue;
            }
            const int from = std::max(lo, 1 - shift), to = std::min(hi, K - shift);
            addTurned(Y_, X_, gtab, pRg[i], pC[i], pS[i], from, to, shift);
        }
    }
    if (nCur == 0 && purity != 0.0f)  // no peaks: all noise
        for (int b = 1; b < top; ++b) inGain_[b] *= std::min(1.0f, 1.0f - purity);
    if (nCur == 0) {  // nothing to move: pass it on
        if (gtab)
            for (int b = 1; b < top; ++b) {
                Y_[2 * b] = X_[2 * b] * gtab[b];
                Y_[2 * b + 1] = X_[2 * b + 1] * gtab[b];
            }
        else
            std::memcpy(Y_ + 2, X_ + 2, sizeof(float) * 2 * size_t(top - 1));
    }
    // above top: unchanged, or moved as one block by the warp's move at top; added, since warped
    // regions from below may have landed there
    if (wt) {
        const float ft = float(top);
        const int shiftTop = fast::roundInt(ft * fast::exp2(wt->ratioAt(fast::log2(ft) + uBin)) - ft);
        offTop_ = wrapPi(offTop_ + expectStep_ * float(shiftTop));
        float cr, ci;
        fast::sincos(offTop_, ci, cr);
        addTurned(Y_, X_, gtab, 1.0f, cr, ci, std::max(top, 1 - shiftTop), std::min(K, K - shiftTop), shiftTop);
    } else if (gtab) {
        for (int b = top; b < K; ++b) {
            Y_[2 * b] += X_[2 * b] * gtab[b];
            Y_[2 * b + 1] += X_[2 * b + 1] * gtab[b];
        }
    } else {
        for (int b = 2 * top; b < 2 * K; ++b) Y_[b] += X_[b];
    }
    Y_[0] = X_[0];  // DC and Nyquist pass unchanged
    Y_[1] = X_[1];
    PROF_MARK(3);
    if (s.time != 0.0f || s.energy != 0.0f) shape(s, loud);
    lastPeaks_ = nCur;
    lastMoved_ = moved;
    if (viewing_ && (frames_ & 1u) == 0) publishView();
    std::swap(cur_, prev_);
    nPrev_ = nCur;
    PROF_MARK(4);
    // ---- synthesis ----
    fft_.inverse(Y_, buf_);
    const int L = 2 * F_;
    // acc_ held the samples [T - H - 2F, T - H); the first H were played: move on by one hop
    std::memmove(acc_, acc_ + H_, sizeof(float) * (L - H_));
    std::memset(acc_ + L - H_, 0, sizeof(float) * H_);
    const float* y = buf_ + kN - L;
    for (int m = 0; m < L; ++m) acc_[m] += y[m] * ws_[m];
    std::memcpy(outq_, acc_, sizeof(float) * H_);  // finished: [T - 2F, T - 2F + H)
    PROF_MARK(5);
    playNotes(s);  // Focus tones for the same hop
    if (notesOn_)
        for (int m = 0; m < H_; ++m) outq_[m] += noteBuf_[m];
    PROF_MARK(6);
#ifdef VEYA_PROFILE
    gProf[7] += 1;
#endif
}

}  // namespace veya
