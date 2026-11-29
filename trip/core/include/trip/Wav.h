// WAV files for Trip, on top of common/audio (ahz::): the header parser (the streamer reads loops
// from any frame), whole-file decoding to stereo float (the loop builder) and the 16-bit writer.
//
// Unlike kette::loadWav this keeps stereo: Trip plays field recordings in stereo. Files with
// more than two channels are read as their first two.
//
// Everything here does file I/O: never call it on the audio thread.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "ahz/Wav.h"

namespace trip {

using ahz::WavInfo;
using ahz::readWavInfo;

// Decoded audio, two channels (mono files: r == l), float -1..1.
struct Audio {
    std::vector<float> l, r;
    int sampleRate = 48000;
    bool stereo = false;  // false: the file was mono
    int64_t frames() const { return int64_t(l.size()); }
};

// Decodes a whole file (or startSec..startSec+maxSec of it; maxSec <= 0 = to the end).
bool loadWavFile(const std::string& path, Audio& out, std::string& error, double startSec = 0.0, double maxSec = 0.0);

// Writes 16-bit PCM, mono when !stereo (only l is written), with TPDF dither (ahz::WavFormat::Pcm16Dither).
bool writeWav16(const std::string& path, const Audio& a, std::string& error);

}  // namespace trip
