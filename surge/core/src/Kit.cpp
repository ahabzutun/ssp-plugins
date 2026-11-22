#include "kette/Kit.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

namespace kette {

namespace {

uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isWavName(const std::string& name) {
    if (name.empty() || name[0] == '.') return false;  // hidden files, macOS "._" resource forks
    const std::string l = lower(name);
    return l.size() > 4 && (l.compare(l.size() - 4, 4, ".wav") == 0);
}

// "3-snare.wav" -> 2 (box index), anything else -> -1
int boxPrefix(const std::string& name) {
    if (name.size() < 2) return -1;
    if (name[0] < '1' || name[0] > '8') return -1;
    const char sep = name[1];
    if (sep != '-' && sep != '_' && sep != ' ' && sep != '.') return -1;
    return name[0] - '1';
}

}  // namespace

bool decodeWav(const uint8_t* bytes, size_t size, Sample& out, std::string& error, float maxSeconds) {
    if (size < 12 || std::memcmp(bytes, "RIFF", 4) != 0 || std::memcmp(bytes + 8, "WAVE", 4) != 0) {
        error = "not a WAV file";
        return false;
    }
    uint16_t format = 0, channels = 0, bits = 0, blockAlign = 0;
    uint32_t rate = 0;
    const uint8_t* data = nullptr;
    size_t dataSize = 0;

    size_t pos = 12;
    while (pos + 8 <= size) {
        const uint8_t* chunk = bytes + pos;
        size_t len = rd32(chunk + 4);
        const size_t bodyStart = pos + 8;
        if (bodyStart + len > size) len = size - bodyStart;  // truncated file: take what is there
        if (std::memcmp(chunk, "fmt ", 4) == 0 && len >= 16) {
            const uint8_t* f = chunk + 8;
            format = rd16(f);
            channels = rd16(f + 2);
            rate = rd32(f + 4);
            blockAlign = rd16(f + 12);
            bits = rd16(f + 14);
            if (format == 0xFFFE && len >= 26) format = rd16(f + 24);  // WAVE_FORMAT_EXTENSIBLE: real format in the GUID
        } else if (std::memcmp(chunk, "data", 4) == 0) {
            data = chunk + 8;
            dataSize = len;
        }
        pos = bodyStart + len + (len & 1);  // chunks are padded to even size
    }

    if (!format || !data) {
        error = "missing fmt or data chunk";
        return false;
    }
    const bool isFloat = format == 3;
    if (!(format == 1 || isFloat) || channels == 0 || rate == 0) {
        error = "unsupported WAV format (compressed?)";
        return false;
    }
    const unsigned bytesPerSample = bits / 8;
    const bool okBits = isFloat ? (bits == 32 || bits == 64) : (bits == 8 || bits == 16 || bits == 24 || bits == 32);
    if (!okBits || blockAlign < channels * bytesPerSample) {
        error = "unsupported bit depth " + std::to_string(bits);
        return false;
    }

    size_t frames = dataSize / blockAlign;
    frames = std::min(frames, size_t(maxSeconds * float(rate)));
    out.data.assign(frames, 0.0f);
    out.sampleRate = float(rate);

    const float chanScale = 1.0f / float(channels);
    for (size_t fr = 0; fr < frames; ++fr) {
        const uint8_t* p = data + fr * blockAlign;
        float sum = 0.0f;
        for (unsigned ch = 0; ch < channels; ++ch, p += bytesPerSample) {
            float v;
            if (isFloat) {
                if (bits == 32) {
                    uint32_t u = rd32(p);
                    float f;
                    std::memcpy(&f, &u, 4);
                    v = f;
                } else {
                    uint64_t u = uint64_t(rd32(p)) | (uint64_t(rd32(p + 4)) << 32);
                    double d;
                    std::memcpy(&d, &u, 8);
                    v = float(d);
                }
            } else {
                switch (bits) {
                    case 8: v = (float(p[0]) - 128.0f) / 128.0f; break;
                    case 16: v = float(int16_t(rd16(p))) / 32768.0f; break;
                    case 24: {
                        int32_t s = int32_t((uint32_t(p[0]) << 8) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 24)) >> 8;
                        v = float(s) / 8388608.0f;
                        break;
                    }
                    default: v = float(int32_t(rd32(p))) / 2147483648.0f;
                }
            }
            sum += v;
        }
        out.data[fr] = sum * chanScale;
    }
    return true;
}

