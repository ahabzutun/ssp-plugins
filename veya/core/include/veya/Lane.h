// Lane: one channel of Veya's spectral retune (engine A of the low-latency test).
//
// Analysis. Every hop H the last N = 2048 input samples are weighted by an asymmetric window that
// rises over N - F samples and falls over F. The synthesis window only spans the last 2F samples,
// hop H = F / 2 (overlap 4; setEconomy can make it F, overlap 2), so the delay is 2F samples
// whatever N is. Speed picks F:
// Tight 128 (5.3 ms at 48 kHz), Normal 160 (6.7 ms), Wide 256 (10.7 ms).
//
// Per frame: the peaks of the power spectrum (local maxima within 70 dB of the loudest); each owns
// the bins out to the quietest bin towards its neighbours. A peak's true frequency comes in two
// steps: roughly from its bin's phase advance over one hop, X[k] * conj(X_prev[k]) averaged over a
// few frames (as in Sora), then finely from the advance over a long lag of ~27 ms (lagHops_ hops),
// whose phase the rough estimate unwraps. Attraction pulls it toward the tuning's nearest degree; the
// whole region is moved by the rounded bin distance and turned by a phase offset that advances by
// the shift every hop (phase locking). A region that is not moved comes back exactly, so
// attraction 0 returns the input, delayed.
//
// Attraction works up to 8 kHz (kTopHz); the spectrum above passes unchanged and costs nothing.
// The warp curve (Warp.h) moves each peak's true frequency before attraction pulls it to the tuning;
// the band above kTopHz is moved as one block, by the warp's move at kTopHz.
// Attraction 0..2: up to 1 it moves tonal peaks, from 1 to 2 the noisy ones too. Tonal = the
// averaged advance is coherent: its length against the averaged power is near 1 for a steady
// partial and small for noise, whose advance points somewhere new every frame.
//
// Focus 0..1 (times the peak's attraction): that share of a pulled region's energy is handed to an
// oscillator on its note, one per note of the tuning, which plays a pure tone and falls over Ring
// seconds - a bank of tuned resonators the drums strike. The region keeps the rest of its energy.
// Noise peaks wander from frame to frame, so a tone has to belong to the note, not to a peak.
//
// Shaping (Purity, Time, Energy; all off at 0):
//   Purity weighs each peak region by how tonal it is (a stricter test than attraction's): at +1 only
//   the regions of steady partials are left, at -1 only the noisy ones and the band above kTopHz.
//   Whole regions, not main lobes: a tone cut to its main lobe smears (the synthesis window is short).
//   Focus tones count as tone.
//   Time > 0 holds each output bin: it falls over up to 2 s, turning at its bin's frequency, unless a
//   louder value comes (a spectral sustain). Time < 0 keeps only what a bin has above its own
//   recent level (50 ms): steady sound goes, hits stay.
//   Energy tilts the spectrum around 1 kHz (+-3 dB per octave) and squeezes it: + raises quiet bins
//   toward the loudest (up to +12 dB), - pushes them down, more toward both ends of the spectrum.
//
// Attack pass (Edge > 0): a zero-delay onset detector - an envelope that jumps with every peak and
// falls over 10 ms, against the same envelope smoothed over 80 ms - opens a gate on each hit. The
// gate rises over 0.5 ms, holds for Hold and fades over Fade; the dry input times the gate goes
// straight out, so the hit's attack plays at once. The engine's output is muted by the gate's
// largest value over the last 2F samples (the top of the gate until it has been falling for 2F), which takes out its own late copy of the attack and needs
// only past samples: out = edge g x + (1 - edge m) engine.
//
// All memory is allocated in prepare(); process() and the setters allocate nothing.
#pragma once

#include <atomic>
#include <cstdint>

#include "sora/Fft.h"
#include "veya/Tuning.h"
#include "veya/Warp.h"

namespace veya {

constexpr int kN = 2048;           // analysis frame
constexpr int kBins = kN / 2;      // bins 1 .. kBins - 1 are used (DC and Nyquist are dropped)
constexpr int kMaxPeaks = 512;

enum Speed { kTight = 0, kNormal = 1, kWide = 2 };
int futureSamples(Speed s);  // F: 128, 160, 256

struct LaneSettings {
    float attraction = 1.0f;          // 0..2
    float focus = 0.0f;               // 0..1: share of a pulled region's energy that plays as a pure
                                      // tone on its note (noise becomes tone)
    float ring = 0.2f;                // seconds: how long those tones take to fall (by 1/e)
    uint32_t tuningGen = 0;           // changes whenever the tuning's notes change
    float mix = 1.0f;                 // 0 = dry (delayed to match) .. 1 = wet
    const Tuning* tuning = nullptr;   // null = no attraction
    float edge = 0.0f;                // 0..1: how much of each hit's attack passes at once (the module defaults to 1)
    float sensitivity = 0.5f;         // 0..1: onset threshold, 20 dB over the slow envelope .. 4 dB
    float hold = 0.006f;              // seconds the gate stays open
    float fade = 0.025f;              // seconds it takes to close
    const WarpTable* warp = nullptr;  // the warp curve (null = none)
    float glide = 0.0f;               // seconds: how long a peak takes to reach a new target (by 1/e)
    // shaping, each -1 .. +1 (0 = off, and free)
    float purity = 0.0f;              // + keeps tones (steady partials), - keeps noise
    float time = 0.0f;                // + each bin sustains (up to 2 s), - only what jumps stays
    float energy = 0.0f;              // tilt around 1 kHz, and quiet bins raised (+) / lowered (-) at the ends
};

class Lane {
public:
    Lane();
    ~Lane();
    Lane(const Lane&) = delete;
    Lane& operator=(const Lane&) = delete;

