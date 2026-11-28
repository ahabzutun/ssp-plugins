// Streaming loops from the card.
//
// A LoopSource is a built loop (a WAV written by the loop builder): a file on the card, or audio
// in memory for tests. A Tap is one playhead into it with its own ring buffer: the worker thread
// fills the ring from the source (wrapping at the loop end, which is seamless by construction),
// the audio thread reads it with cubic interpolation at any speed.
//
// A SlotStream is everything one slot plays: its source and three taps,
//   two "deck" taps (main + the one WANDER prefetches before crossfading to it)
//   one rear tap (the same place, half a loop later, for REAR)
// plus the audio thread's playback state for them.
//
// Threads (single producer, single consumer per tap):
//   worker: SlotStream::service() reads the card into the rings; handles seek requests.
//   audio:  reads, releases what it has played, asks for seeks (Tap::requestSeek).
// The audio thread never touches the file and never waits: when a ring runs dry the slot fades
// out and back in (an underrun, counted for diagnostics).
#pragma once

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "trip/Wav.h"

namespace trip {

constexpr int kRingFrames = 3 * 48000;   // 3 s per tap
constexpr int kChunkFrames = 65536;      // one card read: 256 KB of 16-bit stereo
constexpr int kRefillFrames = kRingFrames / 4;  // refill a ring only when this much is free: a few big
                                                // reads instead of many tiny ones (each tiny read costs
                                                // a seek, a syscall and card interrupts that delay the
                                                // audio thread: at Speed 2 they made 77 % block peaks)

class LoopSource {
public:
    virtual ~LoopSource() = default;
    int64_t frames() const { return frames_; }
    bool stereo() const { return stereo_; }
    const std::string& name() const { return name_; }
    // Reads count frames from frame (no wrap; frame + count <= frames()) as interleaved 16-bit
    // stereo. Returns frames read. Worker thread only.
    virtual int read(int64_t frame, int count, int16_t* dst) = 0;

protected:
    int64_t frames_ = 0;
    bool stereo_ = false;
    std::string name_;
};

// A loop on the card. Any PCM/float WAV works; the loop builder writes 48 kHz 16-bit.
class FileLoopSource : public LoopSource {
public:
    ~FileLoopSource() override;
    bool open(const std::string& path, std::string& error);
    int read(int64_t frame, int count, int16_t* dst) override;

private:
    std::FILE* f_ = nullptr;
    WavInfo info_;
    std::vector<uint8_t> raw_;
};

// A loop in memory (tests, renders without a card).
class MemoryLoopSource : public LoopSource {
public:
    explicit MemoryLoopSource(const Audio& a, std::string name = "memory");
    int read(int64_t frame, int count, int16_t* dst) override;
    // test hook: when > 0, read() delivers at most this many frames per call (a slow card)
    int throttle = 0;

private:
    std::vector<int16_t> data_;  // interleaved stereo
};

class Tap {
public:
    Tap();

    // ---- audio thread
    bool ready() const { return ackGen_.load(std::memory_order_acquire) == reqGen_; }
    double available() const;                // frames ahead of the playhead
    // Reads up to n samples at the playhead (cubic), advancing by rate per sample. Returns how many
    // it read: fewer than n when the ring ran dry (the rest of l / r is left alone).
    // Syncs with the worker once per call, not per sample (memory barriers are dear on the SSP).
    int read(double rate, int n, float* l, float* r);
    bool next(double rate, float& l, float& r) { return read(rate, 1, &l, &r) == 1; }
    bool skip(double frames);                 // advance without reading (inaudible slots)
    void requestSeek(int64_t loopFrame);      // play from there once ready() again
    int64_t loopPosition(int64_t loopLen) const;  // where the playhead is in the loop (UI)

    // ---- worker thread
    // Fills up to maxFrames; returns frames read from the source.
    int service(LoopSource& src, int maxFrames);
    double fill() const;  // 0..1 how full the ring is (worker: emptiest first)
    void startAt(int64_t loopFrame, LoopSource& src);  // before the stream is published: set + prefill

private:
    void advance(int frames);                // whole frames: k_ and its ring index together

    std::vector<int16_t> ring_;              // kRingFrames interleaved stereo
    std::atomic<int64_t> written_{0};        // frames written since the last seek (worker -> audio)
    std::atomic<int64_t> released_{0};      // frames the audio thread is done with (audio -> worker)
    std::atomic<int64_t> reqFrame_{0};
    std::atomic<uint32_t> reqGenAtomic_{0};  // audio -> worker
    std::atomic<uint32_t> ackGen_{0};        // worker -> audio
    uint32_t reqGen_ = 0;                    // audio's copy
    int64_t start_ = 0;                      // loop frame of ring frame 0 (worker writes before ack)
    // audio: playhead = k_ + frac_ frames since start_; idx_ = k_ % kRingFrames, kept in step so no
    // 64-bit division (a library call on 32-bit ARM) runs per sample
    int64_t k_ = 0;
    int idx_ = 0;
    double frac_ = 0.0;
};

class SlotStream {
public:
    // startFrame: where the main tap starts (the rear tap half a loop later). Prefills.
    SlotStream(std::unique_ptr<LoopSource> src, int64_t startFrame);

    LoopSource& source() { return *src_; }
    int64_t length() const { return src_->frames(); }

    // worker: one round of filling, emptiest tap first; returns frames read
    int service(int maxFramesPerTap = kChunkFrames);

    // per-slot settings from the pack (worker sets them before publishing)
    float gain = 1.0f;       // linear
    float angle = 0.0f;      // degrees, 0 = front, + = clockwise (right)
    float distance = 0.3f;   // 0 = a point, 1 = spread over all four speakers

    // ---- audio thread playback state (the engine owns the logic)
    Tap taps[3];             // [main, alt] swap roles on WANDER; [2] = rear
    int main = 0;            // index of the current deck tap
    enum class Wander { Idle, Prefetch, Fade } wander = Wander::Idle;
    double wanderTimer = 0.0;    // samples until the next wander
    double wanderFade = 0.0;     // 0..1 during Fade
    double wanderWait = 0.0;     // samples spent in Prefetch
    float tapGain[3] = {1.0f, 1.0f, 1.0f};  // underrun fades
    float lastL[3] = {}, lastR[3] = {};
    float driftRate = 1.0f;

private:
    std::unique_ptr<LoopSource> src_;
};

}  // namespace trip
