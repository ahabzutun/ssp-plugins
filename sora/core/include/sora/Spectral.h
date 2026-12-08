// Spectral: Sora's engine. Four channels, each with its own short-time spectrum (STFT), its own
// freeze, and four frozen layers (A-D) it can morph through.
//
// Timing. Every channel analyses a frame of N samples every hop = N / overlap samples. A frame's
// work is FFT, analysis, compose and inverse FFT (+ the frozen stream's render and inverse FFT);
// the transforms run in pieces (Fft's split transforms), and each hop all active channels' pieces
// are spread over the hop by their expected cost, so every host block carries about the same work
// (rebuildSchedule). process() splits host blocks at step times, so the output is the same for any
// block size.
//
// Latency: N + hop samples (all channels share one frame grid). The dry signal for Mix is delayed by the same amount.
//
// Capture. The forward job keeps a running average (`capture` frames) of each bin's power and of
// its phase advance per hop, X[m] * conj(X[m-1]). A capture turns that into a layer of PARTIALS:
// every local maximum of the loudness is a partial that owns the bins around it (split at the
// quietest bin between two peaks), with an exact frequency (peak bin + the measured deviation,
// clamped to half a bin), its phase, and each bin's loudness and phase relative to the peak.
// The window's alternating sign is factored out of the bin phases, so a partial can be shifted by
// any fraction of a bin and stays one clean shape.
//
// Playing. A partial turns by its frequency each hop (a table lookup, no trig per bin); all its bins
// turn with it (phase locking). Drift lets each partial's pitch wander slowly (a few cents).
//
// Morph (a movement through the spectral topography). Position 0..3 scans A, B, C, D; between two
// layers X and Y every partial of X is paired with the nearest partial of Y (log frequency) and
// vice versa. A FRONT sweeps across log frequency (up or down, width from a hard edge to the whole
// spectrum at once): where it has passed, a partial has morphed. FLOW sets how far partials glide
// in frequency toward their partner while morphing (0 = stay and crossfade, 1 = glide all the
// way); paired partials share one phase, so they never cancel.
//
// Loudness: a frozen channel measures its output power and corrects its gain over ~0.5 s toward the
// power its rendered spectrum stands for (Parseval).
//
// All memory is allocated in prepare(); process() and the setters allocate nothing.
#pragma once

#include <cstdint>

#include "sora/Fft.h"

namespace sora {

constexpr int kChannels = 4;
constexpr int kLayers = 4;
constexpr int kMinSize = 1024;
constexpr int kMaxSize = 16384;
constexpr int kBands = 160;  // spectrum display columns, 20 Hz .. 20 kHz on a log axis

struct SpectralConfig {
    int size = 8192;  // FFT size N: power of two, kMinSize..kMaxSize
    int overlap = 8;  // 4, 8 or 16
};

class Spectral {
public:
    Spectral();
    ~Spectral();
    Spectral(const Spectral&) = delete;
    Spectral& operator=(const Spectral&) = delete;

    // Allocates. Not on the audio thread. Returns false (and keeps the old setup) for a bad config.
    bool prepare(float sampleRate, const SpectralConfig& config);
    void reset();  // clears all audio state, freezes and layers, keeps settings
    // Where this engine's step grid starts within a hop (0..1, default 0). Several instances in one
    // patch start together; different phases keep their FFT steps out of each other's blocks.
    // Resets the engine (call it right after prepare).
    void setGridPhase(float fraction);

    int size() const { return n_; }
    int hop() const { return hop_; }
    int overlap() const { return overlap_; }
    int latency() const { return n_ + hop_; }
    float sampleRate() const { return sr_; }

    // ---- settings (audio thread, cheap) ----
    void setFreeze(int ch, bool on);
    void setActive(int ch, bool on);    // inactive: no FFT work, output = dry (delayed)
    void setCapture(float frames);      // 1..16: averaging time constant in frames
    void setFade(float seconds);        // live <-> frozen crossfade, 0.005..10 s
    void setDrift(float amount);        // 0..1: slow pitch wander per partial, up to +-60 cents
    void setMix(float wet);             // 0..1
    // Freeze grabs: true = a rising freeze captures into the layer under the morph position;
    // false = freeze plays the stored layers (and captures only when a channel has none).
    void setFreezeCaptures(bool on) { freezeCaptures_ = on; }