    void prepare(float sampleRate, Speed speed = kNormal);  // allocates; not on the audio thread
    void setSpeed(Speed speed);   // cheap: no allocation, no window maths; resets the lane (a short gap)
    // CPU / quality trade-offs (reset the lane): overlap 4 (default) or 2 = half the frames;
    // peaks are looked for down to peakFloorDb under the loudest bin (default 70); quieter ones
    // ride along in a louder neighbour's region
    void setEconomy(int overlap, float peakFloorDb);
    void setGridOffset(int samples);  // the first frame comes this many samples early (lanes spread their frames)
    void reset();

    Speed speed() const { return speed_; }
    int latency() const { return 2 * F_; }  // samples
    int hop() const { return H_; }

    // in and out may be the same buffer
    void process(const float* in, float* out, int n, const LaneSettings& s);

    // last frame, for the screen and tests
    int peaks() const { return lastPeaks_; }
    int moved() const { return lastMoved_; }
    // The notes the tuning snapped the loudest pulled peaks to in the last frame (attraction > 0),
    // loudest first: how many (0 .. 2), their frequency (Hz) and amplitude (1 = full scale)
    int snapNotes() const { return snapN_; }
    float snapHz(int i) const { return snapHz_[i]; }
    float snapAmp(int i) const { return snapAmp_[i]; }
    int notesSounding() const { return lastNotes_; }  // Focus oscillators played in the last hop  // peaks pulled with more than half the attraction
    uint32_t frames() const { return frames_; }
    // attack gate: sample offset of the last onset in the last process() call (-1 = none), and the
    // gate's level now
    int onsetAt() const { return onsetAt_; }
    float gate() const { return gate_; }

    // For the screen (one lane at a time; read from any thread). Every other frame while viewing:
    // the spectrum before and after as kViewBands log-spaced bands over 20 Hz .. 20 kHz (the
    // loudest bin's magnitude in each), and up to kMaxTicks moved peaks (from bin, to bin).
    static constexpr int kViewBands = 160;
    static constexpr int kMaxTicks = 48;
    void setViewing(bool on) { viewing_ = on; }
    float viewIn(int band) const { return viewIn_[band].load(std::memory_order_relaxed); }
    float viewOut(int band) const { return viewOut_[band].load(std::memory_order_relaxed); }
    int viewTicks() const { return nTicks_.load(std::memory_order_relaxed); }
    int tickFrom(int i) const { return tickFrom_[i].load(std::memory_order_relaxed); }
    int tickTo(int i) const { return tickTo_[i].load(std::memory_order_relaxed); }
    float binHz() const { return sr_ / float(kN); }

private:
    void makeWindows(Speed sp);
    void frame(const LaneSettings& s);

    float sr_ = 48000.0f;
    Speed speed_ = kNormal;
    int F_ = 160, H_ = 80;
    int pos_ = 0;           // samples into the current hop
    int gridOffset_ = 0;
    sora::Fft fft_;

    float* waTab_[3] = {};   // analysis window per speed, N
    float* wsTab_[3] = {};   // synthesis window x normalisation per speed, 2F (max 512)
    float ampTab_[3] = {};
    float* wa_ = nullptr;    // the current speed's
    float* ws_ = nullptr;
    float* zeros_ = nullptr; // N zeros: read in place of ring frames older than the last reset
    int framesSinceReset_ = 0;
    float* hist_ = nullptr;  // the last N input samples, written twice (2N) so they are always contiguous
    int histPos_ = 0;
    float* buf_ = nullptr;   // windowed frame / inverse output, N
    float* X_ = nullptr;     // this frame's spectrum (pffft ordered), N
    float* Y_ = nullptr;     // the moved spectrum, N
    float* pw_ = nullptr;    // power per bin, kBins + 1
    float* adv_ = nullptr;   // averaged phase advance over one hop (complex, pffft layout), N
    float* advL_ = nullptr;  // averaged phase advance over lagHops_ hops (complex), N
    float* advC_ = nullptr;  // the long-lag advance averaged slowly (~25 ms), for the tonal test, N
    float* magC_ = nullptr;  // |X| |X_lag| averaged the same way, kBins + 1
    static constexpr int kMaxLag = 20;
    float* ring_[kMaxLag] = {};     // past spectra up to the attraction limit (pffft layout), N each; the last one is the previous frame
    float* magRing_[kMaxLag] = {};  // their |X|, kBins + 1 each
    int lagHops_ = 16;
    int overlap_ = 4;
    float peakFloor_ = 1e-7f;  // power, relative to the loudest bin (70 dB)
    float* acc_ = nullptr;   // overlap-add of the last 2F samples
    float* outq_ = nullptr;  // finished samples, played over the next hop (H)
    float* dry_ = nullptr;   // dry delay line (512)
    int dryPos_ = 0;

