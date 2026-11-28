// WAV files for Trip: header parsing with random access (the streamer reads loops from any
// frame), whole-file decoding to float (the loop builder), and writers.
//
// Unlike kette::loadWav this keeps stereo: Trip plays field recordings in stereo. Files with
// more than two channels are read as their first two.
//
// Everything here does file I/O: never call it on the audio thread.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace trip {

struct WavInfo {
    int channels = 0;        // as in the file
    int sampleRate = 0;
    int bits = 0;
    bool isFloat = false;
    int blockAlign = 0;      // bytes per frame
    int64_t dataOffset = 0;  // byte offset of the first frame
    int64_t frames = 0;
};

// Reads the header of an open file. False + error if it is no PCM/float WAV we can read.
bool readWavInfo(std::FILE* f, WavInfo& info, std::string& error);

// Decoded audio, two channels (mono files: r == l), float -1..1.
struct Audio {
    std::vector<float> l, r;
    int sampleRate = 48000;
    bool stereo = false;  // false: the file was mono
    int64_t frames() const { return int64_t(l.size()); }
};

// Decodes a whole file (or startSec..startSec+maxSec of it; maxSec <= 0 = to the end).
bool loadWavFile(const std::string& path, Audio& out, std::string& error, double startSec = 0.0, double maxSec = 0.0);

// Writes 16-bit PCM, mono when !stereo (only l is written), with TPDF dither.
bool writeWav16(const std::string& path, const Audio& a, std::string& error);

// Writes 32-bit float, any channel count, channels[c][frame].
bool writeWavFloat(const std::string& path, const std::vector<std::vector<float>>& channels, int sampleRate,
                   std::string& error);

}  // namespace trip
