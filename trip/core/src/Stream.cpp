#include "trip/Stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace trip {

namespace {

int16_t toS16(float v) { return int16_t(std::lrint(std::clamp(v, -1.0f, 1.0f) * 32767.0f)); }

int16_t convert(const uint8_t* p, const WavInfo& w) {
    if (!w.isFloat && w.bits == 16) return int16_t(uint16_t(p[0] | (p[1] << 8)));
    if (!w.isFloat && w.bits == 24) return int16_t(uint16_t(p[1] | (p[2] << 8)));
    if (!w.isFloat && w.bits == 32) return int16_t(uint16_t(p[2] | (p[3] << 8)));
    if (!w.isFloat && w.bits == 8) return int16_t((int(p[0]) - 128) << 8);
    if (w.isFloat && w.bits == 32) {
        float v;
        std::memcpy(&v, p, 4);
        return toS16(v);
    }
    double v;
    std::memcpy(&v, p, 8);
    return toS16(float(v));
}

constexpr float kS16 = 1.0f / 32768.0f;

}  // namespace

// ---------------------------------------------------------------- sources

FileLoopSource::~FileLoopSource() {
    if (f_) std::fclose(f_);
}

bool FileLoopSource::open(const std::string& path, std::string& error) {
    f_ = std::fopen(path.c_str(), "rb");
    if (!f_) {
        error = "cannot open " + path;
        return false;
    }
    if (!readWavInfo(f_, info_, error)) return false;
    if (info_.sampleRate != 48000) {
        error = "loop is not 48 kHz (rebuild the pack): " + path;
        return false;
    }
    frames_ = info_.frames;
    stereo_ = info_.channels >= 2;
    const size_t slash = path.find_last_of('/');
    name_ = slash == std::string::npos ? path : path.substr(slash + 1);
    raw_.resize(size_t(kChunkFrames) * size_t(info_.blockAlign));
    return frames_ > 0;
}

int FileLoopSource::read(int64_t frame, int count, int16_t* dst) {
    count = int(std::min<int64_t>(count, frames_ - frame));
    count = std::min(count, kChunkFrames);
    if (count <= 0) return 0;
    if (std::fseek(f_, long(info_.dataOffset + frame * info_.blockAlign), SEEK_SET) != 0) return 0;
    const size_t got = std::fread(raw_.data(), size_t(info_.blockAlign), size_t(count), f_);
    const int bps = info_.bits / 8;
    for (size_t i = 0; i < got; ++i) {
        const uint8_t* p = raw_.data() + i * size_t(info_.blockAlign);
        const int16_t l = convert(p, info_);
        dst[2 * i] = l;
        dst[2 * i + 1] = stereo_ ? convert(p + bps, info_) : l;
    }
    return int(got);
}

MemoryLoopSource::MemoryLoopSource(const Audio& a, std::string name) {
    frames_ = a.frames();
    stereo_ = a.stereo;
    name_ = std::move(name);
    data_.resize(size_t(frames_) * 2);
    for (int64_t i = 0; i < frames_; ++i) {
        data_[size_t(2 * i)] = toS16(a.l[size_t(i)]);
        data_[size_t(2 * i + 1)] = toS16(a.r[size_t(i)]);
    }
}

int MemoryLoopSource::read(int64_t frame, int count, int16_t* dst) {
    count = int(std::min<int64_t>(count, frames_ - frame));
    if (throttle > 0) count = std::min(count, throttle);
    if (count <= 0) return 0;
    std::memcpy(dst, data_.data() + 2 * frame, size_t(count) * 4);
    return count;
}

// ---------------------------------------------------------------- tap

Tap::Tap() : ring_(size_t(kRingFrames) * 2, 0) {}

double Tap::available() const {
    return double(written_.load(std::memory_order_acquire) - k_) - frac_;
}

void Tap::advance(int frames) {
    k_ += frames;
    idx_ += frames;
    while (idx_ >= kRingFrames) idx_ -= kRingFrames;
}

int Tap::read(double rate, int n, float* l, float* r) {
    if (!ready()) return 0;
    const int64_t limit = written_.load(std::memory_order_acquire) - 3;  // k + 2 must be written
    const int16_t* ring = ring_.data();
    int i = 0;
    for (; i < n; ++i) {
        if (k_ > limit) break;
        const int i1 = idx_;
        const int i0 = k_ > 0 ? (i1 == 0 ? kRingFrames - 1 : i1 - 1) : i1;
        const int i2 = i1 + 1 == kRingFrames ? 0 : i1 + 1;
        const int i3 = i2 + 1 == kRingFrames ? 0 : i2 + 1;
        const float t = float(frac_);
        for (int c = 0; c < 2; ++c) {
            const float y0 = float(ring[2 * i0 + c]) * kS16, y1 = float(ring[2 * i1 + c]) * kS16;
            const float y2 = float(ring[2 * i2 + c]) * kS16, y3 = float(ring[2 * i3 + c]) * kS16;
            const float c1 = 0.5f * (y2 - y0);
            const float c2 = y0 - 2.5f * y1 + 2.0f * y2 - 0.5f * y3;
            const float c3 = 0.5f * (y3 - y0) + 1.5f * (y1 - y2);
            (c == 0 ? l : r)[i] = ((c3 * t + c2) * t + c1) * t + y1;
        }
        frac_ += rate;
        const int adv = int(frac_);  // rate <= ~2: a small int, a plain VFP conversion
        frac_ -= adv;
        advance(adv);
    }
    if (k_ > 1) released_.store(k_ - 1, std::memory_order_release);
    return i;
}

