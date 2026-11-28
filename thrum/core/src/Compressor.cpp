#include "thrum/Compressor.h"

#include <algorithm>
#include <cmath>

namespace thrum {

namespace {

constexpr float kDbPerLog2Amp = 6.0205999f;   // 20 * log10(2)
constexpr float kDbPerLog2Pow = 3.0103000f;   // 10 * log10(2)
constexpr float kThirdOctave = 1.2599210f;    // 2^(1/3)
constexpr float kPi = 3.14159265f;

float dbToLin(float db) { return std::pow(10.0f, db / 20.0f); }

// per-tick one-pole coefficient for a time constant in seconds
float tickCoef(float tickSeconds, float tau) { return std::exp(-tickSeconds / std::max(tau, 1e-5f)); }

// The static curve on four lanes (see gainReduction for the scalar version).
inline F4 reduction(F4 over, float slope, float knee, float range) {
    F4 gr;
    if (knee < 0.01f) {
        gr = vmax(over, splat(0.0f)) * splat(slope);
    } else {
        const float h = 0.5f * knee;
        const F4 t = vmin(vmax(over + splat(h), splat(0.0f)), splat(knee));
        const F4 quad = t * t * splat(slope / (2.0f * knee));
        gr = select(over > splat(h), over * splat(slope), quad);
    }
    return vmin(gr, splat(range));
}

inline F4 linkPeak(F4 x, Link mode) {
    switch (mode) {
        case Link::FrontRear: return vmax(x, swapPairs(x));
        case Link::LeftRight: return vmax(x, swapHalves(x));
        case Link::All: {
            const F4 t = vmax(x, swapPairs(x));
            return vmax(t, swapHalves(t));
        }
        default: return x;
    }
}

inline F4 linkPower(F4 x, Link mode) {
    switch (mode) {
        case Link::FrontRear: return (x + swapPairs(x)) * splat(0.5f);
        case Link::LeftRight: return (x + swapHalves(x)) * splat(0.5f);
        case Link::All: {
            const F4 t = x + swapPairs(x);
            return (t + swapHalves(t)) * splat(0.25f);
        }
        default: return x;
    }
}

// One LR4 split over a tick. Stage A runs one sample ahead of stage B, so the two recursions are
// independent within each iteration.
inline void runSplit(Split& s, const SvfCoefs& c, const F4* x, F4* lo, F4* hi, int m) {
    F4 bp, unused;
    F4 lp1 = s.a.tick(x[0], c, bp);
    F4 ap = x[0] - c.twoK * bp;
    for (int i = 0; i + 1 < m; ++i) {
        F4 bpNext;
        const F4 lp1Next = s.a.tick(x[i + 1], c, bpNext);
        const F4 l = s.b.tick(lp1, c, unused);
        lo[i] = l;
        hi[i] = ap - l;
        lp1 = lp1Next;
        ap = x[i + 1] - c.twoK * bpNext;
    }
    const F4 l = s.b.tick(lp1, c, unused);
    lo[m - 1] = l;
    hi[m - 1] = ap - l;
}

inline float maxLane(F4 x) {
    const F4 t = vmax(x, swapPairs(x));
    return lane(vmax(t, swapHalves(t)), 0);
}

}  // namespace

void SvfCoefs::set(float freq, float sampleRate) {
    const float k = 1.41421356f;
    const float g = std::tan(kPi * freq / sampleRate);
    const float a1v = 1.0f / (1.0f + g * (g + k));
    a1 = splat(a1v);
    a2 = splat(g * a1v);
    this->g = splat(g);
    twoK = splat(2.0f * k);
}

float Compressor::gainReduction(float over, float ratio, float knee, float range) {
    const float slope = ratio >= 100.0f ? 1.0f : 1.0f - 1.0f / std::max(ratio, 1.0f);
    float gr;
    if (knee < 0.01f) {
        gr = std::max(over, 0.0f) * slope;
    } else {
        const float h = 0.5f * knee;
        if (over > h) {
            gr = over * slope;
        } else {
            const float t = std::min(std::max(over + h, 0.0f), knee);
            gr = slope * t * t / (2.0f * knee);
        }
    }
    return std::min(gr, range);
}

void Compressor::prepare(float sampleRate) {
    sr_ = sampleRate;
    tick_ = std::clamp(int(std::lround(sampleRate / kTickHz)), 1, kMaxTick);
    invTick_ = 1.0f / float(tick_);
    const float tickSec = float(tick_) / sr_;
    rmsCoef_ = 1.0f - tickCoef(tickSec, 0.005f);
    xoverCoef_ = tickCoef(tickSec, 0.02f);
    slowAtk_ = tickCoef(tickSec, 0.3f);
    glideCoef_ = 1.0f - tickCoef(tickSec, 0.015f);
    for (auto& b : b_) b.atkMs = b.relMs = -1.0f;  // recompute for this rate
    ioDb_ = -1000.0f;
    glideFresh_ = bypassFresh_ = true;
    reset();
    set(s_);
}

void Compressor::reset() {
    audio_.reset();
    keyBank_.reset();
    for (auto& b : b_) {
        b.peak = b.sumSq = b.power = b.gr = b.grSlow = splat(0.0f);
        b.g = b.inc = b.target = splat(0.0f);  // the first tick fades in
        b.grCv = b.grCvInc = 0.0f;
    }
    xoverFresh_ = true;
    meters_ = Meters{};
    inPk_ = outPk_ = splat(0.0f);
}

void Compressor::set(const Settings& in) {
    Settings s = in;
    s.bands = std::clamp(s.bands, 2, kMaxBands);
    s.mix = std::clamp(s.mix, 0.0f, 1.0f);
    s.linkAmount = std::clamp(s.linkAmount, 0.0f, 1.0f);
    s.kneeDb = std::clamp(s.kneeDb, 0.0f, 24.0f);
    s.rangeDb = std::clamp(s.rangeDb, 0.0f, 96.0f);
    s.autoRelease = std::clamp(s.autoRelease, 0.0f, 1.0f);

    // crossovers: in range, in order, at least a third of an octave apart (only the ones in use)
    const int used = s.bands - 1;
    const float fMax = std::min(16000.0f, 0.45f * sr_);
    for (int i = 0; i < used; ++i) s.xover[size_t(i)] = std::clamp(s.xover[size_t(i)], 30.0f, fMax);
    for (int i = 1; i < used; ++i)
        s.xover[size_t(i)] = std::max(s.xover[size_t(i)], s.xover[size_t(i - 1)] * kThirdOctave);
    if (s.xover[size_t(used - 1)] > fMax) {
        s.xover[size_t(used - 1)] = fMax;
        for (int i = used - 2; i >= 0; --i)
            s.xover[size_t(i)] = std::min(s.xover[size_t(i)], s.xover[size_t(i + 1)] / kThirdOctave);
    }

    if (s.bands != activeBands_) {
        activeBands_ = s.bands;
        audio_.reset();
        keyBank_.reset();
        xoverFresh_ = true;
    }
    for (int i = 0; i < 3; ++i) xTarget_[size_t(i)] = s.xover[size_t(i)];

    const float tickSec = float(tick_) / sr_;
    anySolo_ = false;
    for (int k = 0; k < s.bands; ++k) {
        auto& bs = s.band[size_t(k)];
        auto& b = b_[size_t(k)];
        bs.ratio = std::max(bs.ratio, 1.0f);
        b.thr = bs.thresholdDb + s.thresholdOffsetDb;
        b.slope = bs.ratio >= 100.0f ? 1.0f : 1.0f - 1.0f / bs.ratio;
        b.makeup = bs.makeupDb;
        if (bs.attackMs != b.atkMs) {  // exp only when the time changed
            b.atkMs = bs.attackMs;
            b.atk = tickCoef(tickSec, std::max(bs.attackMs, 0.05f) * 0.001f);
        }
        if (bs.releaseMs != b.relMs || s.autoRelease != b.autoFor) {
            b.relMs = bs.releaseMs;
            b.autoFor = s.autoRelease;
            const float relS = std::max(bs.releaseMs, 1.0f) * 0.001f;
            b.rel = tickCoef(tickSec, relS);
            b.relFast = tickCoef(tickSec, relS / (1.0f + 5.0f * s.autoRelease));
        }
        b.range = std::min(std::clamp(bs.rangeDb, 0.0f, 96.0f), s.rangeDb);
        b.lift = std::clamp(bs.liftDb, 0.0f, 24.0f);
        anySolo_ = anySolo_ || bs.solo;
    }
    if (s.inputDb + s.outputDb != ioDb_) {
        ioDb_ = s.inputDb + s.outputDb;
        io_ = dbToLin(ioDb_);
    }
    s_ = s;
}

void Compressor::clearPeaks() {
    meters_.inPeak.fill(0.0f);
    meters_.outPeak.fill(0.0f);
    for (auto& b : meters_.grMaxDb) b.fill(0.0f);
}

void Compressor::updateXovers(int m) {
    const int used = activeBands_ - 1;
    const float c = m == tick_ ? xoverCoef_ : std::pow(xoverCoef_, float(m) * invTick_);
    for (int i = 0; i < used; ++i) {
        float& now = xNow_[size_t(i)];
        const float target = xTarget_[size_t(i)];
        now = xoverFresh_ ? target : target + c * (now - target);
        if (xoverFresh_ || std::fabs(now - xSet_[size_t(i)]) > 1e-4f * xSet_[size_t(i)]) {
            xc_[size_t(i)].set(now, sr_);
            xSet_[size_t(i)] = now;
        }
    }
    xoverFresh_ = false;
}

void Compressor::control(int m) {
    const bool full = m == tick_;
    const float frac = float(m) * invTick_;
    const float invM = 1.0f / float(m);
    const float rmsC = full ? rmsCoef_ : 1.0f - std::pow(1.0f - rmsCoef_, frac);
    const bool rms = s_.detect == Detect::Rms;
    const bool linked = s_.link != Link::Independent && s_.linkAmount > 0.0f;
    const bool blend = linked && s_.linkAmount < 1.0f;
    const F4 inDb = splat(s_.inputDb);

    // hand-set values glide (~15 ms) toward their settings
    const float gc = glideFresh_ ? 1.0f : full ? glideCoef_ : 1.0f - std::pow(1.0f - glideCoef_, frac);
    auto glide = [gc](float& x, float target) {
        x += gc * (target - x);
        if (std::fabs(target - x) < 1e-5f) x = target;
    };
    glideFresh_ = false;
    glide(ioS_, io_);
    glide(mixS_, s_.mix);

    for (int k = 0; k < activeBands_; ++k) {
        auto& b = b_[size_t(k)];
        const auto& bs = s_.band[size_t(k)];

        // level, per lane and linked
        F4 own, shared;
        if (rms) {
            b.power = b.power + splat(rmsC) * (b.sumSq * splat(invM) - b.power);
            const F4 floor = splat(1e-12f);
            own = log2f4(vmax(b.power, floor)) * splat(kDbPerLog2Pow);
            if (linked) shared = log2f4(vmax(linkPower(b.power, s_.link), floor)) * splat(kDbPerLog2Pow);
        } else {
            const F4 floor = splat(1e-6f);
            own = log2f4(vmax(b.peak, floor)) * splat(kDbPerLog2Amp);
            if (linked) shared = log2f4(vmax(linkPeak(b.peak, s_.link), floor)) * splat(kDbPerLog2Amp);
        }

        meters_.levelDb[size_t(k)] = maxLane((linked && !blend ? shared : own) + inDb);

        // static curve: reduction above threshold, lift below it (the same ratio in reverse)
        const F4 thr = splat(b.thr);
        auto curve = [&](F4 over) {
            F4 r = reduction(over, b.slope, s_.kneeDb, b.range);
            if (b.lift > 0.0f) r = r - reduction(splat(0.0f) - over, b.slope, s_.kneeDb, b.lift);
            return r;
        };
        F4 gr;
        if (!linked) {
            gr = curve(own + inDb - thr);
        } else if (!blend) {
            gr = curve(shared + inDb - thr);
        } else {
            const F4 a = curve(own + inDb - thr);
            const F4 z = curve(shared + inDb - thr);
            gr = mla(a, z - a, splat(s_.linkAmount));
        }

        // attack / release (dB). Rising = more reduction or less lift: attack; falling: release.
        float atk = b.atk, rel = b.rel, relF = b.relFast, slowA = slowAtk_;
        if (!full) {
            atk = std::pow(atk, frac);
            rel = std::pow(rel, frac);
            relF = std::pow(relF, frac);
            slowA = std::pow(slowA, frac);
        }
        F4 grNow;
        if (s_.autoRelease <= 0.0f) {
            const F4 coef = select(gr > b.gr, splat(atk), splat(rel));
            b.gr = mla(gr, coef, b.gr - gr);
            b.grSlow = b.gr;
            grNow = b.gr;
        } else {
            // two stages: a fast one (set attack, quick release) and a slow one (~300 ms attack,
            // the set release). Short peaks only lift the fast stage and let go quickly; sustained
            // reduction builds the slow stage, which then holds the release to the set time.
            const F4 cf = select(gr > b.gr, splat(atk), splat(relF));
            b.gr = mla(gr, cf, b.gr - gr);
            const F4 cs = select(gr > b.grSlow, splat(slowA), splat(rel));
            b.grSlow = mla(gr, cs, b.grSlow - gr);
            grNow = vmax(b.gr, b.grSlow);
        }

        // gain: makeup, mix, band bypass, solo, in/out gain (all gliding)
        glide(b.mkS, b.makeup);
        glide(b.muteS, anySolo_ && !bs.solo ? 0.0f : 1.0f);
        glide(b.bypS, bs.bypass ? 1.0f : 0.0f);
        const F4 lin = exp2f4((splat(b.mkS) - grNow) * splat(1.0f / kDbPerLog2Amp));
        const F4 wet = mla(splat(1.0f - mixS_), lin, splat(mixS_));  // mix * lin + (1 - mix)
        const F4 band = mla(wet, splat(1.0f) - wet, splat(b.bypS));    // bypass blends to unity
        const F4 target = band * splat(ioS_ * b.muteS);
        b.target = target;
        b.inc = (target - b.g) * splat(invM);

        // meters and GR CV
        F4 shown = bs.bypass ? splat(0.0f) : vmax(grNow, splat(0.0f));
        meters_.liftDb[size_t(k)] = bs.bypass ? 0.0f : maxLane(vmax(splat(0.0f) - grNow, splat(0.0f)));
        float t[4];
        store(t, shown);
        for (int l = 0; l < kLanes; ++l) {
            meters_.grDb[size_t(k)][size_t(l)] = t[l];
            auto& mx = meters_.grMaxDb[size_t(k)][size_t(l)];
            mx = std::max(mx, t[l]);
        }
        const float cv = std::min(maxLane(shown) * (1.0f / kGrFullScaleDb), 1.0f);
        b.grCvInc = (cv - b.grCv) * invM;
    }
}

// The crossover for B bands over one tick: x -> t0..t(B-1), in place where it can (t0..t3 may be
// the same buffers the splits read from, as each sample is read before it is written).
template <int B>
void Compressor::split(Bank& bank, const F4* x, int m, F4* t0, F4* t1, F4* t2, F4* t3) {
    // a local copy: written through a reference, the states could alias the band buffers, and the
    // compiler would reload them on every sample (+15 % CPU)
    Bank bk = bank;
    if constexpr (B == 2) {
        runSplit(bk.s1, xc_[0], x, t0, t1, m);
        (void)t2;
        (void)t3;
    } else if constexpr (B == 3) {
        runSplit(bk.s1, xc_[0], x, t0, t2, m);  // low -> t0, high -> t2
        const SvfCoefs& c = xc_[1];
        for (int i = 0; i < m; ++i) {
            const F4 lo = t0[i], hi = t2[i];
            t0[i] = bk.apA.allpass(lo, c);    // band 1: low, phase-matched to X2
            bk.s2.tick(hi, c, t1[i], t2[i]);  // bands 2, 3
        }
        (void)t3;
    } else {
        runSplit(bk.s2, xc_[1], x, t0, t2, m);
        const SvfCoefs &c0 = xc_[0], &c2 = xc_[2];
        for (int i = 0; i < m; ++i) {
            const F4 lo = t0[i], hi = t2[i];
            t0[i] = bk.apA.allpass(lo, c2);   // lower pair, phase-matched to X3
            t2[i] = bk.apB.allpass(hi, c0);   // upper pair, phase-matched to X1
        }
        for (int i = 0; i < m; ++i) {
            const F4 lo = t0[i], hi = t2[i];
            bk.s1.tick(lo, c0, t0[i], t1[i]);
            bk.s3.tick(hi, c2, t2[i], t3[i]);
        }
    }
    bank = bk;
}

template <int B, bool Rms>
void Compressor::runTick(float* const* ch, int off, int m, float* const* gr) {
    updateXovers(m);

    // pass 1, stage by stage over the tick: each loop runs two independent recursions side by side
    // (or a split's two stages one sample apart), so the NEON pipeline is not left waiting on one
    // filter's multiply-add chain.
    F4* x = xbuf_.data();
    F4* t0 = buf_[0].data();
    F4* t1 = buf_[1].data();
    F4* t2 = buf_[2].data();
    F4* t3 = buf_[3].data();
    F4 inPk = inPk_;
    int j = 0;
    for (; j + 4 <= m; j += 4) {
        F4 r0 = load(ch[0] + off + j), r1 = load(ch[1] + off + j);
        F4 r2 = load(ch[2] + off + j), r3 = load(ch[3] + off + j);
        transpose(r0, r1, r2, r3);
        x[j] = r0;
        x[j + 1] = r1;
        x[j + 2] = r2;
        x[j + 3] = r3;
        inPk = vmax(vmax(inPk, vmax(vabs(r0), vabs(r1))), vmax(vabs(r2), vabs(r3)));
    }
    for (; j < m; ++j) {
        const float f[4] = { ch[0][off + j], ch[1][off + j], ch[2][off + j], ch[3][off + j] };
        x[j] = load(f);
        inPk = vmax(inPk, vabs(x[j]));
    }
    inPk_ = inPk;

    split<B>(audio_, x, m, t0, t1, t2, t3);

    // the key: the same crossover on its own states; the detectors listen to it instead
    if (key_) {
        F4* kx = kxbuf_.data();
        for (int i = 0; i < m; ++i) kx[i] = splat(key_[off + i]);
        split<B>(keyBank_, kx, m, kbuf_[0].data(), kbuf_[1].data(), kbuf_[2].data(), kbuf_[3].data());
    }

    // level catch
    for (int k = 0; k < B; ++k) {
        const F4* band = (key_ ? kbuf_ : buf_)[size_t(k)].data();
        F4 a = splat(0.0f), z = splat(0.0f);
        int i = 0;
        for (; i + 2 <= m; i += 2) {
            if constexpr (Rms) {
                a = mla(a, band[i], band[i]);
                z = mla(z, band[i + 1], band[i + 1]);
            } else {
                a = vmax(a, vabs(band[i]));
                z = vmax(z, vabs(band[i + 1]));
            }
        }
        if (i < m) {
            if constexpr (Rms) a = mla(a, band[i], band[i]);
            else a = vmax(a, vabs(band[i]));
        }
        if constexpr (Rms) b_[size_t(k)].sumSq = a + z;
        else b_[size_t(k)].peak = vmax(a, z);
    }

    control(m);

    // pass 2: gains and sum
    F4 g[B], inc[B];
    for (int k = 0; k < B; ++k) {
        g[k] = b_[size_t(k)].g;
        inc[k] = b_[size_t(k)].inc;
    }
    F4 outPk = outPk_;
    // global bypass crossfade toward the dry input (only while it moves or is partly on)
    const float bypA = bypassS_;
    {
        const float target = s_.bypass ? 1.0f : 0.0f;
        const float gc = m == tick_ ? glideCoef_ : 1.0f - std::pow(1.0f - glideCoef_, float(m) * invTick_);
        bypassS_ += gc * (target - bypassS_);
        if (std::fabs(target - bypassS_) < 1e-4f) bypassS_ = target;
    }
    const bool fading = bypA > 0.0f || bypassS_ > 0.0f;
    F4 byp = splat(bypA);
    const F4 bypInc = splat((bypassS_ - bypA) / float(m));
    auto mixOne = [&](int jj) {
        F4 y = buf_[0][size_t(jj)] * g[0];
        g[0] += inc[0];
        for (int k = 1; k < B; ++k) {
            y = mla(y, buf_[size_t(k)][size_t(jj)], g[k]);
            g[k] += inc[k];
        }
        if (fading) {
            y = mla(y, x[jj] - y, byp);
            byp += bypInc;
        }
        outPk = vmax(outPk, vabs(y));
        return y;
    };
    j = 0;
    for (; j + 4 <= m; j += 4) {
        F4 r0 = mixOne(j), r1 = mixOne(j + 1), r2 = mixOne(j + 2), r3 = mixOne(j + 3);
        transpose(r0, r1, r2, r3);
        store(ch[0] + off + j, r0);
        store(ch[1] + off + j, r1);
        store(ch[2] + off + j, r2);
        store(ch[3] + off + j, r3);
    }
    for (; j < m; ++j) {
        float f[4];
        store(f, mixOne(j));
        for (int c = 0; c < kLanes; ++c) ch[c][off + j] = f[c];
    }
    outPk_ = outPk;
    for (int k = 0; k < B; ++k) b_[size_t(k)].g = b_[size_t(k)].target;  // no drift

    // GR CV ramps
    if (gr) {
        for (int k = 0; k < B; ++k) {
            auto& b = b_[size_t(k)];
            if (gr[k]) {
                float v = b.grCv;
                for (int i = 0; i < m; ++i) {
                    v += b.grCvInc;
                    gr[k][off + i] = v;
                }
            }
            b.grCv += b.grCvInc * float(m);
        }
    } else {
        for (int k = 0; k < B; ++k) b_[size_t(k)].grCv += b_[size_t(k)].grCvInc * float(m);
    }
}

void Compressor::process(float* const* ch, int n, float* const* gr, const float* key) {
    key_ = key;
    if (key && !keyWasOn_) keyBank_.reset();  // a key just patched starts from rest
    keyWasOn_ = key != nullptr;
    if (bypassFresh_) {  // a recalled bypass starts bypassed, without a fade
        bypassS_ = s_.bypass ? 1.0f : 0.0f;
        bypassFresh_ = false;
    }
    if (s_.bypass && bypassS_ >= 1.0f) {  // fully faded out: nothing to compute
        wasBypassed_ = true;
        if (gr)
            for (int k = 0; k < kMaxBands; ++k)
                if (gr[k]) std::fill(gr[k], gr[k] + n, 0.0f);
        return;
    }
    if (wasBypassed_) {
        reset();
        wasBypassed_ = false;
    }
    for (int off = 0; off < n;) {
        const int m = std::min(tick_, n - off);
        const bool rms = s_.detect == Detect::Rms;
        switch (activeBands_) {
            case 2: rms ? runTick<2, true>(ch, off, m, gr) : runTick<2, false>(ch, off, m, gr); break;
            case 3: rms ? runTick<3, true>(ch, off, m, gr) : runTick<3, false>(ch, off, m, gr); break;
            default: rms ? runTick<4, true>(ch, off, m, gr) : runTick<4, false>(ch, off, m, gr); break;
        }
        off += m;
    }
    // unused GR outputs stay at 0
    if (gr)
        for (int k = activeBands_; k < kMaxBands; ++k)
            if (gr[k]) std::fill(gr[k], gr[k] + n, 0.0f);
    float t[4];
    store(t, inPk_);
    for (int l = 0; l < kLanes; ++l) meters_.inPeak[size_t(l)] = std::max(meters_.inPeak[size_t(l)], t[l]);
    store(t, outPk_);
    for (int l = 0; l < kLanes; ++l) meters_.outPeak[size_t(l)] = std::max(meters_.outPeak[size_t(l)], t[l]);
    inPk_ = outPk_ = splat(0.0f);
}

}  // namespace thrum
