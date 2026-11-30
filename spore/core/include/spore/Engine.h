// Spore engine: one voice of up to 64 partials that move through a room around 4 (or 2) speakers.
// Plain C++17: no JUCE, no SSP code, so the same engine runs on the SSP, in the desktop tests and in
// the offline renderer. Design: the Spore spec (project doc), inspired by Madrona Labs' Sumu.
//
// Per voice: map -> playheads (one per lane) -> spectral shaping -> gate envelopes -> LPGs ->
// bandwidth-enhanced oscillators (sine + noise band) -> Space (positions, Doppler, air, panning) ->
// soft clip -> outputs.
//
// Everything that moves runs at control rate (every kControlBlock samples); per sample only the
// oscillators, the noise and the gain ramps run. Real-time rules as in Surge and Hypha: no
// allocation, no locks, no I/O after prepare(). The map is owned elsewhere and must outlive its use.
#pragma once

#include <array>
#include <cstdint>

#include "kette/Engine.h"  // kette::Rng, Surge's deterministic xorshift dice
#include "spore/Map.h"

namespace spore {

constexpr int kControlBlock = 32;  // samples per control frame
constexpr int kOutputs = 4;        // FL, FR, RL, RR (stereo uses FL, FR)

enum class Loop : int { Off = 0, On, Gate };
enum class Home : int { Ring = 0, Line, Grid, Cluster, Random, Count };
enum class Field : int { Rotate = 0, Orbit, Drift, Wave, Gyre, Count };
enum class Mod : int { Fm = 0, Ring };
enum class Filter : int { Off = 0, Lowpass, Highpass, Bandpass, Count };
enum class ChordMode : int { Snap = 0, Split };

// Chords for the CHORD page: semitones above the root. Snap pulls every partial to the nearest of
// these notes (any octave); Split shares the partials out between the notes and transposes them.
constexpr int kChordTypes = 16;
const char* chordName(int type);
int chordNotes(int type, const int** semitones);  // returns the count

constexpr int kFmLanes = 16;  // FM runs on the lowest 16 partials only (the upper ones would alias, and it saves CPU)

struct Settings {
    // play
    float pitch = 0.0f;     // semitones, added to V/Oct (0 = the map's own pitch)
    float fine = 0.0f;      // cents
    float time = 1.0f;      // playhead rate, -4..4 (1 = as recorded, 0 = frozen, < 0 backwards)
    float position = 0.0f;  // 0..1, offset into the map
    // spectrum
    float tilt = 0.0f;     // dB per octave above the fundamental, -12..12
    float oddEven = 0.0f;  // -1 (odd harmonics removed) .. 0 .. 1 (even harmonics removed)
    int count = kLanes;    // lanes that sound, 1..64 (from the lowest)
    float stretch = 0.0f;  // -1..1, inharmonic stretch of partial frequencies
    // map
    Loop loop = Loop::On;
    bool hold = false;   // FREEZE: on the rising edge the partials are captured (pitch, level, noise,
                         // normalised); while on, that snapshot is the sound: gates and pulses
                         // play it, pitch / V/Oct transpose it, Time / Loop / Position are ignored
    float slew = 0.0f;   // 0..1, smooths frame steps
    float skew = 0.0f;   // -1..1, high lanes run slower (<0) or faster (>0) than low ones
    float noise = 1.0f;  // 0..2, scales the map's bandwidth
    // gate
    float attack = 0.01f;  // seconds
    float decay = 0.8f;    // seconds to -60 dB after the gate falls
    float spread = 0.0f;   // -1..1, high partials decay faster (<0) or slower (>0)
    bool lpg = true;       // vactrol-style gates; closing dulls the partial
    // pulses: on each pulse() every lane fires by chance; the chance is a bell over the lanes
    bool pulses = false;
    float pulseAmount = 0.5f;  // 0..1, the chance at the top of the bell
    float pulseCenter = 0.3f;  // 0..1, lowest .. highest lane
    float pulseWidth = 0.3f;   // 0.02..1, width of the bell (1 = nearly flat)
    // Mod: FM = phase modulation on each of the lowest kFmLanes partials (ratio to the partial);
    // Ring = one ring modulator on the whole sound (ratio to the fundamental): nearly free
    Mod mod = Mod::Fm;
    float modRatio = 2.0f;  // 0.25..8
    float modIndex = 0.0f;  // 0..1 (0 = off: no cost). Ring: the mix of the ring-modulated sound
    // spectral filter: a gain per partial from its played frequency (control rate: no per-sample cost)
    Filter filter = Filter::Off;
    float cutoff = 4.0f;    // octaves above the played fundamental, -2..8 (follows V/Oct)
    float slope = 24.0f;    // dB per octave, 6..48
    float resonance = 0.0f; // 0..1: a peak at the cutoff, up to +12 dB
    // spectral shaping (SHAPE page): on the whole spectrum at once, at control rate
    float formant = 0.0f;   // octaves, -2..2: the spectrum's colour (its envelope) moved up / down, pitch kept
    float shift = 0.0f;     // -1..1 x the played fundamental, added to every partial: inharmonic, metallic
    float contrast = 0.0f;  // -1..1: flatten (<0) or sharpen (>0) the spectrum, loudness kept
    float blur = 0.0f;      // 0..1: neighbouring partials smeared into each other
    // chord (CHORD page): the spectrum morphs into a chord
    float chord = 0.0f;     // 0..1: how far (0 = the sound as it is)
    int chordType = 4;      // 0..kChordTypes-1 (4 = major)
    ChordMode chordMode = ChordMode::Snap;
    int chordRoot = 0;      // semitones, the chord's root above / below the played pitch
    float shimmer = 0.0f;   // 0..1, slow random detune of every partial (up to +-25 cents): no per-sample cost
    // space
    Field field = Field::Rotate;
    bool freeze = false; // the field stops; partials keep their places (FREEZE button)
    float speed = 0.1f;  // field speed, -1..1 (rotate: turns per second)
    float theta = 0.0f;  // radians, turns the whole field
    float scale = 1.0f;  // 0..2, spreads (>1) or gathers (<1) partials around the listener
    Home home = Home::Ring;
    float distance = 0.3f;  // 0..1, how strongly distance quietens
    float doppler = 0.3f;   // 0..1
    float air = 0.3f;       // 0..1, extra loss on high partials far away
    // out
    float level = 0.5f;
    float drive = 0.0f;  // 0..1, soft clip
    bool quad = true;    // false: stereo on outputs 1-2
    bool limiter = true;     // a look-ahead limiter before the outputs (linked across all four)
    float ceilingDb = -6.0f; // -24..0 dB of full scale (1.0 = 5 V): nothing louder comes out
    float image = 0.5f;  // 0..1: left/right timing cue, the far side hears a partial up to 0.7 ms later
    uint32_t seed = 1;
};

class Engine {
public:
    void prepare(float sampleRate);
    void set(const Settings& s);  // once per block, audio thread
    void setMap(const Map* map);  // audio thread; nullptr = silence
    void setVoct(float semitones) { voct_ = semitones; }  // from the V/Oct input or MIDI
    void setCutoffCv(float octaves) { cutoffCv_ = octaves; }  // from the Cutoff input (1 V/oct)
    void gate(bool on);           // rising edge restarts the playheads
    void resetSpace();            // partials back home
    int pulse();                  // one pulse round (on the pulse clock): returns how many lanes fired
    float pulseChance(int lane) const;  // the bell, 0..1 (for the screen and tests)

