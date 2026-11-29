#include "ahz/Wav.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace ahz {

namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

struct FileCloser {
    void operator()(std::FILE* f) const { if (f) std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

// what the header parser reads from: an open file or bytes in memory
struct Src {
    virtual ~Src() = default;
    virtual size_t read(void* to, size_t n) = 0;
    virtual bool seek(int64_t pos) = 0;
    virtual int64_t tell() = 0;
    virtual int64_t end() = 0;
};

struct FileSrc final : Src {
    explicit FileSrc(std::FILE* f) : f_(f) {}
    size_t read(void* to, size_t n) override { return std::fread(to, 1, n, f_); }
    bool seek(int64_t pos) override { return std::fseek(f_, long(pos), SEEK_SET) == 0; }
    int64_t tell() override { return std::ftell(f_); }
    int64_t end() override {
        std::fseek(f_, 0, SEEK_END);
        return std::ftell(f_);
    }
    std::FILE* f_;
};

struct MemSrc final : Src {
    MemSrc(const uint8_t* b, size_t n) : b_(b), n_(n) {}
    size_t read(void* to, size_t n) override {
        if (pos_ >= n_) return 0;
        const size_t k = std::min(n, n_ - pos_);
        std::memcpy(to, b_ + pos_, k);
        pos_ += k;
        return k;
    }
    bool seek(int64_t pos) override {
        if (pos < 0) return false;
        pos_ = size_t(pos);  // past the end is allowed (as fseek): the next read gets nothing
        return true;
    }
    int64_t tell() override { return int64_t(pos_); }
    int64_t end() override { return int64_t(n_); }
    const uint8_t* b_;
    size_t n_, pos_ = 0;
};

bool parse(Src& s, WavInfo& info, std::string& error) {
    info = WavInfo{};
    uint8_t head[12];
    if (!s.seek(0) || s.read(head, 12) != 12 || std::memcmp(head, "RIFF", 4) != 0 || std::memcmp(head + 8, "WAVE", 4) != 0) {
        error = "not a WAV file";
        return false;
    }
    int format = 0;
    bool haveData = false;
    int64_t dataSize = 0;
    for (;;) {
        uint8_t ch[8];
        if (s.read(ch, 8) != 8) break;
        const uint32_t len = rd32(ch + 4);
        const int64_t body = s.tell();
        if (std::memcmp(ch, "fmt ", 4) == 0 && len >= 16) {
            uint8_t fm[40] = {};
            const size_t want = std::min<size_t>(len, sizeof fm);
            if (s.read(fm, want) != want) break;
            format = rd16(fm);
            info.channels = rd16(fm + 2);
            info.sampleRate = int(rd32(fm + 4));
            info.blockAlign = rd16(fm + 12);
            info.bits = rd16(fm + 14);
            if (format == 0xFFFE && len >= 26) format = rd16(fm + 24);  // WAVE_FORMAT_EXTENSIBLE: the real format
        } else if (std::memcmp(ch, "data", 4) == 0) {
            info.dataOffset = body;
            dataSize = len;
            haveData = true;
            if (format) break;  // fmt seen already: done (data is usually last)
        }
        if (!s.seek(body + int64_t(len) + int64_t(len & 1))) break;  // chunks are padded to even size
    }
    if (!format || !haveData) {
        error = "missing fmt or data chunk";
        return false;
    }
    info.isFloat = format == 3;
    if (!(format == 1 || info.isFloat) || info.channels <= 0 || info.sampleRate <= 0) {
        error = "unsupported WAV format (compressed?)";
        return false;
    }
    const bool okBits = info.isFloat ? (info.bits == 32 || info.bits == 64)
                                     : (info.bits == 8 || info.bits == 16 || info.bits == 24 || info.bits == 32);
    if (!okBits || info.blockAlign < info.channels * info.bits / 8) {
        error = "unsupported bit depth " + std::to_string(info.bits);
        return false;
    }
    // a data size of 0 or past the end (recorders that died mid-take, truncated copies): take what is there
    const int64_t fileEnd = s.end();
    if (dataSize <= 0 || info.dataOffset + dataSize > fileEnd) dataSize = fileEnd - info.dataOffset;
    info.frames = std::max<int64_t>(0, dataSize) / info.blockAlign;
    return true;
}

// frames of interleaved file data -> mono: the channels summed in order, times 1 / channels
void mixToMono(const uint8_t* data, size_t frames, const WavInfo& w, float* out) {
    const int bps = w.bits / 8;
    const float chanScale = 1.0f / float(w.channels);
    for (size_t fr = 0; fr < frames; ++fr) {
        const uint8_t* p = data + fr * size_t(w.blockAlign);
        float sum = 0.0f;
        for (int c = 0; c < w.channels; ++c, p += bps) sum += decodeSample(p, w.bits, w.isFloat);
        out[fr] = sum * chanScale;
    }
}

size_t monoFrames(const WavInfo& w, float maxSeconds) {
    return std::min(size_t(w.frames), size_t(maxSeconds * float(w.sampleRate)));
}

int bytesPer(WavFormat f) { return f == WavFormat::Float32 ? 4 : f == WavFormat::Pcm24 ? 3 : 2; }

void put16(uint8_t*& p, uint16_t v) {
    *p++ = uint8_t(v);
    *p++ = uint8_t(v >> 8);
}
void put32(uint8_t*& p, uint32_t v) {
    *p++ = uint8_t(v);
    *p++ = uint8_t(v >> 8);
    *p++ = uint8_t(v >> 16);
    *p++ = uint8_t(v >> 24);
}

// Header + data, filled chunk by chunk: fill(dst, firstFrame, frames) writes frames * channels * bps bytes.
template <class Fill>
bool writeRaw(const std::string& path, size_t count, int channels, int sampleRate, uint16_t tag, int bps, Fill fill,
              std::string& error, bool atomic) {
    if (channels <= 0) {
        error = "cannot write " + path;
        return false;
    }
    const std::string target = atomic ? path + ".part" : path;
    File f(std::fopen(target.c_str(), "wb"));
    if (!f) {
        error = "cannot write " + path;
        return false;
    }
    const uint32_t frameBytes = uint32_t(channels * bps);
    const uint32_t bytes = uint32_t(count) * frameBytes, pad = bytes & 1;
    uint8_t h[44], *p = h;
    std::memcpy(p, "RIFF", 4), p += 4;
    put32(p, 36 + bytes + pad);
    std::memcpy(p, "WAVEfmt ", 8), p += 8;
    put32(p, 16);
    put16(p, tag);
    put16(p, uint16_t(channels));
    put32(p, uint32_t(sampleRate));
    put32(p, uint32_t(sampleRate) * frameBytes);
    put16(p, uint16_t(frameBytes));
    put16(p, uint16_t(bps * 8));
    std::memcpy(p, "data", 4), p += 4;
    put32(p, bytes);
    std::fwrite(h, 1, sizeof h, f.get());

    constexpr size_t kChunk = 4096;  // frames
    std::vector<uint8_t> buf(kChunk * frameBytes);
    for (size_t at = 0; at < count; at += kChunk) {
        const size_t n = std::min(kChunk, count - at);
        fill(buf.data(), at, n);
        std::fwrite(buf.data(), 1, n * frameBytes, f.get());
    }
    if (pad) std::fputc(0, f.get());
    bool ok = !std::ferror(f.get());
    if (std::fclose(f.release()) != 0) ok = false;
    if (!ok) {
        error = "write failed: " + path;
        return false;
    }
    if (atomic && std::rename(target.c_str(), path.c_str()) != 0) {
        error = "cannot rename to " + path;
        return false;
    }
    return true;
}

// get(frame, channel) -> float, quantised as format says
template <class Get>
bool writeFloats(const std::string& path, size_t count, int channels, int sampleRate, WavFormat format, Get get,
                 std::string& error, bool atomic) {
    uint32_t rng = 0x1234567u;  // the dither's noise, the same sequence for every file
    auto noise = [&] {          // uniform -0.5..0.5 LSB
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return float(rng >> 8) / 16777216.0f - 0.5f;
    };
    const int bps = bytesPer(format);
    auto fill = [&](uint8_t* dst, size_t first, size_t n) {
        for (size_t i = 0; i < n; ++i)
            for (int c = 0; c < channels; ++c) {
                const float v = get(first + i, c);
                switch (format) {
                    case WavFormat::Float32: std::memcpy(dst, &v, 4); break;  // WAV, the SSP and the Mac: little-endian
                    case WavFormat::Pcm16Dither: {
                        const float s = v * 32767.0f + noise() + noise();  // TPDF
                        const int16_t q = int16_t(std::lrint(std::clamp(s, -32768.0f, 32767.0f)));
                        dst[0] = uint8_t(q & 0xff);
                        dst[1] = uint8_t((q >> 8) & 0xff);
                        break;
                    }
                    case WavFormat::Pcm24: {
                        const float x = std::clamp(v, -1.0f, 1.0f);
                        const int32_t q = int32_t(std::lround(x * 8388607.0f));
                        dst[0] = uint8_t(q & 0xff);
                        dst[1] = uint8_t((q >> 8) & 0xff);
                        dst[2] = uint8_t((q >> 16) & 0xff);
                        break;
                    }
                }
                dst += bps;
            }
    };
    return writeRaw(path, count, channels, sampleRate, format == WavFormat::Float32 ? 3 : 1, bps, fill, error, atomic);
}

}  // namespace

float decodeSample(const uint8_t* p, int bits, bool isFloat) {
    if (isFloat) {
        if (bits == 32) {
            uint32_t u = rd32(p);
            float v;
            std::memcpy(&v, &u, 4);
            return v;
        }
        uint64_t u = uint64_t(rd32(p)) | (uint64_t(rd32(p + 4)) << 32);
        double v;
        std::memcpy(&v, &u, 8);
        return float(v);
    }
    switch (bits) {
        case 8: return (float(p[0]) - 128.0f) / 128.0f;
        case 16: return float(int16_t(rd16(p))) / 32768.0f;
        case 24: {
            int32_t v = int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) >> 8;
            return float(v) / 8388608.0f;
        }
        default: return float(int32_t(rd32(p))) / 2147483648.0f;
    }
}

