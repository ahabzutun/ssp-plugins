#include "trip/Wav.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

namespace trip {

namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

struct FileCloser {
    void operator()(std::FILE* f) const { if (f) std::fclose(f); }
};
using File = std::unique_ptr<std::FILE, FileCloser>;

float sampleAt(const uint8_t* p, int bits, bool isFloat) {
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

void put16(std::FILE* f, uint16_t v) { uint8_t b[2] = {uint8_t(v), uint8_t(v >> 8)}; std::fwrite(b, 1, 2, f); }
void put32(std::FILE* f, uint32_t v) {
    uint8_t b[4] = {uint8_t(v), uint8_t(v >> 8), uint8_t(v >> 16), uint8_t(v >> 24)};
    std::fwrite(b, 1, 4, f);
}

}  // namespace

bool readWavInfo(std::FILE* f, WavInfo& info, std::string& error) {
    uint8_t head[12];
    if (std::fseek(f, 0, SEEK_SET) != 0 || std::fread(head, 1, 12, f) != 12 || std::memcmp(head, "RIFF", 4) != 0 ||
        std::memcmp(head + 8, "WAVE", 4) != 0) {
        error = "not a WAV file";
        return false;
    }
    int format = 0;
    bool haveData = false;
    int64_t dataSize = 0;
    for (;;) {
        uint8_t ch[8];
        if (std::fread(ch, 1, 8, f) != 8) break;
        const uint32_t len = rd32(ch + 4);
        const long body = std::ftell(f);
        if (std::memcmp(ch, "fmt ", 4) == 0 && len >= 16) {
            uint8_t fm[40] = {};
            const size_t want = std::min<size_t>(len, sizeof fm);
            if (std::fread(fm, 1, want, f) != want) break;
            format = rd16(fm);
            info.channels = rd16(fm + 2);
            info.sampleRate = int(rd32(fm + 4));
            info.blockAlign = rd16(fm + 12);
            info.bits = rd16(fm + 14);
            if (format == 0xFFFE && len >= 26) format = rd16(fm + 24);
        } else if (std::memcmp(ch, "data", 4) == 0) {
            info.dataOffset = body;
            dataSize = len;
            haveData = true;
            if (format) break;  // fmt seen already: done (data is usually last)
        }
        if (std::fseek(f, body + long(len) + long(len & 1), SEEK_SET) != 0) break;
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
    // a data size of 0 or past the end (recorders that died mid-take): take what is there
    std::fseek(f, 0, SEEK_END);
    const int64_t fileEnd = std::ftell(f);
    if (dataSize <= 0 || info.dataOffset + dataSize > fileEnd) dataSize = fileEnd - info.dataOffset;
    info.frames = dataSize / info.blockAlign;
    return true;
}

bool loadWavFile(const std::string& path, Audio& out, std::string& error, double startSec, double maxSec) {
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
    out.sampleRate = info.sampleRate;
    out.stereo = info.channels >= 2;
    out.l.assign(size_t(count), 0.0f);
    out.r.assign(size_t(count), 0.0f);
    std::fseek(f.get(), long(info.dataOffset + start * info.blockAlign), SEEK_SET);

    const int bps = info.bits / 8;
    std::vector<uint8_t> buf(size_t(info.blockAlign) * 8192);
    int64_t done = 0;
    while (done < count) {
        const int64_t n = std::min<int64_t>(8192, count - done);
        const size_t got = std::fread(buf.data(), size_t(info.blockAlign), size_t(n), f.get());
        for (size_t i = 0; i < got; ++i) {
            const uint8_t* p = buf.data() + i * size_t(info.blockAlign);
            const float l = sampleAt(p, info.bits, info.isFloat);
            out.l[size_t(done) + i] = l;
            out.r[size_t(done) + i] = out.stereo ? sampleAt(p + bps, info.bits, info.isFloat) : l;
        }
        if (got < size_t(n)) {  // short file: keep what we got
            out.l.resize(size_t(done) + got);
            out.r.resize(size_t(done) + got);
            break;
        }
        done += n;
    }
    return true;
}

bool writeWav16(const std::string& path, const Audio& a, std::string& error) {
    File f(std::fopen(path.c_str(), "wb"));
    if (!f) {
        error = "cannot write " + path;
        return false;
    }
    const uint16_t ch = a.stereo ? 2 : 1;
    const uint32_t frames = uint32_t(a.l.size()), bytes = frames * ch * 2;
    std::fwrite("RIFF", 1, 4, f.get()); put32(f.get(), 36 + bytes); std::fwrite("WAVE", 1, 4, f.get());
    std::fwrite("fmt ", 1, 4, f.get()); put32(f.get(), 16); put16(f.get(), 1); put16(f.get(), ch);
    put32(f.get(), uint32_t(a.sampleRate)); put32(f.get(), uint32_t(a.sampleRate) * ch * 2); put16(f.get(), ch * 2);
    put16(f.get(), 16);
    std::fwrite("data", 1, 4, f.get()); put32(f.get(), bytes);

    uint32_t rng = 0x1234567u;
    auto noise = [&] {  // uniform -0.5..0.5 LSB
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        return float(rng >> 8) / 16777216.0f - 0.5f;
    };
    auto q = [&](float v) {
        const float s = v * 32767.0f + noise() + noise();  // TPDF
        return int16_t(std::lrint(std::clamp(s, -32768.0f, 32767.0f)));
    };
    std::vector<int16_t> buf;
    buf.reserve(8192 * 2);
    for (uint32_t i = 0; i < frames; ++i) {
        buf.push_back(q(a.l[i]));
        if (a.stereo) buf.push_back(q(a.r[i]));
        if (buf.size() >= 8192 * 2 || i + 1 == frames) {
            // WAV is little-endian, as are the SSP (ARM) and the Mac (arm64/x86)
            std::fwrite(buf.data(), 2, buf.size(), f.get());
            buf.clear();
        }
    }
    if (std::ferror(f.get())) {
        error = "write failed: " + path;
        return false;
    }
    return true;
}

bool writeWavFloat(const std::string& path, const std::vector<std::vector<float>>& channels, int sampleRate,
                   std::string& error) {
    File f(std::fopen(path.c_str(), "wb"));
    if (!f || channels.empty()) {
        error = "cannot write " + path;
        return false;
    }
    const uint16_t ch = uint16_t(channels.size());
    const uint32_t frames = uint32_t(channels[0].size()), bytes = frames * ch * 4;
    std::fwrite("RIFF", 1, 4, f.get()); put32(f.get(), 36 + bytes); std::fwrite("WAVE", 1, 4, f.get());
    std::fwrite("fmt ", 1, 4, f.get()); put32(f.get(), 16); put16(f.get(), 3); put16(f.get(), ch);
    put32(f.get(), uint32_t(sampleRate)); put32(f.get(), uint32_t(sampleRate) * ch * 4); put16(f.get(), ch * 4);
    put16(f.get(), 32);
    std::fwrite("data", 1, 4, f.get()); put32(f.get(), bytes);
    std::vector<float> frame(ch);
    for (uint32_t i = 0; i < frames; ++i) {
        for (uint16_t c = 0; c < ch; ++c) frame[c] = channels[c][i];
        std::fwrite(frame.data(), 4, ch, f.get());
    }
    return !std::ferror(f.get());
}

}  // namespace trip