    // Writes n samples into out[0..3] (replaces what is there). Stereo mode writes 0 to 2 and 3.
    void render(float* const* out, int n);

    // state for the screen and the CV outputs
    struct Lane {
        float x = 0, y = 0;  // room position: listener at 0,0, speakers at (+-1, +-1), +y = front
        float amp = 0;       // current loudness
        float freq = 0;      // Hz as played
        float noise = 0;     // 0..1
        float pulse = 0;     // 0..1, the lane's pulse envelope (for a flash on screen)
    };
    const std::array<Lane, kLanes>& lanes() const { return view_; }
    float envelope() const { return envOut_; }   // summed lane amplitude
    float centroid() const { return centroid_; } // amplitude-weighted frequency, Hz (0 when silent)
    float lower() const { return loOut_; }       // summed amplitude of lanes 1-32
    float upper() const { return hiOut_; }       // summed amplitude of lanes 33-64
    float fundamental() const { return map_ ? map_->fundamental : 0.0f; }
    float playhead() const { return head_[0]; }  // seconds since the gate (lane 0)
    bool gateHigh() const { return gate_; }
    bool frozen() const { return frozen_; }
    float limiterDb() const { return limDb_; }  // gain reduction in the last render, dB (<= 0)
    // the captured partials (64 each; amplitude 0 = none), and putting a saved capture back (audio
    // thread; FREEZE must be on in the settings for it to play)
    void frozenSpectrum(float* freq, float* amp, float* bw) const;
    void restoreFrozen(const float* freq, const float* amp, const float* bw);

private:
    void control();  // one control frame
    void homes();    // home positions for settings_.home
    void speakerGains(float x, float y, float* g) const;