bool Tap::skip(double frames) {
    if (!ready()) return false;
    if (double(k_) + frac_ + frames + 3.0 > double(written_.load(std::memory_order_acquire))) return false;
    frac_ += frames;
    const int adv = int(frac_);
    frac_ -= adv;
    advance(adv);
    if (k_ > 1) released_.store(k_ - 1, std::memory_order_release);
    return true;
}

void Tap::requestSeek(int64_t loopFrame) {
    k_ = 0;
    idx_ = 0;
    frac_ = 0.0;
    released_.store(0, std::memory_order_relaxed);
    reqFrame_.store(loopFrame, std::memory_order_relaxed);
    reqGenAtomic_.store(++reqGen_, std::memory_order_release);
}

int64_t Tap::loopPosition(int64_t loopLen) const {
    if (loopLen <= 0) return 0;
    return (start_ + k_) % loopLen;
}

double Tap::fill() const {
    return double(written_.load(std::memory_order_relaxed) - released_.load(std::memory_order_relaxed)) /
           double(kRingFrames);
}

int Tap::service(LoopSource& src, int maxFrames) {
    const int64_t len = src.frames();
    if (len <= 0) return 0;
    const uint32_t req = reqGenAtomic_.load(std::memory_order_acquire);
    if (req != ackGen_.load(std::memory_order_relaxed)) {
        start_ = ((reqFrame_.load(std::memory_order_relaxed) % len) + len) % len;
        written_.store(0, std::memory_order_relaxed);
        ackGen_.store(req, std::memory_order_release);
    }
    int64_t written = written_.load(std::memory_order_relaxed);
    const int64_t space = int64_t(kRingFrames) - 8 - (written - released_.load(std::memory_order_acquire));
    if (space < kRefillFrames && written > 0) return 0;  // still full enough: wait for a big read
    int64_t want = std::min<int64_t>(space, maxFrames);
    int total = 0;
    while (want > 0) {
        const int64_t loopFrame = (start_ + written) % len;
        const int64_t ringAt = written % kRingFrames;
        // one read can't cross the loop end or the ring end
        int n = int(std::min({want, len - loopFrame, int64_t(kRingFrames) - ringAt}));
        n = src.read(loopFrame, n, ring_.data() + ringAt * 2);
        if (n <= 0) break;
        written += n;
        want -= n;
        total += n;
        written_.store(written, std::memory_order_release);
    }
    return total;
}

void Tap::startAt(int64_t loopFrame, LoopSource& src) {
    reqGen_ = 0;
    reqGenAtomic_.store(0);
    ackGen_.store(0);
    k_ = 0;
    idx_ = 0;
    frac_ = 0.0;
    released_.store(0);
    reqFrame_.store(loopFrame);
    const int64_t len = std::max<int64_t>(1, src.frames());
    start_ = ((loopFrame % len) + len) % len;
    written_.store(0);
    for (int i = 0; i < 8; ++i)
        if (service(src, kChunkFrames) == 0) break;
}

// ---------------------------------------------------------------- slot stream

SlotStream::SlotStream(std::unique_ptr<LoopSource> src, int64_t startFrame) : src_(std::move(src)) {
    const int64_t len = std::max<int64_t>(1, src_->frames());
    taps[0].startAt(startFrame, *src_);
    taps[1].startAt(startFrame, *src_);  // idle until WANDER seeks it
    taps[2].startAt(startFrame + len / 2, *src_);
}

int SlotStream::service(int maxFramesPerTap) {
    // emptiest tap first. The fill levels change under us (the audio thread keeps releasing
    // frames), so take them once and order that snapshot: sorting on live values gives an
    // inconsistent comparator, and std::sort may then run past the array (this crashed the SSP).
    const double f[3] = {taps[0].fill(), taps[1].fill(), taps[2].fill()};
    int order[3] = {0, 1, 2};
    if (f[order[1]] < f[order[0]]) std::swap(order[0], order[1]);
    if (f[order[2]] < f[order[1]]) std::swap(order[1], order[2]);
    if (f[order[1]] < f[order[0]]) std::swap(order[0], order[1]);
    int total = 0;
    for (int i : order) total += taps[i].service(*src_, maxFramesPerTap);
    return total;
}

}  // namespace trip