bool readWavInfo(std::FILE* f, WavInfo& info, std::string& error) {
    FileSrc s(f);
    return parse(s, info, error);
}

bool readWavInfo(const std::string& path, WavInfo& info, std::string& error) {
    File f(std::fopen(path.c_str(), "rb"));
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    return readWavInfo(f.get(), info, error);
}

bool parseWavInfo(const uint8_t* bytes, size_t size, WavInfo& info, std::string& error) {
    MemSrc s(bytes, size);
    return parse(s, info, error);
}

double wavSeconds(const std::string& path) {
    WavInfo info;
    std::string error;
    return readWavInfo(path, info, error) ? info.seconds() : 0.0;
}

bool loadWav(const std::string& path, std::vector<std::vector<float>>& channels, int& sampleRate, std::string& error,
             double startSec, double maxSec, int maxChannels) {
    File f(std::fopen(path.c_str(), "rb"));
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    WavInfo info;
    if (!readWavInfo(f.get(), info, error)) return false;
    const int64_t start = std::clamp<int64_t>(int64_t(startSec * info.sampleRate), 0, info.frames);
    int64_t count = info.frames - start;
    if (maxSec > 0.0) count = std::min<int64_t>(count, int64_t(maxSec * info.sampleRate));
    const int nch = maxChannels > 0 ? std::min(maxChannels, info.channels) : info.channels;
    sampleRate = info.sampleRate;
    channels.assign(size_t(nch), std::vector<float>(size_t(count), 0.0f));
    std::fseek(f.get(), long(info.dataOffset + start * info.blockAlign), SEEK_SET);

    const int bps = info.bits / 8;
    constexpr int64_t kBlock = 8192;  // frames per read
    std::vector<uint8_t> buf(size_t(info.blockAlign) * size_t(kBlock));
    int64_t done = 0;
    while (done < count) {
        const int64_t n = std::min<int64_t>(kBlock, count - done);
        const size_t got = std::fread(buf.data(), size_t(info.blockAlign), size_t(n), f.get());
        for (size_t i = 0; i < got; ++i) {
            const uint8_t* p = buf.data() + i * size_t(info.blockAlign);
            for (int c = 0; c < nch; ++c) channels[size_t(c)][size_t(done) + i] = decodeSample(p + c * bps, info.bits, info.isFloat);
        }
        if (got < size_t(n)) {  // short file: keep what we got
            for (auto& ch : channels) ch.resize(size_t(done) + got);
            break;
        }
        done += n;
    }
    return true;
}

