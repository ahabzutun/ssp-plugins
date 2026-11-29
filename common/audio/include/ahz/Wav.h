// WAV files for every module: one header parser, one decoder, one writer. Plain C++17, no JUCE
// (JUCE's audio-format classes are not in the SSP build).
//
// Reads RIFF/WAVE: PCM 8/16/24/32-bit, IEEE float 32/64-bit, WAVE_FORMAT_EXTENSIBLE, any channel
// count. A data chunk that claims more than the file holds (or 0 bytes: a recorder that died
// mid-take) is read up to the end of the file. Writes the canonical 44-byte header.
//
// Everything here does file I/O and allocates: never call it on the audio thread.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace ahz {

struct WavInfo {
    int channels = 0;        // as in the file
    int sampleRate = 0;
    int bits = 0;
    bool isFloat = false;
    int blockAlign = 0;      // bytes per frame
    int64_t dataOffset = 0;  // byte offset of the first frame
    int64_t frames = 0;
    double seconds() const { return sampleRate > 0 ? double(frames) / double(sampleRate) : 0.0; }
};

// ---- reading ----

// The header of an open file (leaves the position anywhere). False + error if it is no PCM/float
// WAV we can read. Errors: "not a WAV file", "missing fmt or data chunk", "unsupported WAV format
// (compressed?)", "unsupported bit depth N".
bool readWavInfo(std::FILE* f, WavInfo& info, std::string& error);
bool readWavInfo(const std::string& path, WavInfo& info, std::string& error);  // + "cannot open <path>"
// The same for a whole file in memory; info.dataOffset is an index into bytes.
bool parseWavInfo(const uint8_t* bytes, size_t size, WavInfo& info, std::string& error);

// Length in seconds from the header, 0 when the file can't be read (browser / maker lists).
double wavSeconds(const std::string& path);

// One sample at p as float -1..1 (bits / isFloat as in WavInfo).
float decodeSample(const uint8_t* p, int bits, bool isFloat);

// Decodes channels[c][frame]. startSec / maxSec select a part (maxSec <= 0: to the end);
// maxChannels > 0 reads only the first maxChannels channels.
bool loadWav(const std::string& path, std::vector<std::vector<float>>& channels, int& sampleRate,
             std::string& error, double startSec = 0.0, double maxSec = 0.0, int maxChannels = 0);

// Decodes and mixes all channels down to mono (sum / channels), at most maxSeconds
// (frames = size_t(maxSeconds * float(rate)), as Surge's kits always did).
bool loadWavMono(const std::string& path, std::vector<float>& mono, float& sampleRate, std::string& error,
                 float maxSeconds);
bool decodeWavMono(const uint8_t* bytes, size_t size, std::vector<float>& mono, float& sampleRate,
                   std::string& error, float maxSeconds);

// ---- writing ----

enum class WavFormat {
    Float32,      // IEEE float, the samples as they are
    Pcm16Dither,  // 16-bit, TPDF dither (2 x uniform +-0.5 LSB, xorshift seeded per file), v * 32767
    Pcm24,        // 24-bit, clamp to -1..1, lround(v * 8388607)
};

// Planar channels[c][frame] (frames = the shortest channel). atomic: write <path>.part, then
// rename (a reader never sees a half-written file). Errors: "cannot write <path>",
// "write failed: <path>", "cannot rename to <path>".
bool writeWav(const std::string& path, const std::vector<std::vector<float>>& channels, int sampleRate,
              WavFormat format, std::string& error, bool atomic = false);
bool writeWavMono(const std::string& path, const std::vector<float>& mono, int sampleRate, WavFormat format,
                  std::string& error, bool atomic = false);
// Interleaved frames (count frames x channels floats).
bool writeWavInterleaved(const std::string& path, const float* frames, size_t count, int channels, int sampleRate,
                         WavFormat format, std::string& error, bool atomic = false);
// Already-quantised 16-bit PCM, interleaved.
bool writeWavPcm16(const std::string& path, const int16_t* frames, size_t count, int channels, int sampleRate,
                   std::string& error, bool atomic = false);

}  // namespace ahz
