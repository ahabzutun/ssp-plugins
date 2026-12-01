#include "sora/Spectral.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <time.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#define SORA_NEON 1
#else
#define SORA_NEON 0
#endif

namespace sora {

namespace {

constexpr int kTurnSize = 4096;     // entries per turn in the phase table
constexpr float kTiny = 1e-30f;
constexpr double kPi = 3.14159265358979323846;

// Profiling (off unless a Profile is set): thread CPU time per part of the work.
struct Prof {
    Spectral::Profile* p;
    int k;
    double t0 = 0.0;
    static double now() {
        timespec ts{};
        clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
        return double(ts.tv_sec) + 1e-9 * double(ts.tv_nsec);
    }
    Prof(Spectral::Profile* prof, int part) : p(prof), k(part) {
        if (p) t0 = now();
    }
    ~Prof() {
        if (p) {
            p->seconds[k] += now() - t0;
            ++p->count[k];
        }
    }
};

inline uint32_t xorshift(uint32_t& s) {
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}

int nextPow2(int x) {
    int p = 1;
    while (p < x) p <<= 1;
    return p;
}

// floor without a libm call (ARMv7's VFP has no rounding instruction: std::floor is a call)
inline int floorInt(float x) {
    const int i = int(x);
    return i - (x < float(i) ? 1 : 0);
}

// 2^x for the gliding frequencies (relative error ~2e-6; Thrum's polynomial, scalar)
inline float fastExp2(float x) {
    const float fl = float(floorInt(x));
    const float f = x - fl;
    float p = 1.8775767e-3f;
    p = 8.9893397e-3f + p * f;
    p = 5.5826318e-2f + p * f;
    p = 2.4015361e-1f + p * f;
    p = 6.9315308e-1f + p * f;
    p = 9.9999994e-1f + p * f;
    int32_t bits;
    std::memcpy(&bits, &p, 4);
    bits += int32_t(fl) << 23;
    float r;
    std::memcpy(&r, &bits, 4);
    return r;
}

// atan for |x| <= 1 (max error ~1e-5 rad); used once per partial at capture
inline float atanSmall(float x) {
    const float x2 = x * x;
    return x * (0.99997726f + x2 * (-0.33262347f + x2 * (0.19354346f + x2 * (-0.11643287f + x2 * (0.05265332f - x2 * 0.01172120f)))));
}

}  // namespace

// A frozen layer: partials, each owning the bins start..end around its peak.
struct Spectral::Layer {
    float* mag = nullptr;    // loudness per bin, N/2 + 1
    float* q = nullptr;      // per bin: z = loudness x phase relative to its peak, window sign removed (complex), N
    float* E = nullptr;      // per partial: sum |z|^2 over its bins
    float* C = nullptr;      // per partial: sum Re(z_j conj z_j+1) (energy of a fractional shift, see renderShifted)
    int* act = nullptr;      // the partials that can be heard now (above -80 dB and Thin's threshold)
    int nact = 0;
    float actThin = -1.0f;   // Thin the list was made for
    uint32_t actVer = 0;     // layer version the list was made for
    int* start = nullptr;    // per partial: first bin
    int* end = nullptr;      // per partial: last bin
    float* f = nullptr;      // per partial: frequency in bins (fractional)
    float* l2 = nullptr;     // log2(f)
    float* u = nullptr;      // position on the log-frequency axis, 0 (20 Hz) .. 1 (Nyquist)
    float* P = nullptr;      // per partial: running phase e^{i Phi} (complex), N
    float* lastF = nullptr;  // frequency the partial played at the last hop
    float* wt = nullptr;     // drift: per partial a random target in -1..1 ...
    float* w1 = nullptr;     // ... approached by w1 ...
    float* w2 = nullptr;     // ... and w2 (smoothed again): the pitch wander, -1..1
    float* rel = nullptr;    // per partial: its peak's level relative to the loudest, dB (for Thin)
    int* sig = nullptr;      // the significant partials (within 45 dB of the loudest), in order
    uint8_t* aud = nullptr;  // per partial: within 80 dB of the loudest (quieter ones are skipped)
    int np = 0;
    int nsig = 0;
    bool filled = false;
    uint32_t version = 0;
    float* src = nullptr;    // the input it was captured from, 2N (see layerSource)
    int srcLen = 0;
};

struct Spectral::Chan {
    float* in = nullptr;      // input ring, 2N
    float* ola = nullptr;     // overlap-add ring, 2N, indexed by output time
    float* dry = nullptr;     // dry delay ring, dryLen
    float* frame = nullptr;   // time-domain scratch / spectrum to synthesise, N
    float* spec = nullptr;    // this hop's spectrum, N
    float* prev = nullptr;    // the previous hop's spectrum, N
    float* power = nullptr;   // averaged power per bin, N/2 + 1
    float* adv = nullptr;     // averaged phase advance per bin (complex), N
    // Frozen sound has its own output stream per output: frames rendered into `bus` during the hop
    // before they play (two sets, by frame parity), every hop while the sound changes and at most
    // R_ hops apart while it holds still, overlap-added with their own normalisation.
    float* bus[2] = {};       // frozen partials placed on this output, N, per frame parity
    bool busUsed[2] = {};
    bool fdue[2] = {};        // this output has a frozen frame at that parity's hop
    bool fRoom[2] = {};       // ... rendered by Room (several channels: no loudness target)
    float fW[2] = {};         // ... this channel's weight in it (freeze amount x loudness)
    float* facc = nullptr;    // frozen stream: overlap-add ring, 2N
    float* fnorm = nullptr;   // frozen stream: sum of the frames' Hann^2 there, 2N
    int64_t lastOut = -1000;  // hop of this output's last frozen frame
    int64_t rFrame = -1;      // the frame this channel is rendering (hop it plays at)
    int64_t rendFrame = -1000;  // the frame it rendered last (phases are at its centre)
    int rParts = 0, rIdx = 0, rExtra = 0;
    float gR = 0.0f;          // freeze amount at the frame being rendered
    bool liveOn = false;      // the live part plays this hop (synth step)
    float liveScale = 1.0f;   // identity frame: its weight (1 - freeze amount)
    int64_t bandsFHop = -1000;
    int64_t fPrep = -1;       // hop whose frozen frame was measured (frozenPrep)
    float bandsL[kBands] = {}, bandsF[kBands] = {};
    RoomDot dots[kRoomSlots] = {};    // published (roomDots)
    RoomDot dotsW[kRoomSlots] = {};   // being collected by the render
    bool dotsOn = false;
    int* mXY = nullptr;       // partner in Y of each X partial
    int* mYX = nullptr;       // partner in X of each Y partial
    Layer layers[kLayers];
    int matchX = -1, matchY = -1;
    uint32_t verX = 0, verY = 0;
    float morph = 0.0f, morphTarget = 0.0f;
    int captureReq = -1;      // layer to capture into at the next ready analysis
    int framesValid = 0;      // consecutive analysed frames (the averages are fresh after a few)
    bool active = true;
    bool want = false;
    bool frozen = false;
    bool prevValid = false;
    bool specValid = false;
    float g = 0.0f;           // freeze amount, 0 = live, 1 = frozen
    uint32_t rng = 1;
    float target = 0.0f;      // power the rendered frozen spectrum stands for
    double wetPow = 0.0;
    int wetCount = 0;
    float rawAvg = -1.0f;
    float loud = 1.0f;
    int settled = 0;          // hops since the frozen sound last changed (fade, morph, capture)
    bool skipping = false;    // fully frozen this hop: no FFT, no analysis
    bool identity = false;    // live and unshaped this hop: the synth step skips the inverse FFT
    int bandsCount = 0;
    int rx = -1, ry = -1;     // this hop's render: layers, morph amount, shift
    float rt = 0.0f, rRatio = 1.0f, rShiftOct = 0.0f;
    float* smag = nullptr;    // Blur: smoothed power per bin, N/2 + 1
    float* gain = nullptr;    // live shaping scratch: gain per bin, N/2 + 1
    bool blurOn = false;
    float shiftCur = 0.0f;    // the shift in semitones the channel plays (glides to shift_)
    float bands[kBands] = {};
};

Spectral::Spectral() = default;

Spectral::~Spectral() { release(); }

void Spectral::release() {
    if (ch_) {
        for (int c = 0; c < kChannels; ++c) {
            Chan& h = ch_[c];
            for (float* p : { h.in, h.ola, h.dry, h.frame, h.spec, h.prev, h.power, h.adv, h.bus[0], h.bus[1], h.facc, h.fnorm, h.smag, h.gain })
                Fft::freeFloats(p);
            delete[] h.mXY;
            delete[] h.mYX;
            for (Layer& L : h.layers) {
                for (float* p : { L.mag, L.q, L.f, L.l2, L.u, L.P, L.lastF, L.wt, L.w1, L.w2, L.rel, L.E, L.C, L.src })
                    Fft::freeFloats(p);
                delete[] L.act;
                delete[] L.start;
                delete[] L.end;
                delete[] L.sig;
                delete[] L.aud;
            }
        }
        delete[] ch_;
        ch_ = nullptr;
    }
    for (float* p : { window_, synthesis_, fwin_, wsq_, centerRot_, turnTable_, tiltTab_, octOf_ }) Fft::freeFloats(p);
    window_ = synthesis_ = fwin_ = wsq_ = centerRot_ = turnTable_ = tiltTab_ = octOf_ = nullptr;
    delete[] colOf_;
    colOf_ = nullptr;
}

bool Spectral::prepare(float sampleRate, const SpectralConfig& config) {
    const int n = config.size, o = config.overlap;
    if (n < kMinSize || n > kMaxSize || (n & (n - 1)) != 0) return false;
    if (o != 4 && o != 8 && o != 16) return false;
    if (!(sampleRate > 0.0f)) return false;

    bool active[kChannels] = { true, true, true, true };
    if (ch_)
        for (int c = 0; c < kChannels; ++c) active[c] = ch_[c].active;

    release();
    if (!fft_.init(n)) return false;
    sr_ = sampleRate;
    n_ = n;
    overlap_ = o;
    hop_ = n / o;
    R_ = std::max(1, o / 4);
    dotScale_ = 32.0f / (3.0f * float(n) * float(n));
    dryLen_ = nextPow2(latency() + 1);
    const int half = n / 2;

    window_ = Fft::allocFloats(n);
    synthesis_ = Fft::allocFloats(n);
    fwin_ = Fft::allocFloats(n);
    wsq_ = Fft::allocFloats(n);
    centerRot_ = Fft::allocFloats(n);
    turnTable_ = Fft::allocFloats(2 * (kTurnSize + 1));

    const float scale = 1.0f / (float(n) * 0.375f * float(o));
    for (int i = 0; i < n; ++i) {
        const float w = float(0.5 - 0.5 * std::cos(2.0 * kPi * double(i) / double(n)));
        window_[i] = w;
        synthesis_[i] = w * scale;
        fwin_[i] = w / float(n);
        wsq_[i] = w * w;
    }
    for (int k = 1; k < half; ++k) {
        const double a = 2.0 * kPi * double(k) * double(hop_) / double(n);
        centerRot_[2 * k] = float(std::cos(a));
        centerRot_[2 * k + 1] = float(std::sin(a));
    }
    for (int j = 0; j <= kTurnSize; ++j) {
        const double a = 2.0 * kPi * double(j) / double(kTurnSize);
        turnTable_[2 * j] = float(std::cos(a));
        turnTable_[2 * j + 1] = float(std::sin(a));
    }
    clampCos_ = float(std::cos(kPi / double(o)));
    validCos_ = float(std::cos(1.2 * kPi / double(o)));  // 0.6 bin
    // Bins with a new random phase every hop add up incoherently across the overlapping frames and
    // lose power; this gain restores it (the coherent power over the incoherent one, averaged over
    // the positions within a hop, for Hann^2 frame weights).
    {
        double pc = 0.0, pd = 0.0;
        for (int p = 0; p < 16; ++p)
            for (int j = 0; j < o; ++j) {
                const double x = (double(p) / 16.0 + double(j)) / double(o);
                const double hw = 0.5 - 0.5 * std::cos(2.0 * kPi * x), w = hw * hw;
                pd += w * w;
                for (int k = 0; k < o; ++k) {
                    const double xk = (double(p) / 16.0 + double(k)) / double(o);
                    const double hk = 0.5 - 0.5 * std::cos(2.0 * kPi * xk);
                    pc += w * hk * hk;
                }
            }
        randGain_ = float(std::sqrt(pc / pd));
    }
    setDrift(drift_);
    bandsEvery_ = std::max(1, int(std::lround(0.05 * double(sampleRate) / double(hop_))));  // ~20 per second
    // display columns and the tilt axis
    tiltTab_ = Fft::allocFloats(half + 1);
    octOf_ = Fft::allocFloats(half + 1);  // octaves from 1 kHz per bin (Tilt's axis)
    for (int k = 1; k <= half; ++k) octOf_[k] = float(std::log2(double(k) * double(sampleRate) / double(n) / 1000.0));
    tiltFor_ = 1e9f;
    colOf_ = new int[size_t(half + 1)];
    const double binHz = double(sampleRate) / double(n);
    binLog2k_ = float(std::log2(binHz / 1000.0));
    for (int k = 0; k <= half; ++k) {
        const double f = double(k) * binHz;
        colOf_[k] = f < 20.0 || f > 20000.0 ? -1
                    : std::min(kBands - 1, int(std::log(f / 20.0) / std::log(1000.0) * double(kBands)));
    }
    clampSin_ = float(std::sin(kPi / double(o)));
    uLo_ = float(std::log2(20.0 * double(n) / double(sampleRate)));
    uScale_ = float(1.0 / (std::log2(double(half)) - double(uLo_)));


    ch_ = new Chan[kChannels];
    for (int c = 0; c < kChannels; ++c) {
        Chan& h = ch_[c];
        h.in = Fft::allocFloats(2 * n);   // rings of 2N: see latency()
        h.ola = Fft::allocFloats(2 * n);
        h.dry = Fft::allocFloats(dryLen_);
        h.frame = Fft::allocFloats(n);
        h.spec = Fft::allocFloats(n);
        h.prev = Fft::allocFloats(n);
        h.power = Fft::allocFloats(half + 1);
        h.adv = Fft::allocFloats(n);
        h.facc = Fft::allocFloats(2 * n);
        h.fnorm = Fft::allocFloats(2 * n);
        h.bus[0] = Fft::allocFloats(n);
        h.bus[1] = Fft::allocFloats(n);
        h.smag = Fft::allocFloats(half + 1);
        h.gain = Fft::allocFloats(half + 1);
        h.mXY = new int[size_t(half)]();
        h.mYX = new int[size_t(half)]();
        for (Layer& L : h.layers) {
            L.mag = Fft::allocFloats(half + 1);
            L.src = Fft::allocFloats(2 * n);
            L.q = Fft::allocFloats(n);
            L.E = Fft::allocFloats(half);
            L.C = Fft::allocFloats(half);
            L.act = new int[size_t(half)]();
            L.f = Fft::allocFloats(half);
            L.l2 = Fft::allocFloats(half);
            L.u = Fft::allocFloats(half);
            L.P = Fft::allocFloats(n);
            L.lastF = Fft::allocFloats(half);
            L.start = new int[size_t(half)]();
            L.end = new int[size_t(half)]();
            L.wt = Fft::allocFloats(half);
            L.w1 = Fft::allocFloats(half);
            L.w2 = Fft::allocFloats(half);
            L.rel = Fft::allocFloats(half);
            L.sig = new int[size_t(half)]();
            L.aud = new uint8_t[size_t(half)]();
        }
        h.active = active[c];
    }
    reset();
    return true;
}

void Spectral::reset() {
    if (!ch_) return;
    const int n = n_, half = n / 2;
    for (int c = 0; c < kChannels; ++c) {
        Chan& h = ch_[c];
        for (float* p : { h.frame, h.spec, h.prev, h.adv, h.bus[0], h.bus[1] })
            std::memset(p, 0, sizeof(float) * size_t(n));
        for (float* p : { h.in, h.ola, h.facc, h.fnorm })
            std::memset(p, 0, sizeof(float) * size_t(2 * n));
        std::memset(h.dry, 0, sizeof(float) * size_t(dryLen_));
        std::memset(h.power, 0, sizeof(float) * size_t(half + 1));
        for (Layer& L : h.layers) {
            if (keepLayers_) {
                ++L.version;
                continue;
            }
            L.np = 0;
            L.nsig = 0;
            L.filled = false;
            L.srcLen = 0;
            ++L.version;
        }
        for (Import& im : import_[c]) im = {};
        h.matchX = h.matchY = -1;
        h.captureReq = -1;
        h.framesValid = 0;
        h.want = h.frozen = h.prevValid = h.specValid = false;
        h.g = 0.0f;
        h.rng = 0x9E3779B9u * uint32_t(c + 1);
        h.target = 0.0f;
        h.wetPow = 0.0;
        h.wetCount = 0;
        h.rawAvg = -1.0f;
        h.loud = 1.0f;
        h.settled = 0;
        h.skipping = false;
        h.identity = false;
        h.bandsCount = 0;
        h.blurOn = false;
        h.shiftCur = shift_;
        std::memset(h.bands, 0, sizeof(h.bands));
        h.morph = h.morphTarget;
        h.busUsed[0] = h.busUsed[1] = h.fdue[0] = h.fdue[1] = false;
        h.lastOut = h.rendFrame = h.bandsFHop = -1000;
        h.rFrame = -1;
        h.rParts = h.rIdx = h.rExtra = 0;
        h.liveOn = false;
        std::memset(h.bandsL, 0, sizeof(h.bandsL));
        std::memset(h.bandsF, 0, sizeof(h.bandsF));
    }
    rotPhase_ = 0.0f;
    hopCount_ = 0;
    roomNow_ = roomDue_ = false;
    roomLast_ = -1000;
    t_ = 0;
    jobBase_ = int64_t(gridPhase_ * float(hop_));  // see setGridPhase
    job_ = 0;
    hopBegin();
    rebuildSchedule();
    stats_ = Stats{};
}

// ---- settings ----

void Spectral::setFreeze(int ch, bool on) {
    if (ch_ && ch >= 0 && ch < kChannels) ch_[ch].want = on;
}
void Spectral::setActive(int ch, bool on) {
    if (ch_ && ch >= 0 && ch < kChannels) ch_[ch].active = on;
}
void Spectral::setCapture(float frames) {
    captureFrames_ = std::clamp(frames, 1.0f, 16.0f);
    captureAlpha_ = 1.0f / captureFrames_;
}
void Spectral::setFade(float seconds) { fadeSec_ = std::clamp(seconds, 0.005f, 10.0f); }
void Spectral::setMix(float wet) { wet_ = std::clamp(wet, 0.0f, 1.0f); }
void Spectral::setMorphGlide(float seconds) { glideSec_ = std::clamp(seconds, 0.0f, 5.0f); }
void Spectral::setFront(float width) {
    const float x = std::clamp(width, 0.0f, 1.0f);
    frontW_ = 0.02f + 4.0f * x * x;  // in units of the whole log-frequency axis
}
void Spectral::setFlow(float amount) { flow_ = std::clamp(amount, 0.0f, 1.0f); }
void Spectral::setFrontDown(bool down) { frontDown_ = down; }

void Spectral::setMorph(float position) {
    for (int c = 0; c < kChannels; ++c) setMorph(c, position);
}
void Spectral::setMorph(int ch, float position) {
    if (ch_ && ch >= 0 && ch < kChannels) ch_[ch].morphTarget = std::clamp(position, 0.0f, float(kLayers - 1));
}

void Spectral::requestCapture(int ch, int layer) {
    if (ch_ && ch >= 0 && ch < kChannels && layer >= 0 && layer < kLayers) ch_[ch].captureReq = layer;
}
void Spectral::clearLayer(int ch, int layer) {
    if (!ch_ || ch < 0 || ch >= kChannels || layer < 0 || layer >= kLayers) return;
    Layer& L = ch_[ch].layers[layer];
    L.filled = false;
    L.srcLen = 0;
    L.np = 0;
    ++L.version;
}
bool Spectral::layerFilled(int ch, int layer) const {
    return ch_ && ch >= 0 && ch < kChannels && layer >= 0 && layer < kLayers && ch_[ch].layers[layer].filled;
}
int Spectral::layerPartials(int ch, int layer) const {
    return layerFilled(ch, layer) ? std::max(1, ch_[ch].layers[layer].nsig) : 0;
}

// Drift: every partial's pitch wanders slowly around where it was captured - a random target in
// -1..1 picked about twice a second, approached and smoothed twice (no steps, no hiss), scaled to
// up to +-60 cents at 1 (drift^2, so small settings stay fine). A mutual pair wanders as one.
// (Before, drift was a random phase step every hop: white frequency noise, a hissy halo around every
// partial - 15 dB of non-chord energy at drift 0.15.)
void Spectral::setDrift(float amount) {
    drift_ = std::clamp(amount, 0.0f, 1.0f);
    driftDepth_ = drift_ * drift_ * 60.0f * 0.000577623f;  // cents -> ratio - 1 (ln 2 / 1200)
}

void Spectral::setGridPhase(float fraction) {
    gridPhase_ = fraction - std::floor(fraction);
    reset();
}

void Spectral::setTilt(float tilt) { tilt_ = std::clamp(tilt, -1.0f, 1.0f); }
void Spectral::setThin(float thin) { thin_ = std::clamp(thin, 0.0f, 1.0f); }
void Spectral::setBlur(float blur) { blur_ = std::clamp(blur, 0.0f, 1.0f); }
void Spectral::setShift(float semitones) { shift_ = std::clamp(semitones, -48.0f, 48.0f); }
void Spectral::setSpread(float spread) { spread_ = std::clamp(spread, 0.0f, 1.0f); }
void Spectral::setRotate(float rate) { rotate_ = std::clamp(rate, -1.0f, 1.0f); }
void Spectral::setOutput(int ch, bool on) {
    if (ch >= 0 && ch < kChannels) out_[ch] = on;
}
int Spectral::layerSource(int ch, int layer, float* dst, int maxLen) const {
    if (!ch_ || ch < 0 || ch >= kChannels || layer < 0 || layer >= kLayers) return 0;
    const Layer& L = ch_[ch].layers[layer];
    if (!L.filled) return 0;
    const int len = std::min(L.srcLen, maxLen);
    std::memcpy(dst, L.src, sizeof(float) * size_t(std::max(0, len)));
    return len;
}

uint32_t Spectral::layerVersion(int ch, int layer) const {
    return ch_ && ch >= 0 && ch < kChannels && layer >= 0 && layer < kLayers ? ch_[ch].layers[layer].version : 0;
}

bool Spectral::captureAudio(int ch, int layer, const float* x, int len, int frames) {
    if (!ch_ || ch < 0 || ch >= kChannels || layer < 0 || layer >= kLayers || !x || len <= 0) return false;
    Chan& h = ch_[ch];
    const int n = n_;
    const float keepFrames = captureFrames_, keepAlpha = captureAlpha_;
    setCapture(float(std::clamp(frames, 1, 16)));
    const int k = std::max(2, int(std::ceil(captureFrames_)));
    // frames ending at n, n + hop, ... over the audio (looped when it is shorter)
    h.framesValid = 0;
    h.prevValid = false;
    h.captureReq = -1;
    const bool want = h.want, frozen = h.frozen;
    h.want = h.frozen = false;
    offline_ = true;
    for (int f = 0; f < k; ++f) {
        std::swap(h.spec, h.prev);
        const int64_t start = int64_t(f) * hop_;
        for (int i = 0; i < n; ++i) h.frame[i] = x[size_t((start + i) % len)] * window_[i];
        fft_.forward(h.frame, h.spec);
        if (f == k - 1) h.captureReq = layer;
        analyse(h);
    }
    offline_ = false;
    h.want = want;
    h.frozen = frozen;
    h.captureReq = -1;
    h.framesValid = 0;
    h.prevValid = h.specValid = false;
    captureFrames_ = keepFrames;
    captureAlpha_ = keepAlpha;
    return h.layers[layer].filled;
}

void Spectral::renderLayer(int ch, int layer, float* out, int count) {
    if (!ch_ || ch < 0 || ch >= kChannels || layer < 0 || layer >= kLayers || !out || count <= 0) return;
    const float keepDrift = drift_, keepTilt = tilt_, keepThin = thin_, keepShift = shift_, keepFade = fadeSec_;
    const bool keepRoom = room_, keepCaptures = freezeCaptures_, keepLive = shapeLive_;
    bool keepActive[kChannels];
    for (int c = 0; c < kChannels; ++c) keepActive[c] = ch_[c].active;
    setDrift(0.0f);
    tilt_ = thin_ = shift_ = 0.0f;
    room_ = false;
    freezeCaptures_ = false;  // freeze plays the stored layer
    fadeSec_ = 0.005f;
    keepLayers_ = true;  // a reset that keeps the layers
    reset();
    keepLayers_ = false;
    (void)keepLive;
    for (int c = 0; c < kChannels; ++c) ch_[c].active = c == ch;
    ch_[ch].morphTarget = ch_[ch].morph = float(layer);
    ch_[ch].want = true;
    // a frozen channel starts once its first analysis ran: ~2 hops, then the fade and the latency
    const int lead = latency() + 4 * hop_ + int(fadeSec_ * sr_) + hop_;
    constexpr int kBlock = 256;
    float zero[kChannels][kBlock];
    int done = -lead;
    while (done < count) {
        for (auto& z : zero) std::memset(z, 0, sizeof(z));
        float* io[kChannels] = { zero[0], zero[1], zero[2], zero[3] };
        process(io, kBlock);
        for (int i = 0; i < kBlock; ++i, ++done)
            if (done >= 0 && done < count) out[done] = zero[ch][i];
    }
    drift_ = keepDrift;
    setDrift(keepDrift);
    tilt_ = keepTilt;
    thin_ = keepThin;
    shift_ = keepShift;
    fadeSec_ = keepFade;
    room_ = keepRoom;
    freezeCaptures_ = keepCaptures;
    for (int c = 0; c < kChannels; ++c) ch_[c].active = keepActive[c];
}

void Spectral::importLayer(int ch, int layer, Spectral* donor, int dch, int dlayer) {
    if (!ch_ || ch < 0 || ch >= kChannels || layer < 0 || layer >= kLayers || !donor) return;
    if (dch < 0 || dch >= kChannels || dlayer < 0 || dlayer >= kLayers) return;
    import_[ch][layer] = { donor, dch, dlayer };
}

bool Spectral::importPending() const {
    if (!ch_) return false;
    for (const auto& row : import_)
        for (const Import& im : row)
            if (im.donor) return true;
    return false;
}

const Spectral::RoomDot* Spectral::roomDots(int ch) const { return ch_ && ch >= 0 && ch < kChannels ? ch_[ch].dots : nullptr; }
const float* Spectral::bands(int ch) const { return ch_ && ch >= 0 && ch < kChannels ? ch_[ch].bands : nullptr; }

bool Spectral::frozen(int ch) const { return ch_ && ch >= 0 && ch < kChannels && ch_[ch].frozen; }
float Spectral::freezeAmount(int ch) const { return ch_ && ch >= 0 && ch < kChannels ? ch_[ch].g : 0.0f; }
float Spectral::morphPosition(int ch) const { return ch_ && ch >= 0 && ch < kChannels ? ch_[ch].morph : 0.0f; }

// ---- audio ----

// The work of one frame is four steps, a quarter hop apart: FFT (the frame ends here), analysis
// (or, fully frozen, the frozen render), compose (frozen render if not done, loudness, shaping,
// display bands) and inverse FFT + overlap-add. The active channels' steps are interleaved evenly
// over the hop (channel a of A starts a / A of a quarter hop later), so every host block carries
// about the same work whether 1 or 4 channels are patched. Rebuilt at every hop boundary, so it
// follows patching. All channels share one frame grid: every frame ends at the hop base T, so
// every channel's render (steps 0-1, first half of the hop) is done before any compose (steps 2-3,
// second half) - which Room needs to mix frozen partials across channels. Latency N + hop.
void Spectral::rebuildSchedule() {
    int act[kChannels], na = 0;
    for (int c = 0; c < kChannels; ++c) {
        if (ch_[c].active)
            act[na++] = c;
        else {
            std::memset(ch_[c].bands, 0, sizeof(ch_[c].bands));
            std::memset(ch_[c].bandsL, 0, sizeof(ch_[c].bandsL));
            std::memset(ch_[c].bandsF, 0, sizeof(ch_[c].bandsF));
        }
    }
    nSched_ = 0;
    const int q = hop_ / 4;
    for (int a = 0; a < na; ++a) {
        const uint8_t c = uint8_t(act[a]);
        sched_[nSched_++] = { a * q / na, c, 0 };
        sched_[nSched_++] = { q + a * q / na, c, 1 };
        // the frozen render's steps, halfway after FFT, analysis and compose (see frozenSlot)
        for (int k = 0; k < 3; ++k) sched_[nSched_++] = { k * q + a * q / na + q / (2 * na), c, int8_t(4 + k) };
        sched_[nSched_++] = { 2 * q + a * q / na, c, 2 };
        sched_[nSched_++] = { 3 * q + a * q / na, c, 3 };
    }
    std::sort(sched_, sched_ + nSched_, [](const Slot& x, const Slot& y) { return x.offset < y.offset; });
    sched_[nSched_++] = { hop_, 0, -1 };  // the next hop
}

// Once per hop, before any of its steps: freeze amounts move (so the live part composed this hop and
// the frozen frames rendered for the next agree), stale buses go, Room latches its mode for the
// frames rendered this hop, turns the field, builds the ring of outputs (active ones that Room may
// use, by angle) and decides whether the next hop has a frozen frame.
void Spectral::hopBegin() {
    // layers handed over by a worker (frosts): exchanged here, between two renders
    for (int c = 0; c < kChannels; ++c)
        for (int l = 0; l < kLayers; ++l) {
            Import& im = import_[c][l];
            if (!im.donor) continue;
            if (im.donor->n_ == n_ && im.donor->ch_) {
                Layer& mine = ch_[c].layers[l];
                Layer& theirs = im.donor->ch_[im.dch].layers[im.dlayer];
                std::swap(mine, theirs);
                ++mine.version;
                ++theirs.version;
                mine.actThin = theirs.actThin = -1.0f;
                ch_[c].matchX = ch_[c].matchY = -1;
            }
            im = {};
        }
    const int nxt = int((hopCount_ + 1) & 1);
    const float stepG = float(hop_) / (fadeSec_ * sr_);
    bool anyMoving = false;
    for (int c = 0; c < kChannels; ++c) {
        Chan& h = ch_[c];
        if (h.active && h.frozen) {
            if (h.want) {
                h.g = std::min(1.0f, h.g + stepG);
            } else {
                h.g = std::max(0.0f, h.g - stepG);
                if (h.g <= 0.0f) h.frozen = false;
            }
        }
        if (h.busUsed[nxt]) {  // two hops old: played, unless that output went inactive
            std::memset(h.bus[nxt], 0, sizeof(float) * size_t(n_));
            h.busUsed[nxt] = false;
        }
        h.fdue[nxt] = false;
        h.rParts = 0;
        if (h.dotsOn && (!h.frozen || !h.active)) {
            for (RoomDot& d : h.dots) d = {};
            h.dotsOn = false;
        }
        if (h.active && h.frozen && moving(h)) anyMoving = true;
        if (hopCount_ - h.lastOut > 2 * R_ && h.bandsFHop > -1000) {  // the frozen stream has ended
            std::memset(h.bandsF, 0, sizeof(h.bandsF));
            h.bandsFHop = -1000;
            mergeBands(h);
        }
    }
    roomNow_ = room_;
    const int64_t f = hopCount_ + 1;
    roomDue_ = room_ && (anyMoving || f % R_ == 0 || f - roomLast_ >= R_);
    rotPhase_ += rotate_ * 0.25f * float(hop_) / sr_;
    rotPhase_ -= float(floorInt(rotPhase_));
    // speakers by angle (turns, clockwise from front): FR 1/8, RR 3/8, RL 5/8, FL 7/8
    static const int order[kChannels] = { 1, 3, 2, 0 };
    static const float turnOf[kChannels] = { 0.875f, 0.125f, 0.625f, 0.375f };
    nSpk_ = 0;
    for (int k = 0; k < kChannels; ++k) {
        const int c = order[k];
        if (out_[c] && ch_[c].active) {
            spkCh_[nSpk_] = c;
            spkTurn_[nSpk_++] = turnOf[c];
        }
    }
    if (nSpk_ > 0) spkTurn_[nSpk_] = spkTurn_[0] + 1.0f;
}

// Frozen sound that changes (fading, morph or shift gliding, strong drift) needs a frame every hop;
// held still, a frame every R_ hops (overlap 4) sounds the same.
bool Spectral::moving(const Chan& h) const {
    return h.g < 1.0f || !h.want || std::fabs(h.morphTarget - h.morph) > 1e-5f || h.shiftCur != shift_ ||
           drift_ > 0.15f;  // stronger drift: frames R_ hops apart would wobble (5 dB at 4 kHz, drift 0.3)
}

// The frozen frame for the next hop: decided here, rendered in `parts` parts over this hop's steps
// (see frozenSlot). Rendering ahead is what lets Room mix any channel into any output, and the frame
// spacing (every hop or every R_) is free because the frozen stream normalises itself.
void Spectral::startRender(Chan& h, int parts) {
    const int64_t f = hopCount_ + 1;
    if (!h.active || !h.frozen || h.rFrame == f) return;
    const int c = int(&h - ch_);
    const bool due = roomNow_ ? roomDue_ : moving(h) || (f + c) % R_ == 0 || f - h.lastOut >= R_;
    if (!due) return;
    h.rFrame = f;
    h.rParts = parts;
    h.rIdx = 0;
    const float stepG = float(hop_) / (fadeSec_ * sr_);
    h.gR = std::clamp(h.g + (h.want ? stepG : -stepG), 0.0f, 1.0f);
    const int p = int(f & 1);
    if (roomNow_) {
        for (int k = 0; k < nSpk_; ++k) {
            Chan& o = ch_[spkCh_[k]];
            o.fdue[p] = o.fRoom[p] = true;
            o.lastOut = f;
        }
        roomLast_ = f;
    } else {
        h.fdue[p] = true;
        h.fRoom[p] = false;
        h.fW[p] = h.gR * h.loud;
        h.lastOut = f;
    }
}

// The frozen render's steps. A fully frozen channel (no FFT, no analysis) renders in six parts:
// steps 0, 4, 1, 5, 2, 6 - more in the first four (free) than beside the composes. One that still
// analyses (fading, capturing, just frozen) renders after its analysis, in steps 5, 2, 6, so a
// capture never changes a layer halfway through a render. Nothing runs in the inverse-FFT quarter.
void Spectral::frozenSlot(Chan& h, int step) {
    if (!h.active) return;
    if (step == 0 && h.skipping)
        startRender(h, 6);
    else if (step == 5)
        startRender(h, 3);
    if (h.rFrame != hopCount_ + 1 || h.rIdx >= h.rParts) return;
    static const int8_t pos6[7] = { 0, 2, 4, -1, 1, 3, 5 };     // by step: its part
    static const int8_t pos3[7] = { -1, -1, 1, -1, -1, 0, 2 };
    if ((h.rParts == 6 ? pos6 : pos3)[step] != h.rIdx) return;
    static const int six[7] = { 0, 7, 14, 21, 28, 34, 40 };
    Prof pr(prof_, Profile::Render);
    renderPar_ = int(h.rFrame & 1);
    if (h.rParts == 6)
        renderFrozen(h, six[h.rIdx], six[h.rIdx + 1], 40);
    else
        renderFrozen(h, h.rIdx, h.rIdx + 1, h.rParts);
    if (++h.rIdx == h.rParts) {  // the frame is complete: show it
        std::memcpy(h.dots, h.dotsW, sizeof(h.dots));
        h.dotsOn = true;
    }
}

// One frozen partial into the next frame: the channel's own bus, or (Room) the buses of the two
// outputs around its place in the ring; weighted by the channel's freeze amount and loudness.
void Spectral::emit(Chan& h, const Layer& L, int i, float shift, float gain, float log2f) {
    const int rp = renderPar_;
    const float w = gain * h.gR * h.loud;
    if (w <= 0.0f) return;
    static const float baseOf[kChannels] = { 0.875f, 0.125f, 0.625f, 0.375f };
    const int c = int(&h - ch_);
    const float u = std::clamp((log2f - uLo_) * uScale_, 0.0f, 1.0f);
    float p = roomNow_ ? baseOf[c] + spread_ * (u - 0.5f) + rotPhase_ : baseOf[c];
    p -= float(floorInt(p));
    {  // for the screen: power of a sine whose Hann lobe holds energy E is E 32 / (3 N^2)
        RoomDot& d = h.dotsW[std::min(kRoomSlots - 1, int(u * float(kRoomSlots)))];
        const float lvl = w * w * L.E[i] * dotScale_;
        if (lvl > d.level) d = { p, lvl };
    }
    if (!roomNow_) {
        renderShifted(L, i, shift, w, h.bus[rp]);
        h.busUsed[rp] = true;
        return;
    }
    if (nSpk_ == 0) return;
    if (p < spkTurn_[0]) p += 1.0f;
    int sg = 0;
    while (sg + 1 < nSpk_ && spkTurn_[sg + 1] <= p) ++sg;
    Chan& a = ch_[spkCh_[sg]];
    if (nSpk_ == 1) {
        renderShifted(L, i, shift, w, a.bus[rp]);
        a.busUsed[rp] = true;
        return;
    }
    Chan& b = ch_[spkCh_[(sg + 1) % nSpk_]];
    const float fr = std::clamp((p - spkTurn_[sg]) / (spkTurn_[sg + 1] - spkTurn_[sg]), 0.0f, 1.0f);
    // constant power: cos / sin of a quarter turn from the table
    const int j = std::min(kTurnSize / 4, int(fr * float(kTurnSize / 4) + 0.5f));
    const float ga = w * turnTable_[2 * j], gb = w * turnTable_[2 * j + 1];
    a.busUsed[rp] = true;
    if (gb < 1e-4f * w) {
        renderShifted(L, i, shift, ga, a.bus[rp]);
        return;
    }
    b.busUsed[rp] = true;
    if (ga < 1e-4f * w) {
        renderShifted(L, i, shift, gb, b.bus[rp]);
        return;
    }
    float* oa = a.bus[rp];
    float* ob = b.bus[rp];
    const float r = gb / ga;  // ga folded into the partial's phase, b gets the ratio
    renderShiftedT(L, i, shift, ga, [oa, ob, r](int m, float vr, float vi) {
        oa[2 * m] += vr;
        oa[2 * m + 1] += vi;
        ob[2 * m] += r * vr;
        ob[2 * m + 1] += r * vi;
    });
}

void Spectral::process(float* const* io, int n) {
    if (!ch_) return;
    int done = 0;
    while (done < n) {
        const Slot& sl = sched_[job_];
        const int64_t due = jobBase_ + sl.offset;
        if (t_ >= due) {
            if (sl.step < 0) {
                jobBase_ += hop_;
                job_ = 0;
                ++hopCount_;
                hopBegin();
                rebuildSchedule();
                continue;
            }
            Chan& h = ch_[sl.ch];
            switch (sl.step) {
                case 0: forwardJob(h); frozenSlot(h, 0); break;
                case 1:
                    analysisStep(h);
                    // this output's frozen frame (its spectrum was finished during the last hop):
                    // on a hop with no render of its own (frames R_ hops apart), even channels do
                    // it here in the light analysis quarter, so the frame hop's inverse FFTs are
                    // split over two quarters; otherwise in the synth step (renders fill 0..2)
                    if (h.active && h.fdue[hopCount_ & 1] && (sl.ch & 1) == 0 && h.skipping == h.frozen &&
                        h.rFrame != hopCount_ + 1)
                        frozenFrame(h);
                    frozenSlot(h, 1);
                    break;
                case 2: inverseJob(h); frozenSlot(h, 2); break;
                case 3: synthStep(h); break;
                default: frozenSlot(h, sl.step); break;
            }
            ++job_;
            continue;
        }
        const int k = int(std::min<int64_t>(n - done, due - t_));
        runSamples(io, done, k);
        done += k;
        t_ += k;
    }
}

void Spectral::runSamples(float* const* io, int offset, int count) {
    Prof prof(prof_, Profile::Samples);
    const int64_t mN = 2 * int64_t(n_) - 1, mD = dryLen_ - 1, lat = latency();
    const float wet = wet_;
    for (int c = 0; c < kChannels; ++c) {
        Chan& h = ch_[c];
        float* p = io[c] + offset;
        // measure only when every overlapping frame in the output is a settled frozen one
        const bool measure = h.active && h.frozen && h.settled > overlap_;
        // the frozen stream: its last frame's overlap-add reaches N + hop past its hop
        const bool fz = hopCount_ - h.lastOut <= overlap_ + 1;
        float wp = 0.0f;
        for (int i = 0; i < count; ++i) {
            const int64_t t = t_ + i;
            const float x = p[i];
            h.in[t & mN] = x;
            h.dry[t & mD] = x;
            const float d = h.dry[(t - lat) & mD];
            const int64_t oi = t & mN;
            float w = h.ola[oi];
            h.ola[oi] = 0.0f;  // always consume, so nothing stale replays after (in)activity
            if (fz) {
                // the frozen stream divided by its frames' Hann^2 (at least what frames R_ hops
                // apart give, so a lone frame at the start or end fades like any overlap-add)
                w += h.facc[oi] / std::max(h.fnorm[oi], 1.5f);
                h.facc[oi] = h.fnorm[oi] = 0.0f;
            }
            p[i] = h.active ? d + wet * (w - d) : d;
            wp += w * w;
        }
        if (measure) {
            h.wetPow += wp;
            h.wetCount += count;
        }
    }
}

void Spectral::forwardJob(Chan& h) {
    Prof prof(prof_, Profile::ForwardTotal);
    if (!h.active) return;
    // A fully frozen channel needs no analysis until it is released or asked to capture.
    if (eligible(h)) {
        ++stats_.forwardSkipped;
        h.prevValid = false;
        h.specValid = false;
        h.framesValid = 0;
        h.skipping = true;
        return;
    }
    h.skipping = false;
    ++stats_.forwardJobs;
    std::swap(h.spec, h.prev);

    // Common frame grid: every channel's frame ends at the hop base T, whatever slot runs it.
    const int n = n_, ring = 2 * n;
    const int start = int((jobBase_ - n) & int64_t(ring - 1));
    const int first = std::min(n, ring - start);
    std::memcpy(h.frame, h.in + start, sizeof(float) * size_t(first));
    if (first < n) std::memcpy(h.frame + first, h.in, sizeof(float) * size_t(n - first));
    for (int i = 0; i < n; ++i) h.frame[i] *= window_[i];
    Prof pf(prof_, Profile::FftForward);
    fft_.forward(h.frame, h.spec);
}

void Spectral::analysisStep(Chan& h) {
    if (!h.active) return;
    if (h.skipping) return;  // fully frozen: no analysis
    analyse(h);
}

bool Spectral::eligible(const Chan& h) { return h.frozen && h.want && h.g >= 1.0f && h.captureReq < 0; }

void Spectral::analyse(Chan& h) {
    Prof pa(prof_, Profile::Analysis);
    const int n = n_;
    // Averages. After a gap (start, or a fully frozen stretch) they restart from this frame, so a
    // capture never mixes in sound from before the gap.
    const float a = h.framesValid == 0 ? 1.0f : captureAlpha_;
    const float aAdv = h.framesValid <= 1 ? 1.0f : captureAlpha_;
    const int half = n / 2;
    const float* s = h.spec;
    const float* q = h.prev;
    float* pw = h.power;
    float* av = h.adv;
    pw[0] += a * (s[0] * s[0] - pw[0]);
    pw[half] += a * (s[1] * s[1] - pw[half]);
    if (h.prevValid) {
        for (int k = 1; k < half; ++k) {
            const float re = s[2 * k], im = s[2 * k + 1];
            const float pr = q[2 * k], pi = q[2 * k + 1];
            pw[k] += a * (re * re + im * im - pw[k]);
            av[2 * k] += aAdv * (re * pr + im * pi - av[2 * k]);  // X[m] * conj(X[m-1])
            av[2 * k + 1] += aAdv * (im * pr - re * pi - av[2 * k + 1]);
        }
    } else {
        for (int k = 1; k < half; ++k) {
            const float re = s[2 * k], im = s[2 * k + 1];
            pw[k] += a * (re * re + im * im - pw[k]);
            av[2 * k] = av[2 * k + 1] = 0.0f;
        }
    }
    h.framesValid = h.prevValid ? h.framesValid + 1 : 1;
    h.prevValid = true;
    h.specValid = true;

    // captures wait until the averages cover `capture` frames (immediately when the channel was live)
    const bool ready = h.framesValid >= std::max(2, int(std::ceil(captureFrames_)));
    if (!ready) return;
    if (h.captureReq >= 0) {
        capture(h, h.captureReq);
        h.captureReq = -1;
    }
    if (h.want && !h.frozen) {
        bool any = false;
        for (const Layer& L : h.layers) any = any || L.filled;
        const int here = std::clamp(int(std::lround(h.morphTarget)), 0, kLayers - 1);
        if (freezeCaptures_ || !any) capture(h, here);
        h.morph = h.morphTarget;  // start where the position is, no glide from an old one
        h.frozen = true;
        h.wetPow = 0.0;
        h.wetCount = 0;
        h.rawAvg = -1.0f;
        h.loud = 1.0f;
    }
}

void Spectral::capture(Chan& h, int layer) {
    ++stats_.captures;
    Layer& L = h.layers[layer];
    // the input this capture's averages covered (the frames up to this one), for frosts
    if (offline_) {
        L.srcLen = 0;
    } else {
        const int k = std::max(2, int(std::ceil(captureFrames_)));
        const int len = std::min(2 * n_, n_ + (k - 1) * hop_);
        const int64_t mask = 2 * int64_t(n_) - 1;
        for (int j = 0; j < len; ++j) L.src[j] = h.in[(jobBase_ - len + j) & mask];
        L.srcLen = len;
    }
    const int half = n_ / 2;
    const float* s = h.spec;
    float* m = L.mag;
    m[0] = m[half] = 0.0f;  // no DC or Nyquist in a frozen sound
    for (int k = 1; k < half; ++k) m[k] = std::sqrt(h.power[k]);

    // partials: local maxima of the loudness
    int np = 0;
    for (int k = 1; k < half; ++k) {
        const float left = k > 1 ? m[k - 1] : 0.0f, right = k + 1 < half ? m[k + 1] : 0.0f;
        if (m[k] > 0.0f && m[k] >= left && m[k] > right) L.start[np++] = k;  // peak bin, for now
    }
    // A peak is a partial only if its measured frequency lies within 0.6 bin of its own bin. The
    // window's sidelobes make small peaks next to every partial; they measure the partial's
    // frequency, bins away, fail this test, and their bins join the partial's region (as their own
    // partials, clamped to the wrong frequency, they drifted apart from it: a faint noise floor).
    const float binsPerTurn = float(overlap_) / float(2.0 * kPi);
    int kept = 0, loudestCand = np > 0 ? L.start[0] : 1;
    for (int i = 0; i < np; ++i) {
        const int p = L.start[i];
        if (m[p] > m[loudestCand]) loudestCand = p;
        const float ar = h.adv[2 * p], ai = h.adv[2 * p + 1];
        const float al = ar * ar + ai * ai;
        if (al <= kTiny) continue;
        const float r = 1.0f / std::sqrt(al);
        const float rr = ar * r, ri = ai * r;
        const float cr = centerRot_[2 * p], ci = centerRot_[2 * p + 1];
        const float zr = rr * cr + ri * ci;  // cos of the deviation per hop
        if (zr >= validCos_) L.start[kept++] = p;
    }
    np = kept;
    if (np == 0) L.start[np++] = loudestCand;  // silence or pure noise: one partial (the loudest)
    for (int i = 0; i < np; ++i) {
        const int p = L.start[i];
        // frequency: the peak bin plus the measured deviation, clamped to half a bin
        float dev = 0.0f;
        const float ar = h.adv[2 * p], ai = h.adv[2 * p + 1];
        const float al = ar * ar + ai * ai;
        if (al > kTiny) {
            const float r = 1.0f / std::sqrt(al);
            const float rr = ar * r, ri = ai * r;
            const float cr = centerRot_[2 * p], ci = centerRot_[2 * p + 1];
            float zr = rr * cr + ri * ci, zi = ri * cr - rr * ci;  // rot * conj(centre)
            if (zr < clampCos_) {
                zr = clampCos_;
                zi = zi < 0.0f ? -clampSin_ : clampSin_;
            }
            dev = atanSmall(zi / zr) * binsPerTurn;  // |angle| <= pi/4, so atan(zi/zr) is it
        }
        const float f = float(p) + dev;
        L.wt[i] = L.w1[i] = L.w2[i] = 0.0f;  // wander starts at the captured pitch
        L.f[i] = f;
        L.lastF[i] = f;
        L.l2[i] = std::log2(f);
        L.u[i] = std::clamp((L.l2[i] - uLo_) * uScale_, 0.0f, 1.0f);
        // the partial's phase: the peak bin's phase with the window's (-1)^p removed
        const float re = s[2 * p], im = s[2 * p + 1];
        const float l = re * re + im * im;
        float pr = 1.0f, pi = 0.0f;
        if (l > kTiny) {
            const float r = 1.0f / std::sqrt(l);
            pr = re * r;
            pi = im * r;
        }
        const float sg = (p & 1) ? -1.0f : 1.0f;
        L.P[2 * i] = pr * sg;
        L.P[2 * i + 1] = pi * sg;
    }
    // significant partials: the only ones that can be partners in a morph (a sine alone leaves
    // hundreds of tiny sidelobe ripples that must not catch it)
    float loudest = 0.0f;
    for (int i = 0; i < np; ++i) loudest = std::max(loudest, m[L.start[i]]);
    const float sigFloor = loudest * 0.005623f;  // -45 dB
    int ns = 0;
    for (int i = 0; i < np; ++i)
        if (m[L.start[i]] >= sigFloor) L.sig[ns++] = i;
    const float audFloor = loudest * 1e-4f;  // -80 dB: window ripples, nothing anyone hears
    for (int i = 0; i < np; ++i) {
        L.aud[i] = m[L.start[i]] >= audFloor ? 1 : 0;
        L.rel[i] = loudest > 0.0f ? 20.0f * std::log10(std::max(m[L.start[i]], 1e-30f) / loudest) : 0.0f;
    }
    L.nsig = ns;
    // regions: split at the quietest bin between two peaks
    for (int i = 0; i < np; ++i) {
        const int p = L.start[i];
        int e = half - 1;
        if (i + 1 < np) {
            e = p;
            for (int j = p + 1; j < L.start[i + 1]; ++j)
                if (m[j] < m[e]) e = j;
        }
        L.end[i] = e;
    }
    // bin phases relative to their partial, window sign removed: X_k = mag_k * P * q_k * (-1)^k
    int first = 1;
    for (int i = 0; i < np; ++i) {
        const float Pr = L.P[2 * i], Pi = L.P[2 * i + 1];
        for (int k = first; k <= L.end[i]; ++k) {
            const float re = s[2 * k], im = s[2 * k + 1];
            const float l = re * re + im * im;
            float qr = 1.0f, qi = 0.0f;
            if (l > kTiny) {
                const float r = 1.0f / std::sqrt(l);
                const float ur = re * r, ui = im * r;
                qr = ur * Pr + ui * Pi;  // unit(X_k) * conj(P)
                qi = ui * Pr - ur * Pi;
                if (k & 1) {
                    qr = -qr;
                    qi = -qi;
                }
            }
            L.q[2 * k] = qr;
            L.q[2 * k + 1] = qi;
        }
        L.start[i] = first;  // the region starts after the previous one
        first = L.end[i] + 1;
    }
    // z = loudness x relative phase per bin (one complex value to interpolate when shifting), and
    // the two sums that give a shifted partial's energy in closed form
    for (int k = 1; k < half; ++k) {
        L.q[2 * k] *= m[k];
        L.q[2 * k + 1] *= m[k];
    }
    for (int i = 0; i < np; ++i) {
        float e = 0.0f, c = 0.0f;
        for (int k = L.start[i]; k <= L.end[i]; ++k) {
            e += L.q[2 * k] * L.q[2 * k] + L.q[2 * k + 1] * L.q[2 * k + 1];
            if (k < L.end[i]) c += L.q[2 * k] * L.q[2 * k + 2] + L.q[2 * k + 1] * L.q[2 * k + 3];
        }
        L.E[i] = e;
        L.C[i] = c;
    }
    L.np = np;
    L.filled = true;
    ++L.version;
    h.settled = 0;
}

// Turn a partial's phase by `turns` (one hop at frequency f is f / overlap turns). P is the
// partial's phase at the frame CENTRE, and frame centres are one hop apart, so a glide needs
// nothing else. (An extra half turn per bin of frequency change - the frame-start view - made
// overlapping frames of a fast glide disagree: -20 dB at 1.3 bins per hop.)
void Spectral::turn(float* p, float turns) const {
    turns -= float(floorInt(turns));
    const float x = turns * float(kTurnSize);
    int j = int(x);
    if (j >= kTurnSize) j = kTurnSize - 1;
    const float fr = x - float(j);
    const float cr = turnTable_[2 * j] + fr * (turnTable_[2 * j + 2] - turnTable_[2 * j]);
    const float ci = turnTable_[2 * j + 1] + fr * (turnTable_[2 * j + 3] - turnTable_[2 * j + 1]);
    const float pr = p[0], pi = p[1];
    const float nr = pr * cr - pi * ci, ni = pr * ci + pi * cr;
    const float k = 1.5f - 0.5f * (nr * nr + ni * ni);  // keep |P| at 1
    p[0] = nr * k;
    p[1] = ni * k;
}

// Add partial i of L, moved by `shift` bins, scaled by weight, into out. Per bin the layer holds
// z = loudness x phase relative to the partial (the window's (-1)^k removed), so the output is
// P z (-1)^m, and a fractional shift interpolates z between neighbouring bins.
template <class Sink>
void Spectral::renderShiftedT(const Layer& L, int i, float shift, float weight, Sink&& sink) const {
    const int half = n_ / 2;
    const int a = L.start[i], b = L.end[i];
    float Pr = L.P[2 * i] * weight, Pi = L.P[2 * i + 1] * weight;
    const float* z = L.q;
    const int nsh = floorInt(shift);
    const float fr0 = shift - float(nsh);
    if (fr0 <= 1e-6f) {  // whole bins: the region as it is
        const int lo = std::max(1, a + nsh), hi = std::min(half - 1, b + nsh);
        float sPr = (lo & 1) ? -Pr : Pr, sPi = (lo & 1) ? -Pi : Pi;  // (-1)^m folded into P
        for (int m = lo; m <= hi; ++m) {
            const int k = m - nsh;
            const float zr = z[2 * k], zi = z[2 * k + 1];
            sink(m, sPr * zr - sPi * zi, sPr * zi + sPi * zr);
            sPr = -sPr;
            sPi = -sPi;
        }
        return;
    }
    // Output bin m reads source position m - shift = j + fr (j = m - nsh - 1): z interpolated
    // between bins j and j + 1; the first output bin has only bin a to its right, the last only b
    // to its left. Interpolation softens the lobe (up to ~1 dB at half a bin): the partial is
    // scaled back to its own energy, in closed form: |(1-f) z_j + f z_j+1|^2 summed over the
    // output = ((1-f)^2 + f^2) E + 2 f (1-f) C.
    const float fr = 1.0f - fr0, hh = fr0;
    const float eOut = (hh * hh + fr * fr) * L.E[i] + 2.0f * fr * hh * L.C[i];
    if (eOut > 1e-30f) {
        const float k = std::min(2.0f, std::sqrt(L.E[i] / eOut));
        Pr *= k;
        Pi *= k;
    }
    auto put = [&](int m, float zr, float zi) {
        if (m < 1 || m >= half) return;
        const float sr = (m & 1) ? -Pr : Pr, si = (m & 1) ? -Pi : Pi;
        sink(m, sr * zr - si * zi, sr * zi + si * zr);
    };
    put(a + nsh, fr * z[2 * a], fr * z[2 * a + 1]);  // j = a - 1: outside
    const int lo = std::max(1, a + nsh + 1), hi = std::min(half - 1, b + nsh);
    float sPr = (lo & 1) ? -Pr : Pr, sPi = (lo & 1) ? -Pi : Pi;
    for (int m = lo; m <= hi; ++m) {
        const int j = m - nsh - 1;
        const float zr = hh * z[2 * j] + fr * z[2 * j + 2];
        const float zi = hh * z[2 * j + 1] + fr * z[2 * j + 3];
        sink(m, sPr * zr - sPi * zi, sPr * zi + sPi * zr);
        sPr = -sPr;
        sPi = -sPi;
    }
    put(b + nsh + 1, hh * z[2 * b], hh * z[2 * b + 1]);  // j = b, j + 1 outside
}

void Spectral::renderShifted(const Layer& L, int i, float shift, float weight, float* out) const {
    renderShiftedT(L, i, shift, weight, [out](int m, float vr, float vi) {
        out[2 * m] += vr;
        out[2 * m + 1] += vi;
    });
}

// The partials worth rendering: audible (within 80 dB of the loudest) and above Thin's threshold.
// Rebuilt only when Thin moved or the layer was captured again. The others are not touched at all
// (their phase rests; one that Thin lets back in fades in from zero, so that is never heard).
void Spectral::refreshActive(Layer& L) const {
    if (L.actThin == thin_ && L.actVer == L.version) return;
    const float thr = thin_ > 0.0f ? -90.0f * (1.0f - thin_) : -1e9f;
    int na = 0;
    for (int i = 0; i < L.np; ++i)
        if (L.aud[i] && L.rel[i] > thr) L.act[na++] = i;
    L.nact = na;
    L.actThin = thin_;
    L.actVer = L.version;
}

// How far the morph has reached a partial at axis position u, for overall amount t.
float Spectral::tLocal(float u, float t) const {
    const float x = frontDown_ ? 1.0f - u : u;
    return std::clamp((t * (1.0f + frontW_) - x) / frontW_, 0.0f, 1.0f);
}

// Partner tables for the pair (x, y): nearest partial in log frequency, both ways. Paired partials
// that choose each other share a phase; the one that is silent at the moment takes the other's.
void Spectral::match(Chan& h, int x, int y, float t) {
    ++stats_.matches;
    Layer& X = h.layers[x];
    Layer& Y = h.layers[y];
    // nearest significant partner (partials and the significant lists are in frequency order)
    int j = 0;
    for (int i = 0; i < X.np; ++i) {
        while (j + 1 < Y.nsig && std::fabs(Y.l2[Y.sig[j + 1]] - X.l2[i]) <= std::fabs(Y.l2[Y.sig[j]] - X.l2[i])) ++j;
        h.mXY[i] = Y.sig[j];
    }
    int i = 0;
    for (int k = 0; k < Y.np; ++k) {
        while (i + 1 < X.nsig && std::fabs(X.l2[X.sig[i + 1]] - Y.l2[k]) <= std::fabs(X.l2[X.sig[i]] - Y.l2[k])) ++i;
        h.mYX[k] = X.sig[i];
    }
    for (int k = 0; k < Y.np; ++k) {
        const int p = h.mYX[k];
        if (h.mXY[p] != k) continue;  // not mutual
        // phase and last frequency both: the next turn's frequency-change term must match too
        if (t < 0.5f) {
            Y.P[2 * k] = X.P[2 * p];
            Y.P[2 * k + 1] = X.P[2 * p + 1];
            Y.lastF[k] = X.lastF[p];
        } else {
            X.P[2 * p] = Y.P[2 * k];
            X.P[2 * p + 1] = Y.P[2 * k + 1];
            X.lastF[p] = Y.lastF[k];
        }
    }
    h.matchX = x;
    h.matchY = y;
    h.verX = X.version;
    h.verY = Y.version;
}

// The frozen render, in parts: part 0 also does the per-hop set-up (morph glide, which layers,
// shift glide, partner tables) and clears the output; each part renders its share of the partials.
// A fully frozen channel renders in three parts over its otherwise idle FFT / analysis steps and the
// compose step, so no host block carries the whole render (on the SSP a dense morph at N 16384 is
// ~70 % of a block in one piece).
void Spectral::renderBegin(Chan& h) {
    h.rx = -1;
    for (RoomDot& d : h.dotsW) d = {};
    // hops since the last frozen frame (1 while moving, up to R_ while held): phases and glides
    // advance by that much
    const int64_t el = std::clamp<int64_t>(h.rFrame - h.rendFrame, 1, 1 << 20);
    h.rendFrame = h.rFrame;
    h.rExtra = int(el - 1);

    // glide the position
    const float ga = glideSec_ <= 0.0f ? 1.0f : std::min(1.0f, float(el * hop_) / (glideSec_ * sr_));
    const float before = h.morph;
    h.morph += ga * (h.morphTarget - h.morph);
    if (std::fabs(h.morphTarget - h.morph) < 1e-5f) h.morph = h.morphTarget;
    if (h.morph != before) h.settled = 0;  // moving: the loudness loop holds (see inverseJob)

    // the two filled layers around the position (empty layers are stepped over)
    const float pos = h.morph;
    int x = -1, y = -1;
    for (int l = std::min(kLayers - 1, int(std::floor(pos))); l >= 0; --l)
        if (h.layers[l].filled) { x = l; break; }
    for (int l = std::max(0, int(std::ceil(pos))); l < kLayers; ++l)
        if (h.layers[l].filled) { y = l; break; }
    if (x < 0) x = y;
    if (y < 0) y = x;
    if (x < 0) return;  // nothing captured: silence
    float t = x == y ? 0.0f : std::clamp((pos - float(x)) / float(y - x), 0.0f, 1.0f);
    if (t >= 1.0f) {
        x = y;
        t = 0.0f;
    }
    if (t > 0.0f) {
        Layer& X = h.layers[x];
        Layer& Y = h.layers[y];
        if (h.matchX != x || h.matchY != y || h.verX != X.version || h.verY != Y.version) match(h, x, y, t);
    }

    // Shift: every partial's frequency times one ratio (gliding ~30 ms, no zipper)
    const float sa = std::min(1.0f, float(el * hop_) / (0.03f * sr_));
    if (h.shiftCur != shift_) h.settled = 0;  // gliding: the loudness loop holds
    h.shiftCur += sa * (shift_ - h.shiftCur);
    if (std::fabs(shift_ - h.shiftCur) < 1e-4f) h.shiftCur = shift_;
    h.rShiftOct = h.shiftCur * (1.0f / 12.0f);
    h.rRatio = h.rShiftOct == 0.0f ? 1.0f : fastExp2(h.rShiftOct);
    refreshActive(h.layers[x]);
    if (y != x) refreshActive(h.layers[y]);
    h.rx = x;
    h.ry = y;
    h.rt = t;
}

void Spectral::renderFrozen(Chan& h, int lo, int hi, int den) {
    if (lo == 0) renderBegin(h);
    if (h.rx < 0) return;
    const int x = h.rx, y = h.ry;
    const float t = h.rt, shiftOct = h.rShiftOct, ratio = h.rRatio;
    const float over = 1.0f / float(overlap_);

    // drift: advance one partial's wander, return its pitch factor
    const float el = float(h.rExtra + 1);
    const float aW = std::min(1.0f, el * float(hop_) / (0.15f * sr_));
    const uint32_t pNew = uint32_t(std::min(1.0, double(el) * double(hop_) / (0.5 * double(sr_))) * 4294967295.0);
    // frames R_ hops apart: first catch the phase up over the hops in between (at the last frequency)
    const float gap = float(h.rExtra) * over;
    const float depth = driftDepth_;
    auto wander = [&](Layer& L, int i) -> float {
        if (depth <= 0.0f) return 1.0f;
        if (xorshift(h.rng) < pNew) L.wt[i] = float(int32_t(xorshift(h.rng))) * (1.0f / 2147483648.0f);
        L.w1[i] += aW * (L.wt[i] - L.w1[i]);
        L.w2[i] += aW * (L.w1[i] - L.w2[i]);
        return 1.0f + depth * L.w2[i];
    };

    Layer& X = h.layers[x];
    const int x0 = X.nact * lo / den, x1 = X.nact * hi / den;
    if (t <= 0.0f) {  // one layer as captured
        for (int ai = x0; ai < x1; ++ai) {
            const int i = X.act[ai];
            if (gap > 0.0f) turn(&X.P[2 * i], X.lastF[i] * gap);
            // drift moves the partial (lobe and phase together), so frames agree
            const float f = X.f[i] * ratio * wander(X, i);
            X.lastF[i] = f;
            const float gain = partialGain(X, i, X.l2[i] + shiftOct);
            if (gain > 0.0f) emit(h, X, i, f - X.f[i], gain, X.l2[i]);  // Thin's silent ones: phase only
            turn(&X.P[2 * i], f * over);
        }
        return;
    }

    Layer& Y = h.layers[y];
    const float flow = flow_;
    for (int ai = x0; ai < x1; ++ai) {
        const int i = X.act[ai];
        const int j = h.mXY[i];
        if (gap > 0.0f) turn(&X.P[2 * i], X.lastF[i] * gap);
        const float tl = tLocal(X.u[i], t);
        // log2 of the frequency on its way to the partner, then the frequency (exp2 only mid-glide)
        float lf, fb;
        if (tl <= 0.0f || flow <= 0.0f) {
            lf = X.l2[i];
            fb = X.f[i];
        } else if (tl >= 1.0f && flow >= 1.0f) {
            lf = Y.l2[j];
            fb = Y.f[j];
        } else {
            lf = X.l2[i] + flow * tl * (Y.l2[j] - X.l2[i]);
            fb = fastExp2(lf);
        }
        const float f = fb * ratio * wander(X, i);
        X.lastF[i] = f;
        if (tl < 1.0f) {
            const float gain = (1.0f - tl) * partialGain(X, i, lf + shiftOct);
            if (gain > 0.0f) emit(h, X, i, f - X.f[i], gain, lf);
        }
        turn(&X.P[2 * i], f * over);
    }
    const int y0 = Y.nact * lo / den, y1 = Y.nact * hi / den;
    for (int ak = y0; ak < y1; ++ak) {
        const int k = Y.act[ak];
        const int i = h.mYX[k];
        if (gap > 0.0f) turn(&Y.P[2 * k], Y.lastF[k] * gap);
        const float tl = tLocal(X.u[i], t);  // the partner's position, so a pair moves together
        float lf, fb;
        if (tl >= 1.0f || flow <= 0.0f) {
            lf = Y.l2[k];
            fb = Y.f[k];
        } else if (tl <= 0.0f && flow >= 1.0f) {
            lf = X.l2[i];
            fb = X.f[i];
        } else {
            lf = Y.l2[k] + flow * (1.0f - tl) * (X.l2[i] - Y.l2[k]);
            fb = fastExp2(lf);
        }
        // a mutual pair wanders as one (X's wander; this hop's if X's part came first)
        const float wf = h.mXY[i] == k ? 1.0f + depth * X.w2[i] : wander(Y, k);
        const float f = fb * ratio * wf;
        Y.lastF[k] = f;
        if (tl > 0.0f) {
            const float gain = tl * partialGain(Y, k, lf + shiftOct);
            if (gain > 0.0f) emit(h, Y, k, f - Y.f[k], gain, lf);
        }
        turn(&Y.P[2 * k], f * over);
    }
}

// Tilt and Thin without Blur (the common case): two passes, four bins per NEON instruction.
// Pass 1: power, gain (tilt), shaped power and the loudest; pass 2: Thin's soft gate and the output.
void Spectral::shapeLiveFast(Chan& h, float* o, float l) {
    const int half = n_ / 2;
    const float* s = h.spec;
    float* gn = h.gain;
    float* pe = h.smag;  // scratch here (Blur is off; it re-initialises when it comes on)
    h.blurOn = false;
    if (tilt_ != tiltFor_) {
        for (int k = 1; k < half; ++k) tiltTab_[k] = fastExp2(std::clamp(tilt_ * octOf_[k], -6.0f, 6.0f));
        tiltFor_ = tilt_;
    }
    const bool tilt = tilt_ != 0.0f, thin = thin_ > 0.0f;
    float maxP = 0.0f;
#if SORA_NEON
    float32x4_t mx = vdupq_n_f32(0.0f);
    const float32x4_t one = vdupq_n_f32(1.0f);
    for (int k = 0; k < half; k += 4) {  // bin 0 holds DC / Nyquist, fixed after the loops
        const float32x4x2_t v = vld2q_f32(s + 2 * k);
        const float32x4_t p = vmlaq_f32(vmulq_f32(v.val[0], v.val[0]), v.val[1], v.val[1]);
        const float32x4_t g = tilt ? vld1q_f32(tiltTab_ + k) : one;
        float32x4_t e = vmulq_f32(p, vmulq_f32(g, g));
        if (k == 0) e = vsetq_lane_f32(0.0f, e, 0);
        vst1q_f32(gn + k, g);
        vst1q_f32(pe + k, e);
        mx = vmaxq_f32(mx, e);
    }
    float32x2_t m2 = vpmax_f32(vget_low_f32(mx), vget_high_f32(mx));
    m2 = vpmax_f32(m2, m2);
    maxP = vget_lane_f32(m2, 0);
#else
    for (int k = 1; k < half; ++k) {
        const float p = s[2 * k] * s[2 * k] + s[2 * k + 1] * s[2 * k + 1];
        const float g = tilt ? tiltTab_[k] : 1.0f;
        gn[k] = g;
        pe[k] = p * g * g;
        maxP = std::max(maxP, pe[k]);
    }
#endif
    const bool gate = thin && maxP > 0.0f;
    const float thr = gate ? std::pow(10.0f, -9.0f * (1.0f - thin_)) * maxP : 0.0f;  // -90 .. 0 dB
    const float inv = gate ? 1.0f / (3.0f * thr) : 0.0f;                               // soft over 6 dB
#if SORA_NEON
    const float32x4_t vl = vdupq_n_f32(l), vthr = vdupq_n_f32(thr), vinv = vdupq_n_f32(inv);
    const float32x4_t zero = vdupq_n_f32(0.0f), three = vdupq_n_f32(3.0f), two = vdupq_n_f32(2.0f);
    for (int k = 0; k < half; k += 4) {
        float32x4_t g = vmulq_f32(vld1q_f32(gn + k), vl);
        if (gate) {
            float32x4_t x = vmulq_f32(vsubq_f32(vld1q_f32(pe + k), vthr), vinv);
            x = vminq_f32(vmaxq_f32(x, zero), one);
            g = vmulq_f32(g, vmulq_f32(vmulq_f32(x, x), vmlsq_f32(three, two, x)));  // x^2 (3 - 2x)
        }
        float32x4x2_t v = vld2q_f32(s + 2 * k);
        v.val[0] = vmulq_f32(v.val[0], g);
        v.val[1] = vmulq_f32(v.val[1], g);
        vst2q_f32(o + 2 * k, v);
    }
#else
    for (int k = 1; k < half; ++k) {
        float g = gn[k] * l;
        if (gate) {
            const float x = std::clamp((pe[k] - thr) * inv, 0.0f, 1.0f);
            g *= x * x * (3.0f - 2.0f * x);
        }
        o[2 * k] = g * s[2 * k];
        o[2 * k + 1] = g * s[2 * k + 1];
    }
#endif
    o[0] = l * s[0];
    o[1] = l * s[1];
}

// Tilt and Thin for one partial at log2 frequency (in bins) log2f.
float Spectral::partialGain(const Layer& L, int i, float log2f) const {
    float g = 1.0f;
    if (thin_ > 0.0f) {  // first: most partials of a dense sound end here at 0, and are not rendered
        const float thr = -90.0f * (1.0f - thin_);  // dB below the loudest partial
        const float x = std::clamp((L.rel[i] - thr) * (1.0f / 6.0f), 0.0f, 1.0f);
        if (x <= 0.0f) return 0.0f;
        g = x * x * (3.0f - 2.0f * x);
    }
    if (tilt_ != 0.0f) g *= fastExp2(std::clamp(tilt_ * (log2f + binLog2k_), -6.0f, 6.0f));  // 6 dB/oct
    return g;
}

// Tilt, Thin and Blur on the live spectrum (s) into o, scaled by l. Gains per bin, live phases kept.
// Blur smooths each bin's power over time (up to 4 s); where the input has (nearly) gone there is
// no live phase left, so such a bin continues at its blurred level with a random phase (a soft,
// slightly diffuse tail). Thin then keeps what lies above a threshold below the loudest bin.
void Spectral::shapeLive(Chan& h, float* o, float l) {
    if (blur_ <= 0.0f) {
        shapeLiveFast(h, o, l);
        return;
    }
    const int half = n_ / 2;
    const float* s = h.spec;
    float* gn = h.gain;  // per bin: the gain, negative = a tail bin (|gain| scales sqrt(smag))
    if (tilt_ != tiltFor_) {  // tilt table, rebuilt only when tilt moved
        for (int k = 1; k < half; ++k) tiltTab_[k] = fastExp2(std::clamp(tilt_ * octOf_[k], -6.0f, 6.0f));
        tiltFor_ = tilt_;
    }
    const bool blur = blur_ > 0.0f, tilt = tilt_ != 0.0f;
    const float aB = blur ? std::min(1.0f, float(hop_) / (4.0f * blur_ * blur_ * sr_)) : 1.0f;
    if (blur && !h.blurOn)
        for (int k = 1; k < half; ++k) h.smag[k] = s[2 * k] * s[2 * k] + s[2 * k + 1] * s[2 * k + 1];
    h.blurOn = blur;
    float maxP = 0.0f;
    for (int k = 1; k < half; ++k) {
        const float p = s[2 * k] * s[2 * k] + s[2 * k + 1] * s[2 * k + 1];
        const float tg = tilt ? tiltTab_[k] : 1.0f;
        float pe;  // the power this bin will have
        if (blur) {
            h.smag[k] += aB * (p - h.smag[k]);
            if (p * 1e6f < h.smag[k]) {  // tail
                gn[k] = -tg;
                pe = h.smag[k] * tg * tg;
            } else {
                gn[k] = tg * std::sqrt(h.smag[k] / p);
                pe = h.smag[k] * tg * tg;
            }
        } else {
            gn[k] = tg;
            pe = p * tg * tg;
        }
        maxP = std::max(maxP, pe);
    }
    if (thin_ > 0.0f && maxP > 0.0f) {
        const float thr = std::pow(10.0f, -9.0f * (1.0f - thin_)) * maxP;  // -90 dB .. 0 dB
        const float inv = 1.0f / (3.0f * thr);                             // soft over 6 dB
        for (int k = 1; k < half; ++k) {
            const float g = gn[k];
            const float pe = (g < 0.0f ? h.smag[k] : s[2 * k] * s[2 * k] + s[2 * k + 1] * s[2 * k + 1]) * g * g;
            const float x = std::clamp((pe - thr) * inv, 0.0f, 1.0f);
            gn[k] = g * x * x * (3.0f - 2.0f * x);
        }
    }
    o[0] = l * s[0];
    o[1] = l * s[1];
    for (int k = 1; k < half; ++k) {
        const float g = gn[k];
        if (g >= 0.0f) {
            o[2 * k] = l * g * s[2 * k];
            o[2 * k + 1] = l * g * s[2 * k + 1];
        } else {
            const uint32_t r = xorshift(h.rng) >> 20;  // 0..4095: a random phase
            const float m = -l * g * randGain_ * std::sqrt(h.smag[k]);
            o[2 * k] = m * turnTable_[2 * r];
            o[2 * k + 1] = m * turnTable_[2 * r + 1];
        }
    }
}

void Spectral::inverseJob(Chan& h) {
    Prof prof(prof_, Profile::ComposeTotal);
    if (!h.active) {
        std::memset(h.bands, 0, sizeof(h.bands));
        return;
    }
    ++stats_.inverseJobs;
    // a frozen frame still to come in the synth step: its measurements here, out of that quarter
    if (h.fdue[hopCount_ & 1] && h.fPrep != hopCount_) frozenPrep(h, int(hopCount_ & 1));

    const int n = n_;
    float* o = h.frame;
    const float* s = h.spec;
    // shaping the live sound (Tilt, Thin, Blur, unless "Shape" is set to frozen only)
    const bool shape = shapeLive_ && (tilt_ != 0.0f || thin_ > 0.0f || blur_ > 0.0f);
    if (!shape) h.blurOn = false;
    if (!h.frozen) h.morph = h.morphTarget;  // live: the position follows the control (glides only while frozen)

    if (h.frozen) {
        // loudness loop (not in Room: an output there mixes several channels): only while fully
        // frozen, over at least a hop of output. Average the power, then take the gain from the
        // average (averaging gains is biased up on fluctuating sounds).
        h.settled = h.g >= 1.0f && !roomNow_ ? h.settled + 1 : 0;
        if (h.settled <= overlap_) {  // changing: drop what was measured, hold the gain
            h.wetPow = 0.0;
            h.wetCount = 0;
        } else if (autoLevel_ && h.wetCount >= hop_) {
            const float raw = float(h.wetPow / double(h.wetCount)) / (h.loud * h.loud);
            const float a = std::min(1.0f, float(hop_) / (0.5f * sr_));  // ~0.5 s
            h.rawAvg = h.rawAvg < 0.0f ? raw : h.rawAvg + a * (raw - h.rawAvg);
            if (h.rawAvg > 1e-12f && h.target > 1e-12f) {
                const float want = std::clamp(std::sqrt(h.target / h.rawAvg), 0.25f, 4.0f);
                h.loud += (want - h.loud) * std::min(1.0f, 4.0f * a);
            }
            h.wetPow = 0.0;
            h.wetCount = 0;
        }
    }

    // The live part (the frozen one has its own stream, see synthStep): gone once fully frozen.
    const float l = !h.specValid ? 0.0f : h.frozen ? 1.0f - h.g : 1.0f;
    const bool bandsNow = ++h.bandsCount >= bandsEvery_;
    if (bandsNow) h.bandsCount = 0;
    if (l <= 0.0f) {
        h.liveOn = false;
        if (bandsNow) {
            std::memset(h.bandsL, 0, sizeof(h.bandsL));
            mergeBands(h);
        }
        return;
    }
    h.liveOn = true;
    if (!shape) {
        // Identity: the windowed input in h.frame is what the inverse FFT would give back (x N),
        // so the synth step adds it straight into the overlap-add, weighted by l.
        h.identity = true;
        h.liveScale = l;
        if (bandsNow) {
            Prof pb(prof_, Profile::Bands);
            bandsOf(h.bandsL, s, l);
            mergeBands(h);
        }
        return;
    }
    h.identity = false;
    shapeLive(h, o, l);
    if (bandsNow) {
        Prof pb(prof_, Profile::Bands);
        bandsOf(h.bandsL, o, 1.0f);
        mergeBands(h);
    }
    (void)n;
}

// For the screen: the loudest bin per display column, relative to a full-scale sine (a sine of
// amplitude A peaks at A N / 4 with Hann). About 20 times a second is plenty for a display.
void Spectral::bandsOf(float* bd, const float* o, float scale) const {
    std::memset(bd, 0, sizeof(float) * size_t(kBands));
    const int half = n_ / 2;
    const float norm = 16.0f * scale * scale / (float(n_) * float(n_));
    for (int k = 1; k < half; ++k) {
        const int c = colOf_[k];
        if (c < 0) continue;
        const float p = (o[2 * k] * o[2 * k] + o[2 * k + 1] * o[2 * k + 1]) * norm;
        if (p > bd[c]) bd[c] = p;
    }
}

// What the output plays: its live part and its frozen stream, the louder per column.
void Spectral::mergeBands(Chan& h) {
    for (int k = 0; k < kBands; ++k) h.bands[k] = std::max(h.bandsL[k], h.bandsF[k]);
    ++bandsSeq_;
}

// This output's frozen frame (rendered during the last hop): inverse FFT, then overlap-add into the
// frozen stream together with its Hann^2, which the output divides by. Frames every hop or every
// R_ hops then both come out at the right level, and so does any mix of the two.
void Spectral::frozenFrame(Chan& h) {
    const int par = int(hopCount_ & 1);
    if (h.fPrep != hopCount_) frozenPrep(h, par);
    frozenSynth(h, par);
    h.fdue[par] = false;
}

void Spectral::frozenPrep(Chan& h, int par) {
    h.fPrep = hopCount_;
    const int n = n_, ring = 2 * n;
    const int start = int((jobBase_ + hop_) & int64_t(ring - 1));
    const int first = std::min(n, ring - start);
    if (h.busUsed[par]) {
        const float* b = h.bus[par];
        if (!h.fRoom[par] && h.fW[par] > 1e-6f) {
            // Parseval: a stationary signal of power P analysed with Hann gives sum |X|^2 =
            // P N^2 3/16 over the bins 1..N/2-1: the power this spectrum stands for (unweighted).
            float e = -(b[0] * b[0] + b[1] * b[1]);  // the loop adds bins 0..N/2-1; DC/Nyquist are not bins
            for (int k = 0; k < n; ++k) e += b[k] * b[k];
            const float w = h.fW[par];
            h.target = float(2.0 * e / (0.375 * double(n) * double(n))) / (w * w);
        }
        if (hopCount_ - h.bandsFHop >= bandsEvery_) {
            h.bandsFHop = hopCount_;
            Prof pb(prof_, Profile::Bands);
            bandsOf(h.bandsF, b, 1.0f);
            mergeBands(h);
        }
    } else if (hopCount_ - h.bandsFHop >= bandsEvery_) {
        h.bandsFHop = hopCount_;
        std::memset(h.bandsF, 0, sizeof(h.bandsF));
        mergeBands(h);
    }
    // the frame counts in the normalisation even when it is silent here (its partials went to
    // other outputs), so the frames around it are not turned up
    Prof po(prof_, Profile::OverlapAdd);
    float* nm = h.fnorm;
    const float* w2 = wsq_;
    for (int j = 0; j < first; ++j) nm[start + j] += w2[j];
    for (int j = first; j < n; ++j) nm[j - first] += w2[j];
}

// This output's frozen frame (rendered during the last hop): inverse FFT, overlap-added into the
// frozen stream, which the output divides by the frames' Hann^2 (frozenPrep). Frames every hop or
// every R_ hops then both come out at the right level, and so does any mix of the two.
void Spectral::frozenSynth(Chan& h, int par) {
    if (!h.busUsed[par]) return;
    const int n = n_, ring = 2 * n;
    const int start = int((jobBase_ + hop_) & int64_t(ring - 1));
    const int first = std::min(n, ring - start);
    float* b = h.bus[par];
    {
        Prof pf(prof_, Profile::FftInverse);
        fft_.inverse(b, b);
    }
    Prof po(prof_, Profile::OverlapAdd);
    float* acc = h.facc;
    const float* fw = fwin_;
    for (int j = 0; j < first; ++j) acc[start + j] += b[j] * fw[j];
    for (int j = first; j < n; ++j) acc[j - first] += b[j] * fw[j];
    std::memset(b, 0, sizeof(float) * size_t(n));
    h.busUsed[par] = false;
}

void Spectral::synthStep(Chan& h) {
    if (!h.active) return;
    if (h.fdue[hopCount_ & 1]) frozenFrame(h);
    if (!h.liveOn) return;
    h.liveOn = false;
    const int n = n_;
    float* o = h.frame;
    // identity frame: the windowed input is what the inverse FFT would give back (divided by N)
    const float scale = h.identity ? float(n) * h.liveScale : 1.0f;
    if (!h.identity) {
        Prof pf(prof_, Profile::FftInverse);
        fft_.inverse(o, o);
    }
    h.identity = false;
    Prof po(prof_, Profile::OverlapAdd);

    // The frame ending at T covers output times [T + hop, T + hop + N): see latency().
    const int ring = 2 * n;
    const int start = int((jobBase_ + hop_) & int64_t(ring - 1));
    const int first = std::min(n, ring - start);
    float* ola = h.ola;
    const float* syn = synthesis_;
    if (scale == 1.0f) {
        for (int j = 0; j < first; ++j) ola[start + j] += o[j] * syn[j];
        for (int j = first; j < n; ++j) ola[j - first] += o[j] * syn[j];
    } else {
        for (int j = 0; j < first; ++j) ola[start + j] += o[j] * (scale * syn[j]);
        for (int j = first; j < n; ++j) ola[j - first] += o[j] * (scale * syn[j]);
    }
}

}  // namespace sora