bool loadWavMono(const std::string& path, std::vector<float>& mono, float& sampleRate, std::string& error,
                 float maxSeconds) {
    File f(std::fopen(path.c_str(), "rb"));
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    WavInfo info;
    if (!readWavInfo(f.get(), info, error)) return false;
    const size_t frames = monoFrames(info, maxSeconds);
    mono.assign(frames, 0.0f);
    sampleRate = float(info.sampleRate);
    std::fseek(f.get(), long(info.dataOffset), SEEK_SET);
    constexpr size_t kBlock = 8192;
    std::vector<uint8_t> buf(size_t(info.blockAlign) * kBlock);
    for (size_t done = 0; done < frames;) {
        const size_t n = std::min(kBlock, frames - done);
        const size_t got = std::fread(buf.data(), size_t(info.blockAlign), n, f.get());
        mixToMono(buf.data(), got, info, mono.data() + done);
        done += got;
        if (got < n) {
            mono.resize(done);
            break;
        }
    }
    return true;
}

bool decodeWavMono(const uint8_t* bytes, size_t size, std::vector<float>& mono, float& sampleRate, std::string& error,
                   float maxSeconds) {
    WavInfo info;
    if (!parseWavInfo(bytes, size, info, error)) return false;
    const size_t frames = monoFrames(info, maxSeconds);
    mono.assign(frames, 0.0f);
    sampleRate = float(info.sampleRate);
    mixToMono(bytes + info.dataOffset, frames, info, mono.data());
    return true;
}