bool loadWav(const std::string& path, Sample& out, std::string& error, float maxSeconds) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open";
        return false;
    }
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    return decodeWav(bytes.data(), bytes.size(), out, error, maxSeconds);
}

std::array<std::string, kBoxes> assignKitFiles(std::vector<std::string> fileNames) {
    std::array<std::string, kBoxes> boxes{};
    fileNames.erase(std::remove_if(fileNames.begin(), fileNames.end(), [](const std::string& n) { return !isWavName(n); }),
                    fileNames.end());
    std::sort(fileNames.begin(), fileNames.end(), [](const std::string& a, const std::string& b) { return lower(a) < lower(b); });

    std::vector<std::string> rest;
    for (const auto& n : fileNames) {
        const int b = boxPrefix(n);
        if (b >= 0 && boxes[b].empty())
            boxes[b] = n;
        else
            rest.push_back(n);
    }
    size_t next = 0;
    for (auto& slot : boxes)
        if (slot.empty() && next < rest.size()) slot = rest[next++];
    return boxes;
}

std::unique_ptr<Kit> loadKit(const std::string& dir, const std::vector<std::string>& fileNames, std::string& log) {
    auto kit = std::make_unique<Kit>();
    std::string clean = dir;
    while (clean.size() > 1 && clean.back() == '/') clean.pop_back();
    kit->path = clean;
    const auto slash = clean.find_last_of('/');
    kit->name = slash == std::string::npos ? clean : clean.substr(slash + 1);

    const auto files = assignKitFiles(fileNames);
    for (int b = 0; b < kBoxes; ++b) {
        if (files[b].empty()) continue;
        std::string err;
        Sample& s = kit->samples[b];
        if (loadWav(kit->path + "/" + files[b], s, err)) {
            s.name = files[b];
        } else {
            s = Sample{};
            log += files[b] + ": " + err + "\n";
        }
    }
    return kit;
}

int gesture(int roll, GestureHit* out) {
    int n = 0;
    auto add = [&](float off, float vel, float gate = 0.0f) { out[n++] = GestureHit{ off, vel, gate }; };
    switch (roll) {
        case ROLL_ROLL:  // four even hits in the step, swelling
            add(0.0f, 0.8f); add(0.25f, 0.6f); add(0.5f, 0.75f); add(0.75f, 0.9f);
            break;
        case ROLL_FLAM:  // a soft grace note, then the hit
            add(0.0f, 0.45f); add(0.12f, 1.0f);
            break;
        case ROLL_BURST:  // a fast spray that dies away
            for (int i = 0; i < 6; ++i) add(0.09f * float(i), 1.0f - 0.13f * float(i));
            break;
        case ROLL_ACCEL: {  // gaps shrink over two steps
            const float at[] = { 0.0f, 0.6f, 1.05f, 1.4f, 1.65f, 1.85f };
            for (int i = 0; i < 6; ++i) add(at[i], 0.55f + 0.09f * float(i));
            break;
        }
        case ROLL_RIT: {  // gaps grow over two steps
            const float at[] = { 0.0f, 0.2f, 0.45f, 0.8f, 1.25f, 1.85f };
            for (int i = 0; i < 6; ++i) add(at[i], 1.0f - 0.09f * float(i));
            break;
        }
        case ROLL_STUT:  // the start of the sound, cut short, four times
            for (int i = 0; i < 4; ++i) add(0.33f * float(i), 1.0f, 0.2f);
            break;
        case ROLL_TRI:  // 8th-note triplets over two steps
            add(0.0f, 1.0f); add(2.0f / 3.0f, 0.8f); add(4.0f / 3.0f, 0.85f);
            break;
        default: add(0.0f, 1.0f);
    }
    return n;
}

}  // namespace kette