    // layers and morph
    void requestCapture(int ch, int layer);  // captured at the channel's next analysis
    void clearLayer(int ch, int layer);
    bool layerFilled(int ch, int layer) const;
    int layerPartials(int ch, int layer) const;  // significant partials (within 45 dB), 0 = empty
    void setMorph(float position);           // 0..3 = A..D, all channels
    void setMorph(int ch, float position);   // one channel (CV per channel)
    void setMorphGlide(float seconds);       // smoothing of the position, 0..5 s
    void setFront(float width);              // 0 = hard edge .. 1 = whole spectrum at once
    void setFlow(float amount);              // 0 = crossfade in place .. 1 = glide to the partner
    void setFrontDown(bool down);            // front moves from high to low frequencies
    void setAutoLevel(bool on) { autoLevel_ = on; }  // the frozen loudness loop (default on)

    // shaping (milestone 4). Tilt and Thin act on live and frozen sound alike (per bin / per
    // partial), Blur on the live sound (spectral sustain), Shift on the frozen partials.
    void setTilt(float tilt);       // -1..1 = -6..+6 dB per octave around 1 kHz
    void setThin(float thin);       // 0 = all .. 1 = only the strongest (soft 6 dB knee)
    void setBlur(float blur);       // 0..1: each bin's level decays over up to 4 s (live phases)
    // A frozen sound that moves (strong drift, a morph or shift glide, a fade, Room) gets a new frame
    // every `hops` hops (1 = every hop; a still one every overlap / 4). 2 halves the render while it
    // moves; the frozen stream normalises itself, so any spacing plays at the right level.
    void setMoveEvery(int hops) { moveEvery_ = hops < 1 ? 1 : hops; }
    void setShift(float semitones); // frozen partials, -48..48, glides ~30 ms
    // false: Tilt / Thin / Blur shape only the frozen sound; live channels then pass through with
    // no inverse FFT at all (about half a live channel's work)
    void setShapeLive(bool on) { shapeLive_ = on; }

    // Room (milestone 5a). On: frozen partials leave their own channel and are placed around the
    // quad ring of outputs (FL, FR, RR, RL clockwise). Each starts at its channel's speaker, Spread
    // fans the partials out by pitch (0 = on the speaker .. 1 = low to high once around), Rotate
    // turns the whole field. Constant-power panning between the two neighbouring outputs; only the
    // outputs set with setOutput take part (with two, the ring is just those two). Live sound stays
    // on its channel. The frozen loudness loop is off while Room is on.
    void setRoom(bool on) { room_ = on; }
    void setSpread(float spread);       // 0..1
    void setRotate(float rate);         // -1..1 = -0.25..0.25 turns per second
    void setOutput(int ch, bool on);    // outputs Room may place partials on (default all)

    // the spectrum of what each channel plays: kBands columns, power relative to a full-scale
    // sine (1 = 0 dBFS), updated every hop. Read from another thread: may tear, display only.
    const float* bands(int ch) const;
    uint32_t bandsSeq() const { return bandsSeq_; }

    // Where each channel's frozen partials sit in the room, for the screen: the loudest partial per
    // pitch slot (slot = position on the log-frequency axis, 20 Hz .. Nyquist), with its place on
    // the ring (turns clockwise from the front; without Room: its own speaker) and its power
    // relative to a full-scale sine (0 = none). Updated with every frozen frame; may tear.
    struct RoomDot {
        float turn = 0.0f;
        float level = 0.0f;
    };
    static constexpr int kRoomSlots = 48;
    const RoomDot* roomDots(int ch) const;

    // ---- frosts (milestone 5b) ----
    // The input a layer was captured from (the frames its averages covered, at most 2N samples):
    // captureAudio on it gives the layer back, at any size. Copies up to maxLen samples into dst and
    // returns how many (0: none - empty, or the layer came from captureAudio). A capture on the
    // audio thread may overwrite it meanwhile: compare layerVersion before and after.
    int layerSource(int ch, int layer, float* dst, int maxLen) const;
    uint32_t layerVersion(int ch, int layer) const;
    // Offline (an engine that is not running): analyse x (looped when shorter than the averaging
    // needs) into ch / layer, averaging `frames` frames (1..16). False when x is empty.
    bool captureAudio(int ch, int layer, const float* x, int len, int frames = 16);
    // Offline: ch / layer played frozen (no drift, no shaping, no Room) into out, `count` samples,
    // starting once the freeze is complete. Leaves the engine reset.
    void renderLayer(int ch, int layer, float* out, int count);
    // Audio thread: take donor's layer dch / dlayer (an engine of the same size and rate) as ch /
    // layer at the next hop boundary; the donor gets the old one in exchange. Several layers may be
    // queued at once (one donor can hold all sixteen). Keep the donor alive while importPending() -
    // nothing else may use it meanwhile.
    void importLayer(int ch, int layer, Spectral* donor, int dch, int dlayer);
    bool importPending() const;

