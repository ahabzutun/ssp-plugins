// Digital degrade for Trip's four room channels: what a bad MP3 or a broken video call does to
// sound, made the way those things make it rather than with plain bit-crushing.
//
//   RATE   sample-and-hold down to 24 / 16 / 12 / 8 kHz after a deliberately cheap lowpass:
//          narrowband, with some aliasing left in
//   CODEC  spectral frames (1024 points, hop 512, sine window: 21 ms, the smeared attacks of long
//          codec frames) in 25 bands. Bands far below the loudest one drop out, and once out they
//          stay out for 40-300 ms; at higher settings bands above 2 kHz also drop at random: the
//          rectangular tiles of a starved codec. Bins are quantised coarsely relative to their band
//          (quiet bins vanish: holes, swirl), the top closes in as the bitrate falls. Each front /
//          rear pair is coded as mid / side, the side much more coarsely (joint stereo).
//   LOSS   a digital connection failing, in the order a call fails:
//          - first water: higher bins get scrambled phases and wobbling levels, small bands blink
//            out (the "splishing" of a starved decoder)
//          - 20 ms packets lost in bursts (Gilbert-Elliott); a lost packet is concealed the way
//            decoders do it, the last good spectrum with new random phases, fading into silence
//            if the burst lasts (a watery wash rather than a robot)
//          - the jitter buffer running dry: stutters (8-40 ms repeated 2-8 times, with hard edges
//            from 0.6); from 0.35 spectral freezes (the last good spectrum held as a smeared, still
//            wash for 0.3-2 s while its top edge glides); from 0.5 stuck-buffer tones (0.25-2 ms
//            looped for 0.1-0.8 s: beeping harmonics over a dropout)
//          - the pumping of a call app's noise gate and auto-gain
//   MIX    dry / wet; the dry path is delayed by the frames' latency so the two don't comb
//
// Latency: 1024 samples (21 ms) while the degrade is on. Off = bypass (no latency); switching
// crossfades over 20 ms.
//
// Real-time: everything is sized in the constructor; process() allocates nothing.
#pragma once

#include <array>
#include <complex>
#include <cstdint>
#include <vector>

#include "kette/Engine.h"  // kette::Rng

namespace trip {

struct DegradeSettings {
    bool on = false;
    float codec = 0.0f;  // 0 = transparent .. 1 = about 8 kbit/s
    float loss = 0.0f;   // 0 = none .. 1 = a call falling apart
    int rate = 0;        // 0 48k, 1 24k, 2 16k, 3 12k, 4 8k
    float mix = 1.0f;    // 0 dry .. 1 wet
};

class Degrade {
public:
    static constexpr int kN = 1024, kHop = 512, kBins = kN / 2 + 1, kBands = 25;
    static constexpr int kChannels = 4;  // FL FR RL RR; pairs (0,1) and (2,3)

    Degrade();
    ~Degrade();
    Degrade(const Degrade&) = delete;
    Degrade& operator=(const Degrade&) = delete;
    void prepare(float sampleRate, uint32_t seed = 1);
    void set(const DegradeSettings& s) { settings_ = s; }
    // In place on four channels of n samples.
    void process(float* const* ch, int n);

    // for tests / the screen
    uint32_t framesLost() const { return lost_; }
    uint32_t glitches() const { return glitches_; }  // stutters + freezes started
    bool active() const { return active_; }

private:
    using cfloat = std::complex<float>;
    void frame();                                   // one hop: analyse, degrade, resynthesise
    void codec(cfloat* spec, float bandwidthHz, float rangeDb, float quant, float tiles, int* hold);
    void water(cfloat* spec, float amount);         // the splishing
    void scramble(cfloat* spec, const cfloat* from, float gain);  // concealment: magnitudes, new phases
    void maybeGlitch(float loss);                   // at a hop: start a stutter or a freeze?
    void fft(cfloat* x, bool inverse);              // in place on work_ (pffft, complex, kN points)

    float sampleRate_ = 48000.0f;
    DegradeSettings settings_;
    kette::Rng rng_;

    // STFT
    std::vector<float> window_;                     // sine, analysis and synthesis
    void* fftSetup_ = nullptr;                      // PFFFT_Setup
    float* fftScratch_ = nullptr;                   // pffft's work buffer, 2 kN floats, aligned
    std::array<int, kBands + 1> bandEdge_{};        // in bins
    std::array<std::vector<float>, kChannels> in_, acc_, ready_;  // input history, overlap-add, output hop
    std::array<std::vector<float>, kChannels> dry_;  // delay line for the dry signal (kN samples)
    int fill_ = 0, dryPos_ = 0;
    cfloat* work_ = nullptr;                        // one FFT buffer, kN, 16-byte aligned (pffft)
    std::array<std::array<std::vector<cfloat>, 2>, 2> spec_, last_;  // [pair][mid, side], last good frame

    // loss
    bool bad_ = false;                              // Gilbert-Elliott state
    int packetFrame_ = 0;                           // two frames per 20 ms packet
    bool packetLost_ = false;
    float conceal_ = 0.0f;                          // gain of the repeated frame
    int concealFrames_ = 0;
    uint32_t lost_ = 0;
    uint32_t glitches_ = 0;
    std::array<std::array<std::array<int, kBands>, 2>, 2> bandHold_{};  // frames a dropped band stays out
    int freezeLeft_ = 0, freezeTotal_ = 0;          // spectral freeze, in frames
    float freezeCut0_ = 8000.0f, freezeCut1_ = 8000.0f;  // its top edge glides from .. to (Hz)
    bool loopHard_ = false;                         // no crossfades: clicks
    float loopGain_ = 1.0f;
    bool loopTone_ = false;                         // a stuck-buffer tone: softened by a lowpass
    std::array<float, kChannels> toneLp_{};
    std::vector<cfloat> phasors_;                   // 256 unit phasors: random phases without sin/cos
    // the jitter buffer: the wet output's recent past, and a loop playing out of it
    static constexpr int kHist = 76800;             // 1.6 s
    std::array<std::vector<float>, kChannels> hist_;
    int histPos_ = 0;
    int loopStart_ = 0, loopLen_ = 0, loopPos_ = 0, loopLeft_ = 0;  // loopLeft_ > 0: looping
    float loopMix_ = 0.0f;                          // 0 live .. 1 loop (ramped)
    // pumping (gate + auto-gain), shared by the four channels
    float env_ = 0.0f, agc_ = 1.0f, gate_ = 1.0f;

    // rate: lowpass state and sample-and-hold per channel
    std::array<float, kChannels> lp_{}, held_{};
    int holdCount_ = 0;

    // on / off
    bool active_ = false;   // frames are being made
    int warm_ = 0;          // hops made since switching on (the output is valid after two)
    float wet_ = 0.0f;      // 0 = bypass, 1 = degrade (ramped)
};

}  // namespace trip