    // attack pass
    float fastEnv_ = 0.0f, slowEnv_ = 0.0f;
    bool armed_ = true;
    float gate_ = 0.0f;           // dry gain of the attack pass
    float gateTop_ = 0.0f, lastGate_ = 0.0f;  // the gate's last top (its value before it began to fall)
    int sinceTop_ = 1 << 20;      // samples since it began to fall
    int holdLeft_ = 0;            // samples the gate still holds at 1
    bool rising_ = false;
    int sinceOnset_ = 1 << 20;    // samples since the last onset
    float* gHist_ = nullptr;      // the gate over the last kDryLen samples
    int onsetAt_ = -1;
    // screen
    bool viewing_ = false;
    uint8_t* bandOf_ = nullptr;  // each bin's view band (255 = outside 20 Hz .. 20 kHz)
    std::atomic<float> viewIn_[kViewBands] = {}, viewOut_[kViewBands] = {};
    std::atomic<int> nTicks_{ 0 };
    std::atomic<int> tickFrom_[kMaxTicks] = {}, tickTo_[kMaxTicks] = {};
    int ticks_ = 0, tickF_[kMaxTicks] = {}, tickT_[kMaxTicks] = {};
    void publishView();
    float offTop_ = 0.0f;         // phase offset of the band above kTopHz, moved as one block by the warp
    // shaping
    void shape(const LaneSettings& s, float loud);
    float* inGain_ = nullptr;     // per input bin: the warp's Size gain times Purity's, kBins + 1
    float* hold_ = nullptr;       // Time > 0: the held output spectrum (complex), N
    float* env_ = nullptr;        // Time < 0: each bin's recent magnitude, kBins + 1
    float* octs_ = nullptr;       // Energy: each bin's octaves from 1 kHz (-5.6 .. 4.4), kBins + 4
    float* ends_ = nullptr;       // Energy: how far toward an end of the spectrum (0 at 1 kHz .. 1)

    // peaks of this and the previous frame (sorted by bin)
    struct Peak {
        int bin;
        float dbin;  // target - true frequency, bins
        float tbin;  // target frequency, bins
        float off;   // phase offset, radians (output - input at the peak bin)
    };
    Peak* cur_ = nullptr;
    Peak* prev_ = nullptr;
    int nPrev_ = 0;
    int* bounds_ = nullptr;  // region starts, kMaxPeaks + 1
    // per-peak scratch for the frame's passes: kPQSlots arrays of kPQ floats, and each peak's predecessor
    static constexpr int kPQ = kMaxPeaks + 4, kPQSlots = 19;
    static constexpr float kNoSnap = -1e9f;
    int snapN_ = 0;
    float snapHz_[2] = {}, snapAmp_[2] = {};
    float* pq_ = nullptr;
    int* bestOf_ = nullptr;
    // Focus: one oscillator per note of the tuning (60 Hz .. kTopHz)
    static constexpr int kMaxNotes = 512;
    void buildNotes(const Tuning* t, uint32_t gen);
    int nearestNote(float cents) const;
    void playNotes(const LaneSettings& s);
    const Tuning* noteTuning_ = nullptr;
    uint32_t noteGen_ = ~0u;
    int nNotes_ = 0;
    float noteCents_[kMaxNotes] = {};  // cents above the root, ascending
    float noteStep_[kMaxNotes] = {};   // radians per sample
    float noteCos_[kMaxNotes] = {}, noteSin_[kMaxNotes] = {};  // one sample's turn
    float notePh_[kMaxNotes] = {};     // phase at the start of the next hop's output
    float noteBuf_[256] = {};          // the tones for the next hop (H <= 128)
    int onIdx_[kMaxNotes] = {};         // this hop's sounding notes, their start level and ramp
    float onA0_[kMaxNotes + 4] = {}, onDa_[kMaxNotes + 4] = {};
    bool notesOn_ = false;
    float noteAmp_[kMaxNotes] = {};
    float oldCents_[kMaxNotes] = {}, oldAmp_[kMaxNotes] = {}, oldPh_[kMaxNotes] = {};  // across a rebuild
    float noteE_[kMaxNotes] = {};      // energy handed over this frame
    float ampPerRootEnergy_ = 0.0f;

    float expectStep_ = 0;   // 2 pi H / N
    int lastPeaks_ = 0, lastMoved_ = 0, lastNotes_ = 0;
    uint32_t frames_ = 0;
};

}  // namespace veya
