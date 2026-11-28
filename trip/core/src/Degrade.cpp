#include "trip/Degrade.h"

#include <algorithm>
#include <cmath>

namespace trip {

namespace {

constexpr float kPiF = 3.14159265358979f;
// band edges in Hz (about the Bark scale), the last one is Nyquist
constexpr float kEdgesHz[Degrade::kBands + 1] = { 0,    100,  200,  300,  400,  510,  630,  770,  920,
                                                  1080, 1270, 1480, 1720, 2000, 2320, 2700, 3150, 3700,
                                                  4400, 5300, 6400, 7700, 9500, 12000, 15500, 24000 };
constexpr int kRateFactor[5] = { 1, 2, 3, 4, 6 };     // 48k / 24k / 16k / 12k / 8k
constexpr int kConcealFrames = 8;                     // a lost burst goes silent after this many frames

}  // namespace

Degrade::Degrade() {
    window_.resize(kN);
    for (int k = 0; k < kN; ++k) window_[size_t(k)] = std::sin(kPiF * (float(k) + 0.5f) / float(kN));
    twiddle_.resize(kN / 2);
    for (int k = 0; k < kN / 2; ++k)
        twiddle_[size_t(k)] = std::polar(1.0f, -2.0f * kPiF * float(k) / float(kN));
    bitrev_.resize(kN);
    int bits = 0;
    while ((1 << bits) < kN) ++bits;
    for (int k = 0; k < kN; ++k) {
        int r = 0;
        for (int b = 0; b < bits; ++b)
            if (k & (1 << b)) r |= 1 << (bits - 1 - b);
        bitrev_[size_t(k)] = r;
    }
    for (int c = 0; c < kChannels; ++c) {
        in_[size_t(c)].assign(kN, 0.0f);
        acc_[size_t(c)].assign(kN, 0.0f);
        ready_[size_t(c)].assign(kHop, 0.0f);
        dry_[size_t(c)].assign(kN, 0.0f);
    }
    work_.assign(kN, cfloat());
    phasors_.resize(256);
    for (int k = 0; k < 256; ++k) phasors_[size_t(k)] = std::polar(1.0f, 2.0f * kPiF * float(k) / 256.0f);
    for (auto& h : hist_) h.assign(kHist, 0.0f);
    for (auto& pair : spec_)
        for (auto& v : pair) v.assign(kBins, cfloat());
    for (auto& pair : last_)
        for (auto& v : pair) v.assign(kBins, cfloat());
    prepare(48000.0f);
}

void Degrade::prepare(float sampleRate, uint32_t seed) {
    sampleRate_ = sampleRate;
    rng_.seed(seed * 2246822519u + 3u);
    const float binHz = sampleRate_ / float(kN);
    for (int b = 0; b <= kBands; ++b)
        bandEdge_[size_t(b)] = std::min(kBins, int(std::lround(kEdgesHz[b] / binHz)));
    bandEdge_[kBands] = kBins;
    for (int b = 1; b <= kBands; ++b)  // every band at least one bin wide
        bandEdge_[size_t(b)] = std::max(bandEdge_[size_t(b)], bandEdge_[size_t(b - 1)] + 1);
    bandEdge_[kBands] = kBins;
}

// ---------------------------------------------------------------- FFT (radix 2, in place)

void Degrade::fft(cfloat* x, bool inverse) {
    for (int k = 0; k < kN; ++k)
        if (k < bitrev_[size_t(k)]) std::swap(x[k], x[bitrev_[size_t(k)]]);
    for (int len = 2; len <= kN; len <<= 1) {
        const int half = len / 2, step = kN / len;
        for (int i = 0; i < kN; i += len) {
            for (int j = 0; j < half; ++j) {
                cfloat w = twiddle_[size_t(j * step)];
                if (inverse) w = std::conj(w);
                const cfloat a = x[i + j], b = x[i + j + half] * w;
                x[i + j] = a + b;
                x[i + j + half] = a - b;
            }
        }
    }
    if (inverse) {
        const float s = 1.0f / float(kN);
        for (int k = 0; k < kN; ++k) x[k] *= s;
    }
}

// ---------------------------------------------------------------- codec

// One spectrum (bins 0..N/2): cut above the bandwidth, drop bands far below the loudest one,
// quantise each bin's magnitude in steps of its band's RMS times quant (phase kept).
void Degrade::codec(cfloat* spec, float bandwidthHz, float rangeDb, float quant, float tiles, int* hold) {
    const float binHz = sampleRate_ / float(kN);
    const int cut = std::clamp(int(bandwidthHz / binHz), 1, kBins);
    for (int k = cut; k < kBins; ++k) spec[k] = cfloat();

    float energy[kBands];
    float maxE = 0.0f;
    for (int b = 0; b < kBands; ++b) {
        float e = 0.0f;
        for (int k = bandEdge_[size_t(b)]; k < std::min(cut, bandEdge_[size_t(b + 1)]); ++k) e += std::norm(spec[k]);
        energy[b] = e;
        maxE = std::max(maxE, e);
    }
    const float floorE = maxE * std::pow(10.0f, -rangeDb / 10.0f);
    const int above2k = int(2000.0f / binHz);
    for (int b = 0; b < kBands; ++b) {
        const int k0 = bandEdge_[size_t(b)], k1 = std::min(cut, bandEdge_[size_t(b + 1)]);
        if (k0 >= k1) continue;
        // a dropped band stays out for a while: tiles, not flicker
        bool off = hold[b] > 0;
        if (off) {
            --hold[b];
        } else if (energy[b] <= floorE * (0.5f + rng_.uniform()) ||
                   (k0 >= above2k && rng_.uniform() < tiles)) {
            off = true;
            hold[b] = 1 + int(rng_.uniform() * (2.0f + 300.0f * tiles));  // 2..15 frames at full CODEC
        }
        if (off) {
            for (int k = k0; k < k1; ++k) spec[k] = cfloat();
            continue;
        }
        if (quant <= 0.0f) continue;
        const float step = std::sqrt(energy[b] / float(k1 - k0)) * quant;
        for (int k = k0; k < k1; ++k) {
            const float mag = std::abs(spec[k]);
            const float q = std::floor(mag / step + 0.5f) * step;
            spec[k] = q > 0.0f ? spec[k] * (q / mag) : cfloat();
        }
    }
}

// The splishing of a starved decoder: above ~600 Hz, some bins get a new phase and a wobbling
// level each frame, and now and then a band blinks out.
void Degrade::water(cfloat* spec, float amount) {
    if (amount <= 0.0f) return;
    const float binHz = sampleRate_ / float(kN);
    const int k0 = int(600.0f / binHz);
    for (int b = 0; b < kBands; ++b) {
        const int a = std::max(k0, bandEdge_[size_t(b)]), e = bandEdge_[size_t(b + 1)];
        if (a >= e) continue;
        if (rng_.uniform() < 0.2f * amount) {  // this band blinks: down 12-30 dB for this frame
            const float g = std::pow(10.0f, -(12.0f + 18.0f * rng_.uniform()) / 20.0f);
            for (int k = a; k < e; ++k) spec[k] *= g;
            continue;
        }
        for (int k = a; k < e; ++k) {
            if (rng_.uniform() >= 0.6f * amount) continue;
            const float wobble = std::max(0.0f, 1.0f + amount * 1.2f * (rng_.uniform() - 0.5f));
            spec[k] = std::abs(spec[k]) * wobble * phasors_[rng_.next() & 255u];
        }
    }
}

// Concealment as decoders do it: the last good spectrum's magnitudes with new random phases.
void Degrade::scramble(cfloat* spec, const cfloat* from, float gain) {
    for (int k = 0; k < kBins; ++k) spec[k] = std::abs(from[k]) * gain * phasors_[rng_.next() & 255u];
}

// The jitter buffer running dry, at a hop. Stutters from LOSS 0.2, spectral freezes from 0.35,
// stuck-buffer tones from 0.5; all more often the higher it goes, one at a time.
void Degrade::maybeGlitch(float loss) {
    if (loopLeft_ > 0 || freezeLeft_ > 0) return;
    const float st = std::clamp((loss - 0.2f) / 0.8f, 0.0f, 1.0f);
    const float fr = std::clamp((loss - 0.35f) / 0.65f, 0.0f, 1.0f);
    const float tn = std::clamp((loss - 0.5f) / 0.5f, 0.0f, 1.0f);
    const float sr = sampleRate_, framesPerSec = sr / float(kHop);
    if (rng_.uniform() < 0.012f * fr * fr) {  // spectral freeze: up to ~1 a second at full LOSS
        freezeTotal_ = freezeLeft_ = std::max(2, int(framesPerSec * (0.3f + 1.7f * rng_.uniform())));
        freezeCut0_ = 3000.0f + 7000.0f * rng_.uniform();
        freezeCut1_ = std::clamp(freezeCut0_ * (0.3f + 1.7f * rng_.uniform()), 500.0f, 16000.0f);
        ++glitches_;
        return;
    }
    if (rng_.uniform() < 0.008f * tn) {  // stuck buffer: a tiny loop rings as a tone over a dropout
        loopLen_ = 12 + int(rng_.next() % 84u);  // 0.25-2 ms: 500 Hz - 4 kHz
        loopLeft_ = int(sr * (0.1f + 0.7f * rng_.uniform()));
        loopHard_ = true;
        loopGain_ = 0.3f;  // under the sound, as in a real dropout
        loopTone_ = true;
    } else if (rng_.uniform() < 0.035f * st) {  // stutter: up to ~3 a second
        loopLen_ = int(sr * (0.008f + 0.032f * rng_.uniform()));
        loopLeft_ = loopLen_ * (2 + int(rng_.next() % 7u));
        loopHard_ = loss > 0.6f;
        loopGain_ = 1.0f;
        loopTone_ = false;
    } else {
        return;
    }
    loopStart_ = (histPos_ - loopLen_ + kHist) % kHist;  // the last loopLen_ samples
    loopPos_ = 0;
    ++glitches_;
}

// ---------------------------------------------------------------- one hop

void Degrade::frame() {
    const float c = std::clamp(settings_.codec, 0.0f, 1.0f);
    const float l = std::clamp(settings_.loss, 0.0f, 1.0f);

    // analysis: each pair as one complex FFT, mid in the real part, side in the imaginary part
    for (int p = 0; p < 2; ++p) {
        const float* L = in_[size_t(2 * p)].data();
        const float* R = in_[size_t(2 * p + 1)].data();
        for (int k = 0; k < kN; ++k) {
            const float w = window_[size_t(k)] * 0.5f;
            work_[size_t(k)] = cfloat((L[k] + R[k]) * w, (L[k] - R[k]) * w);
        }
        fft(work_.data(), false);
        cfloat* M = spec_[size_t(p)][0].data();
        cfloat* S = spec_[size_t(p)][1].data();
        for (int k = 0; k < kBins; ++k) {
            const cfloat z = work_[size_t(k)], zn = std::conj(work_[size_t((kN - k) % kN)]);
            M[k] = (z + zn) * 0.5f;
            S[k] = (z - zn) * cfloat(0.0f, -0.5f);
        }
    }

    // loss: 20 ms packets (two hops), lost in bursts
    if (packetFrame_ == 0) {
        // packets start going missing from LOSS 0.25 (below that it is water only)
        const float lp = std::clamp((l - 0.25f) / 0.75f, 0.0f, 1.0f);
        const float pGoodToBad = 0.3f * std::pow(lp, 1.5f), pBadToGood = 0.6f - 0.4f * lp;
        const float u = rng_.uniform();
        if (bad_) {
            if (u < pBadToGood) bad_ = false;
        } else if (u < pGoodToBad) {
            bad_ = true;
        }
        packetLost_ = bad_ && lp > 0.0f;
    }
    packetFrame_ ^= 1;
    const bool hiccup = !packetLost_ && l > 0.0f && rng_.uniform() < 0.06f * l;

    float gain = 1.0f;
    bool useLast = false;
    if (freezeLeft_ > 0) {  // spectral freeze: the last good spectrum, new phases, a gliding top
        const float t = 1.0f - float(freezeLeft_) / float(freezeTotal_);
        const float cutHz = freezeCut0_ + (freezeCut1_ - freezeCut0_) * t;
        const int cut = std::clamp(int(cutHz / (sampleRate_ / float(kN))), 1, kBins);
        for (int p = 0; p < 2; ++p)
            for (int s = 0; s < 2; ++s) {
                cfloat* sp = spec_[size_t(p)][size_t(s)].data();
                scramble(sp, last_[size_t(p)][size_t(s)].data(), s == 0 ? 1.0f : 0.5f);
                for (int k = cut; k < kBins; ++k) sp[k] = cfloat();
            }
        --freezeLeft_;
    } else if (packetLost_) {  // concealed: the last good magnitudes, new phases, fading
        ++lost_;
        const float g = concealFrames_ < kConcealFrames ? conceal_ : 0.0f;
        for (int p = 0; p < 2; ++p)
            for (int s = 0; s < 2; ++s) scramble(spec_[size_t(p)][size_t(s)].data(), last_[size_t(p)][size_t(s)].data(), g);
        conceal_ *= 0.8f;
        ++concealFrames_;
    } else if (hiccup) {
        useLast = true;  // the same frame again: a stutter
    } else {
        if (c > 0.001f) {
            const float bandwidth = 20000.0f * std::pow(4000.0f / 20000.0f, c);
            const float range = 90.0f - 65.0f * c;
            const float quant = 2.2f * std::pow(c, 1.3f);
            const float tiles = 0.04f * c * c;  // random drops of bands above 2 kHz, per frame
            for (int p = 0; p < 2; ++p) {
                codec(spec_[size_t(p)][0].data(), bandwidth, range, quant, tiles, bandHold_[size_t(p)][0].data());
                codec(spec_[size_t(p)][1].data(), bandwidth * (1.0f - 0.7f * c), range - 20.0f * c,
                      quant * (1.0f + 2.0f * c), tiles * 1.5f, bandHold_[size_t(p)][1].data());
            }
        }
        for (int p = 0; p < 2; ++p)
            for (int s = 0; s < 2; ++s) last_[size_t(p)][size_t(s)] = spec_[size_t(p)][size_t(s)];
        conceal_ = 1.0f;
        concealFrames_ = 0;
        // the water comes in early: it is there from the bottom of the knob, full at 0.6
        const float w = std::min(1.0f, l / 0.6f);
        for (int p = 0; p < 2; ++p)
            for (int s = 0; s < 2; ++s) water(spec_[size_t(p)][size_t(s)].data(), w);
    }
    if (l > 0.0f) maybeGlitch(l);

    // synthesis
    for (int p = 0; p < 2; ++p) {
        const cfloat* M = (useLast ? last_ : spec_)[size_t(p)][0].data();
        const cfloat* S = (useLast ? last_ : spec_)[size_t(p)][1].data();
        const cfloat j(0.0f, 1.0f);
        for (int k = 0; k < kBins; ++k) work_[size_t(k)] = (M[k] + j * S[k]) * gain;
        for (int k = 1; k < kN / 2; ++k) work_[size_t(kN - k)] = (std::conj(M[k]) + j * std::conj(S[k])) * gain;
        fft(work_.data(), true);
        float* accL = acc_[size_t(2 * p)].data();
        float* accR = acc_[size_t(2 * p + 1)].data();
        for (int k = 0; k < kN; ++k) {
            const float w = window_[size_t(k)];
            const float mid = work_[size_t(k)].real(), side = work_[size_t(k)].imag();
            accL[k] += (mid + side) * w;
            accR[k] += (mid - side) * w;
        }
    }
    for (int ch = 0; ch < kChannels; ++ch) {
        auto& a = acc_[size_t(ch)];
        std::copy(a.begin(), a.begin() + kHop, ready_[size_t(ch)].begin());
        std::copy(a.begin() + kHop, a.end(), a.begin());
        std::fill(a.begin() + kHop, a.end(), 0.0f);
    }
    ++warm_;
}

// ---------------------------------------------------------------- per sample

void Degrade::process(float* const* ch, int n) {
    const bool on = settings_.on;
    if (on && !active_) {  // start clean: the first two hops would hold stale sound
        active_ = true;
        warm_ = 0;
        for (int c = 0; c < kChannels; ++c) {
            std::fill(acc_[size_t(c)].begin(), acc_[size_t(c)].end(), 0.0f);
            std::fill(ready_[size_t(c)].begin(), ready_[size_t(c)].end(), 0.0f);
        }
        bad_ = false;
        packetFrame_ = 0;
        loopLeft_ = 0;
        loopMix_ = 0.0f;
        freezeLeft_ = 0;
        for (auto& pair : bandHold_)
            for (auto& h : pair) h.fill(0);
        conceal_ = 1.0f;
        concealFrames_ = kConcealFrames;
        env_ = 0.0f;
        agc_ = gate_ = 1.0f;
    }
    const float wetTarget = on && warm_ >= 2 ? 1.0f : 0.0f;
    const float ramp = 1.0f / (0.02f * sampleRate_);
    const int factor = kRateFactor[std::clamp(settings_.rate, 0, 4)];
    const float rateHz = sampleRate_ / float(factor);
    const float lpA = factor > 1 ? 1.0f - std::exp(-2.0f * kPiF * 0.4f * rateHz / sampleRate_) : 1.0f;
    const float mix = std::clamp(settings_.mix, 0.0f, 1.0f);
    const float pump = std::clamp(settings_.loss, 0.0f, 1.0f);
    const float envAtt = 1.0f - std::exp(-1.0f / (0.005f * sampleRate_));
    const float envRel = 1.0f - std::exp(-1.0f / (0.15f * sampleRate_));
    const float agcA = 1.0f - std::exp(-1.0f / (0.3f * sampleRate_));
    const float gateOpen = 1.0f - std::exp(-1.0f / (0.005f * sampleRate_));
    const float gateClose = 1.0f - std::exp(-1.0f / (0.08f * sampleRate_));

    for (int i = 0; i < n; ++i) {
        if (wet_ < wetTarget) wet_ = std::min(wetTarget, wet_ + ramp);
        else if (wet_ > wetTarget) wet_ = std::max(wetTarget, wet_ - ramp);

        const bool hold = holdCount_ == 0;
        if (++holdCount_ >= factor) holdCount_ = 0;
        float wetOut[kChannels];
        float level = 0.0f;
        for (int c = 0; c < kChannels; ++c) {
            const float x = ch[c][i];
            // into the frames: RATE first (cheap lowpass, then sample-and-hold)
            lp_[size_t(c)] += lpA * (x - lp_[size_t(c)]);
            if (hold) held_[size_t(c)] = lp_[size_t(c)];
            in_[size_t(c)][size_t(kHop + fill_)] = factor > 1 ? held_[size_t(c)] : x;
            wetOut[c] = ready_[size_t(c)][size_t(fill_)];
            level += std::fabs(wetOut[c]);
        }
        // the jitter buffer: keep the recent past; while a stutter / freeze runs, play a loop from it
        for (int c = 0; c < kChannels; ++c) hist_[size_t(c)][size_t(histPos_)] = wetOut[c];
        if (++histPos_ >= kHist) histPos_ = 0;
        const float loopTarget = loopLeft_ > 0 ? 1.0f : 0.0f;
        if (loopHard_) loopMix_ = loopTarget;  // a hard digital edge: the click is part of it
        else loopMix_ += (loopTarget > loopMix_ ? 1.0f / 48.0f : -1.0f / 96.0f);  // in 1 ms, out in 2 ms
        loopMix_ = std::clamp(loopMix_, 0.0f, 1.0f);
        if (loopMix_ > 0.0f && loopLen_ > 0) {
            // around the loop's seam, 64 samples of crossfade from its end into its start
            const int at = (loopStart_ + loopPos_) % kHist;
            const int fadeLen = std::min(64, loopLen_ / 4);
            const float seam = loopPos_ >= loopLen_ - fadeLen ? float(loopPos_ - (loopLen_ - fadeLen)) / float(fadeLen) : 0.0f;
            const int at2 = (loopStart_ + loopPos_ - (loopLen_ - fadeLen) + kHist) % kHist;
            for (int c = 0; c < kChannels; ++c) {
                float v = hist_[size_t(c)][size_t(at)];
                if (seam > 0.0f) v = v * (1.0f - seam) + hist_[size_t(c)][size_t(at2)] * seam;
                if (loopTone_) {  // its harmonics fade out above ~6 kHz instead of reaching Nyquist
                    toneLp_[size_t(c)] += 0.55f * (v - toneLp_[size_t(c)]);
                    v = toneLp_[size_t(c)];
                }
                wetOut[c] = wetOut[c] * (1.0f - loopMix_) + v * loopGain_ * loopMix_;
            }
            if (++loopPos_ >= loopLen_) loopPos_ = 0;
        }
        if (loopLeft_ > 0) --loopLeft_;
        // pumping: a call app's auto-gain (towards -12 dBFS) and noise gate, as much as LOSS
        if (pump > 0.0f) {
            level *= 0.25f;
            env_ += (level > env_ ? envAtt : envRel) * (level - env_);
            const float want = std::clamp(0.2f / std::max(env_, 1e-4f), 0.3f, 1.6f);  // at most +4 dB: no clipping on the outputs
            agc_ += agcA * (want - agc_);
            const float gateWant = env_ < 0.01f ? 0.05f : 1.0f;
            gate_ += (gateWant > gate_ ? gateOpen : gateClose) * (gateWant - gate_);
            const float g = 1.0f + pump * (agc_ * gate_ - 1.0f);
            for (float& v : wetOut) v *= g;
        }
        for (int c = 0; c < kChannels; ++c) {
            const float x = ch[c][i];
            const float delayed = dry_[size_t(c)][size_t(dryPos_)];  // x from kN samples ago
            dry_[size_t(c)][size_t(dryPos_)] = x;
            const float degraded = mix * wetOut[c] + (1.0f - mix) * delayed;
            ch[c][i] = wet_ * degraded + (1.0f - wet_) * x;
        }
        if (++dryPos_ >= kN) dryPos_ = 0;
        if (++fill_ >= kHop) {
            fill_ = 0;
            if (active_) frame();
            for (int c = 0; c < kChannels; ++c) {
                auto& h = in_[size_t(c)];
                std::copy(h.begin() + kHop, h.end(), h.begin());
            }
            if (!on && wet_ <= 0.0f) active_ = false;  // faded out: stop making frames
        }
    }
}

}  // namespace trip