    float sr_ = 48000.0f;
    Settings settings_;
    const Map* map_ = nullptr;
    float voct_ = 0.0f, cutoffCv_ = 0.0f;
    bool gate_ = false, gateRise_ = false;
    int ctrlLeft_ = 0;
    uint32_t homeSeed_ = 0;
    int homeShape_ = -1;
    kette::Rng rng_;

    // per lane (structure of arrays)
    std::array<float, kLanes> head_{};                  // playhead, seconds since the gate
    std::array<float, kLanes> mf_{}, ma_{}, mb_{};      // slewed map values
    std::array<float, kLanes> env_{}, lpg_{};           // envelope, LPG level
    std::array<float, kLanes> oc_{}, os_{}, rc_{}, rs_{};  // oscillator state + rotation per sample
    std::array<float, kLanes> sine_{}, nz_{};           // sine / noise share of the lane
    std::array<uint32_t, kLanes> noiseState_{};
    std::array<float, kLanes> noiseLp_{};
    std::array<float, kLanes> px_{}, py_{}, hx_{}, hy_{}, vx_{}, vy_{};  // position, home, velocity
    std::array<float, kLanes> radius_{};                // distance to the listener (Doppler)
    std::array<float, kLanes> phase_{};                 // per-lane field phase (orbit, wave)
    std::array<float, kLanes> dop_{};                   // smoothed Doppler ratio
    std::array<float, kLanes> fx_{}, fy_{};             // drift: smoothed random force
    std::array<float, kLanes> pulseEnv_{};              // pulse envelope
    std::array<bool, kLanes> pulseUp_{};                // pulse envelope still rising
    std::array<float, kLanes> mc_{}, ms_{}, mrc_{}, mrs_{};  // modulator state + rotation
    std::array<bool, kLanes> modOn_{};                  // modulator runs for this lane
    std::array<float, kLanes> shim_{};                  // shimmer: smoothed random, about +-1
    float ringC_ = 1.0f, ringS_ = 0.0f, ringRc_ = 1.0f, ringRs_ = 0.0f;  // ring modulator
    bool ringOn_ = false;
    // freeze: the captured partials
    std::array<float, kLanes> fzF_{}, fzA_{}, fzB_{};
    bool frozen_ = false;
    bool fzEmpty_ = true;  // nothing was sounding at the capture: keep reading the map, try again
    void capture();
    std::array<std::array<float, kOutputs>, kLanes> g_{}, dg_{};  // gain per speaker + ramp step
    std::array<float, kLanes> pc_{}, ps_{};             // timing cue: phase offset per side, cos / sin of half of it
    std::array<float, kLanes> shF_{}, shA_{};           // the shaped spectrum: frequency (Hz, before Doppler), level
    void shapeSpectrum(int live, float fund, float pitchMul);
    // limiter: 1.5 ms look-ahead (delay lines), sliding minimum of the gain each sample needs,
    // fast attack within the look-ahead, ~150 ms release
    static constexpr int kLimBuf = 512;  // > look-ahead at up to 192 kHz
    void limit(float* o0, float* o1, float* o2, float* o3, int n, float drivePre);
    std::array<std::array<float, kLimBuf>, kOutputs> limDelay_{};
    std::array<float, kLimBuf> limReq_{};
    std::array<int64_t, kLimBuf> limQ_{};  // monotonic queue of sample indices (sliding minimum)
    int limQHead_ = 0, limQSize_ = 0;
    int64_t limN_ = 0;
    int limAhead_ = 72;
    float limGain_ = 1.0f, limAtk_ = 0.1f, limRel_ = 0.0001f, limDb_ = 0.0f;
    float noiseSm_ = -1.0f, noiseK_ = 0.02f;  // Noise, squared and glided at control rate
    std::array<bool, kLanes> active_{};
    float fieldTime_ = 0.0f;
    // cached from the settings (set()): per lane and per frame constants
    std::array<float, kLanes> rate_{}, decayMul_{}, orbitC_{}, orbitS_{};
    float attackK_ = 1.0f, slewK_ = 1.0f, dopK_ = 1.0f, lpgUp_ = 1.0f, lpgDown_ = 1.0f;
    float rotC_ = 1.0f, rotS_ = 0.0f;
    void cache(const Settings& old, bool all);
    float noiseA_ = 0.0f, noiseScale_ = 1.0f;

    std::array<Lane, kLanes> view_{};
    float envOut_ = 0.0f, centroid_ = 0.0f, loOut_ = 0.0f, hiOut_ = 0.0f;
};

}  // namespace spore