bool writeWav(const std::string& path, const std::vector<std::vector<float>>& channels, int sampleRate,
              WavFormat format, std::string& error, bool atomic) {
    if (channels.empty()) {
        error = "cannot write " + path;
        return false;
    }
    size_t count = channels[0].size();
    for (const auto& c : channels) count = std::min(count, c.size());
    return writeFloats(path, count, int(channels.size()), sampleRate, format,
                       [&](size_t i, int c) { return channels[size_t(c)][i]; }, error, atomic);
}

bool writeWavMono(const std::string& path, const std::vector<float>& mono, int sampleRate, WavFormat format,
                  std::string& error, bool atomic) {
    return writeFloats(path, mono.size(), 1, sampleRate, format, [&](size_t i, int) { return mono[i]; }, error, atomic);
}

bool writeWavInterleaved(const std::string& path, const float* frames, size_t count, int channels, int sampleRate,
                         WavFormat format, std::string& error, bool atomic) {
    return writeFloats(path, count, channels, sampleRate, format,
                       [&](size_t i, int c) { return frames[i * size_t(channels) + size_t(c)]; }, error, atomic);
}

bool writeWavPcm16(const std::string& path, const int16_t* frames, size_t count, int channels, int sampleRate,
                   std::string& error, bool atomic) {
    auto fill = [&](uint8_t* dst, size_t first, size_t n) {
        const int16_t* s = frames + first * size_t(channels);
        for (size_t i = 0; i < n * size_t(channels); ++i) {
            dst[2 * i] = uint8_t(uint16_t(s[i]) & 0xff);
            dst[2 * i + 1] = uint8_t(uint16_t(s[i]) >> 8);
        }
    };
    return writeRaw(path, count, channels, sampleRate, 1, 2, fill, error, atomic);
}

}  // namespace ahz