    // In place: io[ch] holds channel ch's input and receives its output (n samples each).
    void process(float* const* io, int n);

    // ---- state for the screen and tests ----
    bool frozen(int ch) const;
    float freezeAmount(int ch) const;  // 0 = live, 1 = fully frozen
    float morphPosition(int ch) const; // the smoothed position the channel plays
    struct Stats {
        uint64_t forwardJobs = 0;
        uint64_t forwardSkipped = 0;  // frozen channels that needed no analysis
        uint64_t inverseJobs = 0;
        uint64_t captures = 0;
        uint64_t matches = 0;         // partner tables rebuilt (layer pair changed)
        uint64_t renderFrames = 0;    // frozen frames rendered, and in them:
        uint64_t renderPartials = 0;  // ... partials visited
        uint64_t renderBins = 0;      // ... bins written
    };
    const Stats& stats() const { return stats_; }

    // Profiling for the bench: thread CPU seconds per part of the work (null = off, the default).
    struct Profile {
        enum Part { Samples, ForwardTotal, FftForward, Analysis, Render, ComposeTotal, Bands, FftInverse, OverlapAdd,
                    Capture, Match, RenderSetup, kParts };
        double seconds[kParts] = {};
        double worst[kParts] = {};  // the slowest single call
        uint64_t count[kParts] = {};
    };
    void setProfile(Profile* p) { prof_ = p; }

private:
    struct Layer;
    struct Chan;
    void release();
    void runSamples(float* const* io, int offset, int count);
    void forwardBegin(Chan& c);           // step 0: analyse this hop or not; window
    void forwardPiece(Chan& c, int part); // step 7: the FFT in 8 pieces
    void analysisStep(Chan& c);  // step 1: averages, captures, freeze start (or the frozen render)
    void analyse(Chan& c);
    void inverseJob(Chan& c);    // step 2: compose the live part: shaping, loudness loop, display bands
    void synthBegin(Chan& c);    // step 3: what the live part's synthesis does this hop
    void synthPiece(Chan& c, int part);   // step 8: live inverse FFT + overlap-add in 10 pieces
    void frozenPrep(Chan& c, int par);   // loudness target, bands, normalisation
    void frozenPiece(Chan& c, int part); // step 9: this output's frozen frame, prep + inverse FFT in 11 pieces
    bool moving(const Chan& c) const;  // frozen sound changing: frozen frames every hop
    void startRender(Chan& c, int parts);
    static constexpr int kRenderParts = 12;
    void frozenSlot(Chan& c, int step, int part);
    void rebuildSchedule();
    int renderCost(const Chan& h) const;  // this hop's frozen render, us at N 16384
    static constexpr int kCaptureParts = 7;
    void captureBegin(Chan& c, int layer);  // in the analysis: the source, then capturePart 0..6
    void capturePart(Chan& c, int part);    // step 10
    void captureFinish(Chan& c);            // all parts now (offline, or a second capture)
    void renderBegin(Chan& c);
    void renderFrozen(Chan& c, int lo, int hi, int den);  // the partials [lo, hi) / den of the way
    void match(Chan& c, int x, int y, float t);
    float tLocal(float u, float t) const;
    void turn(float* p, float turns) const;  // rotate a partial's phase
    void renderShifted(const Layer& L, int i, float shift, float weight, float* out) const;
    void renderTo(const Layer& L, int i, float shift, float weight, float* oa, float* ob, float r) const;
    void hopBegin();  // at each hop boundary: freeze amounts, Room's ring and frame schedule
    static bool eligible(const Chan& h);  // fully frozen: no analysis needed
    void emit(Chan& h, const Layer& L, int i, float shift, float gain, float log2f);
    void refreshActive(Layer& L) const;
    void shapeLive(Chan& c, float* o, float l);
    void shapeLiveFast(Chan& c, float* o, float l);
    void bandsOf(float* dst, const float* spectrum, float scale) const;  // display columns of a spectrum
    void mergeBands(Chan& c);
    float partialGain(const Layer& L, int i, float log2f) const;  // tilt and thin of a partial

