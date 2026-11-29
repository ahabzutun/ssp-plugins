// ahz_audio tests: plain asserts, like the modules' desktop tests.
#include "ahz/Files.h"
#include "ahz/Wav.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

static int failures = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

static std::vector<uint8_t> bytesOf(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static void putFile(const std::string& path, const std::vector<uint8_t>& b) {
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), std::streamsize(b.size()));
}
static uint32_t u32at(const std::vector<uint8_t>& b, size_t p) {
    return uint32_t(b[p]) | uint32_t(b[p + 1]) << 8 | uint32_t(b[p + 2]) << 16 | uint32_t(b[p + 3]) << 24;
}
static uint16_t u16at(const std::vector<uint8_t>& b, size_t p) { return uint16_t(b[p] | b[p + 1] << 8); }

static std::vector<float> sine(size_t n, float f, float amp) {
    std::vector<float> v(n);
    for (size_t i = 0; i < n; ++i) v[i] = amp * std::sin(6.2831853f * f * float(i) / 48000.0f);
    return v;
}

int main() {
    const std::string dir = "/tmp/ahz-audio-tests";
    CHECK(ahz::makeDirs(dir + "/a/b"));
    CHECK(ahz::isDirectory(dir + "/a/b"));
    std::string err;
    const auto l = sine(1001, 440.0f, 0.5f), r = sine(1001, 660.0f, 0.25f);

    // header layout + float round trip (bit exact)
    {
        const std::string p = dir + "/f32.wav";
        CHECK(ahz::writeWav(p, { l, r }, 48000, ahz::WavFormat::Float32, err));
        const auto b = bytesOf(p);
        CHECK(b.size() == 44 + 1001 * 8);
        CHECK(std::memcmp(b.data(), "RIFF", 4) == 0 && u32at(b, 4) == 36 + 1001 * 8);
        CHECK(std::memcmp(b.data() + 8, "WAVEfmt ", 8) == 0 && u32at(b, 16) == 16);
        CHECK(u16at(b, 20) == 3 && u16at(b, 22) == 2 && u32at(b, 24) == 48000 && u32at(b, 28) == 48000 * 8);
        CHECK(u16at(b, 32) == 8 && u16at(b, 34) == 32);
        CHECK(std::memcmp(b.data() + 36, "data", 4) == 0 && u32at(b, 40) == 1001 * 8);
        std::vector<std::vector<float>> ch;
        int sr = 0;
        CHECK(ahz::loadWav(p, ch, sr, err));
        CHECK(sr == 48000 && ch.size() == 2 && ch[0] == l && ch[1] == r);
        CHECK(std::fabs(ahz::wavSeconds(p) - 1001.0 / 48000.0) < 1e-9);
        // part of it, one channel
        CHECK(ahz::loadWav(p, ch, sr, err, 100.0 / 48000.0, 10.0 / 48000.0, 1));
        CHECK(ch.size() == 1 && ch[0].size() == 10 && ch[0][0] == l[100]);
        // mono mix = (l + r) / 2
        std::vector<float> m;
        float rate = 0;
        CHECK(ahz::loadWavMono(p, m, rate, err, 10.0f));
        CHECK(rate == 48000.0f && m.size() == 1001 && m[7] == (l[7] + r[7]) * 0.5f);
        CHECK(ahz::loadWavMono(p, m, rate, err, 0.01f) && m.size() == 480);
        const auto all = bytesOf(p);
        std::vector<float> m2;
        CHECK(ahz::decodeWavMono(all.data(), all.size(), m2, rate, err, 10.0f) && m2.size() == 1001 && m2[7] == m[7]);
    }
    // 24-bit
    {
        const std::string p = dir + "/p24.wav";
        CHECK(ahz::writeWav(p, { l, r }, 44100, ahz::WavFormat::Pcm24, err, true));
        CHECK(!ahz::isFile(p + ".part"));
        const auto b = bytesOf(p);
        CHECK(b.size() == 44 + 1001 * 6 && u16at(b, 20) == 1 && u16at(b, 34) == 24 && u32at(b, 28) == 44100 * 6);
        std::vector<std::vector<float>> ch;
        int sr = 0;
        CHECK(ahz::loadWav(p, ch, sr, err) && sr == 44100);
        float worst = 0;
        for (size_t i = 0; i < l.size(); ++i) worst = std::max(worst, std::fabs(ch[0][i] - l[i]));
        CHECK(worst < 2.0f / 8388608.0f);
    }
    // 16-bit with dither: same file twice (fixed seed), within 2 LSB
    {
        const std::string p = dir + "/p16.wav", q = dir + "/p16b.wav";
        CHECK(ahz::writeWavMono(p, l, 48000, ahz::WavFormat::Pcm16Dither, err));
        CHECK(ahz::writeWavMono(q, l, 48000, ahz::WavFormat::Pcm16Dither, err));
        CHECK(bytesOf(p) == bytesOf(q));
        std::vector<std::vector<float>> ch;
        int sr = 0;
        CHECK(ahz::loadWav(p, ch, sr, err) && ch.size() == 1);
        float worst = 0;
        for (size_t i = 0; i < l.size(); ++i) worst = std::max(worst, std::fabs(ch[0][i] - l[i]));
        CHECK(worst < 2.0f / 32768.0f);  // +-1 LSB dither, +-0.5 rounding, written * 32767 but read / 32768
        // odd data size gets a pad byte that the RIFF size counts and the data size doesn't
        const std::string o = dir + "/odd.wav";
        CHECK(ahz::writeWav(o, { std::vector<float>(3, 0.1f) }, 48000, ahz::WavFormat::Pcm24, err));
        const auto b = bytesOf(o);
        CHECK(b.size() == 44 + 9 + 1 && u32at(b, 40) == 9 && u32at(b, 4) == 36 + 10);
    }
    // interleaved float + raw 16-bit
    {
        std::vector<float> il = { 0.1f, -0.1f, 0.2f, -0.2f };
        const std::string p = dir + "/il.wav";
        CHECK(ahz::writeWavInterleaved(p, il.data(), 2, 2, 48000, ahz::WavFormat::Float32, err));
        std::vector<std::vector<float>> ch;
        int sr = 0;
        CHECK(ahz::loadWav(p, ch, sr, err) && ch[1][1] == -0.2f);
        const int16_t s[3] = { 0, -32768, 32767 };
        CHECK(ahz::writeWavPcm16(dir + "/raw16.wav", s, 3, 1, 22050, err));
        const auto b = bytesOf(dir + "/raw16.wav");
        CHECK(b.size() == 44 + 6 && u16at(b, 46) == 0x8000 && u16at(b, 48) == 0x7fff && u32at(b, 24) == 22050);
    }
    // broken files: truncated data, data size 0, extensible, junk, ADPCM
    {
        auto b = bytesOf(dir + "/f32.wav");
        b.resize(44 + 100 * 8 + 3);  // cut mid-frame
        putFile(dir + "/cut.wav", b);
        ahz::WavInfo info;
        CHECK(ahz::readWavInfo(dir + "/cut.wav", info, err) && info.frames == 100);
        b[40] = b[41] = b[42] = b[43] = 0;  // data size 0
        putFile(dir + "/zero.wav", b);
        CHECK(ahz::readWavInfo(dir + "/zero.wav", info, err) && info.frames == 100);
        CHECK(ahz::parseWavInfo(b.data(), b.size(), info, err) && info.frames == 100);

        auto e = bytesOf(dir + "/p24.wav");  // turn into WAVE_FORMAT_EXTENSIBLE (fmt chunk of 40)
        std::vector<uint8_t> x(e.begin(), e.begin() + 20);
        x[16] = 40;
        const uint8_t fmt[40] = { 0xFE, 0xFF, 2, 0, 0x44, 0xAC, 0, 0, 0x88, 0x0A, 0x04, 0, 6, 0, 24, 0, 22, 0, 24, 0, 3, 0, 0, 0, 1, 0 };
        x.insert(x.end(), fmt, fmt + 40);
        x.insert(x.end(), e.begin() + 36, e.end());
        putFile(dir + "/ext.wav", x);
        std::vector<std::vector<float>> a, c;
        int sr = 0;
        CHECK(ahz::loadWav(dir + "/ext.wav", a, sr, err));
        CHECK(ahz::loadWav(dir + "/p24.wav", c, sr, err));
        CHECK(a == c);

        const uint8_t junk[16] = { 'R', 'I', 'F', 'X' };
        CHECK(!ahz::parseWavInfo(junk, sizeof junk, info, err) && err == "not a WAV file");
        auto adpcm = bytesOf(dir + "/raw16.wav");
        adpcm[20] = 2;
        CHECK(!ahz::parseWavInfo(adpcm.data(), adpcm.size(), info, err) && err == "unsupported WAV format (compressed?)");
        CHECK(!ahz::readWavInfo(dir + "/nope.wav", info, err) && err == "cannot open " + dir + "/nope.wav");
        CHECK(ahz::wavSeconds(dir + "/nope.wav") == 0.0);
    }
    // files
    {
        CHECK(ahz::copyFile(dir + "/f32.wav", dir + "/a/copy.wav"));
        CHECK(bytesOf(dir + "/a/copy.wav") == bytesOf(dir + "/f32.wav"));
        putFile(dir + "/a/.hidden", { 1 });
        const auto names = ahz::listDir(dir + "/a");
        CHECK(names.size() == 2 && names[0] == "b" && names[1] == "copy.wav");
        CHECK(ahz::fileSize(dir + "/a/copy.wav") == int64_t(44 + 1001 * 8) && ahz::fileSize(dir + "/x") == -1);
        CHECK(ahz::baseName("/media/BOOT/kits/rust/") == "rust" && ahz::baseName("a.wav") == "a.wav");
        CHECK(!ahz::makeDirs(dir + "/f32.wav/x"));  // under a file
    }
    if (failures) {
        std::fprintf(stderr, "%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("ahz_audio: all tests passed\n");
    return 0;
}
