#include "trip/Wav.h"

namespace trip {

bool loadWavFile(const std::string& path, Audio& out, std::string& error, double startSec, double maxSec) {
    std::vector<std::vector<float>> ch;
    int sr = 0;
    if (!ahz::loadWav(path, ch, sr, error, startSec, maxSec, 2)) return false;
    out.sampleRate = sr;
    out.stereo = ch.size() >= 2;
    out.l = std::move(ch[0]);
    out.r = out.stereo ? std::move(ch[1]) : out.l;
    return true;
}

bool writeWav16(const std::string& path, const Audio& a, std::string& error) {
    if (a.stereo) return ahz::writeWav(path, { a.l, a.r }, a.sampleRate, ahz::WavFormat::Pcm16Dither, error);
    return ahz::writeWavMono(path, a.l, a.sampleRate, ahz::WavFormat::Pcm16Dither, error);
}

}  // namespace trip