    Fft fft_;
    Chan* ch_ = nullptr;
    float* window_ = nullptr;      // analysis Hann, N
    float* synthesis_ = nullptr;   // Hann * overlap-add and 1/N scale, N
    float* fwin_ = nullptr;        // frozen stream: Hann / N, N
    float* wsq_ = nullptr;         // frozen stream: Hann^2 (its normalisation), N
    float* centerRot_ = nullptr;   // e^{i 2 pi k hop / N}, interleaved like a spectrum
    float* turnTable_ = nullptr;   // cos/sin of 4097 points over one turn, interleaved

    float sr_ = 48000.0f;
    int n_ = 0, hop_ = 0, overlap_ = 0, dryLen_ = 0;
    int64_t t_ = 0;
    int64_t jobBase_ = 0;
    int job_ = 0;
    struct Slot {
        int offset;   // samples after jobBase_
        uint8_t ch;
        int8_t step;  // 0..3, render start 5, pieces 7..11, 12 nothing (a share of the hop), -1 = the next hop
        int8_t part;  // the piece (steps 7..11)
    };
    static constexpr int kSlotsPerChan = 18 + 6 + 18 + 11;  // see rebuildSchedule
    Slot sched_[kSlotsPerChan * kChannels + 2] = {};
    int nSched_ = 0;

    float captureFrames_ = 4.0f;
    float captureAlpha_ = 0.25f;
    float fadeSec_ = 0.3f;
    float drift_ = 0.1f;
    float driftDepth_ = 0.0f;  // pitch wander at full swing, as a ratio - 1
    float clampCos_ = 1.0f, clampSin_ = 0.0f;
    float validCos_ = 0.0f;    // a peak deviating more than 0.6 bin is not a partial
    float tilt_ = 0.0f, thin_ = 0.0f, blur_ = 0.0f, shift_ = 0.0f;
    float tiltFor_ = 1e9f;     // tilt the live gain table was built for
    float* tiltTab_ = nullptr; // live tilt gain per bin, N/2 + 1
    float* octOf_ = nullptr;   // per bin: octaves from 1 kHz
    int* colOf_ = nullptr;     // display column per bin (-1: outside 20 Hz .. 20 kHz)
    float binLog2k_ = 0.0f;    // log2(bin width / 1 kHz): octaves from 1 kHz = log2(f_bins) + this
    uint32_t bandsSeq_ = 0;
    int bandsEvery_ = 1;       // display bands every this many hops (~20 per second)
    bool shapeLive_ = true;
    float randGain_ = 1.0f;    // makes up what random-phase bins lose in the overlap-add (Blur's tail)
    float wet_ = 1.0f;
    bool freezeCaptures_ = true;
    bool autoLevel_ = true;
    // Room
    bool room_ = false, roomNow_ = false;  // roomNow_: latched per hop
    int64_t hopCount_ = 0;                 // hops since reset; bus parity = frame & 1
    int renderPar_ = 0;                    // which bus set the frozen render is writing
    struct Import {
        Spectral* donor = nullptr;
        int dch = 0, dlayer = 0;
    };
    Import import_[kChannels][kLayers];
    bool offline_ = false;                 // captureAudio: the layer has no source of its own
    bool keepLayers_ = false;              // renderLayer: reset() keeps the layers
    float dotScale_ = 0.0f;                // 32 / (3 N^2): a lobe's energy as a sine's power
    int R_ = 1;                            // frozen frames: at most this many hops apart (overlap / 4)
    int moveEvery_ = 2;                    // ... and this many while the sound moves (setMoveEvery)
    bool roomDue_ = false;                 // Room: the next hop has a frozen frame
    int64_t roomLast_ = -1000;             // Room: the last hop with a frozen frame
    float spread_ = 0.0f, rotate_ = 0.0f, rotPhase_ = 0.0f;
    bool out_[kChannels] = { true, true, true, true };
    int nSpk_ = 0;
    int spkCh_[kChannels] = {};
    float spkTurn_[kChannels + 1] = {};
    float glideSec_ = 0.05f;
    float frontW_ = 0.3f;
    float flow_ = 1.0f;
    bool frontDown_ = false;
    float uLo_ = 0.0f, uScale_ = 1.0f;  // log-frequency axis: u = (log2 f_bins - uLo) * uScale
    Stats stats_;
    Profile* prof_ = nullptr;
    float gridPhase_ = 0.0f;
};

}  // namespace sora
