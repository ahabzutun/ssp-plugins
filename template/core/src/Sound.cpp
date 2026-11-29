#include "tmpl/Sound.h"

#include <algorithm>
#include <cmath>

#include "ahz/Files.h"
#include "ahz/Wav.h"

namespace tmpl {

namespace {

std::string stem(const std::string& path) {
    std::string name = ahz::baseName(path);
    const auto dot = name.rfind('.');
    return dot == std::string::npos ? name : name.substr(0, dot);
}

// linear interpolation to kSoundRate (good enough for a template; a module may want better)
std::vector<float> resample(const std::vector<float>& in, float rate) {
    if (std::fabs(rate - kSoundRate) < 0.5f || in.size() < 2) return in;
    const double step = double(rate) / double(kSoundRate);
    const size_t n = size_t(double(in.size() - 1) / step) + 1;
    std::vector<float> out(n);
    for (size_t i = 0; i < n; ++i) {
        const double p = double(i) * step;
        const size_t k = std::min(size_t(p), in.size() - 2);
        const float f = float(p - double(k));
        out[i] = in[k] + (in[k + 1] - in[k]) * f;
    }
    return out;
}

}  // namespace

std::unique_ptr<Sound> loadSound(const std::string& path, std::string& error) {
    auto s = std::make_unique<Sound>();
    if (!ahz::loadWavMono(path, s->audio, s->sampleRate, error, kMaxSoundSeconds)) return nullptr;
    if (s->audio.empty()) {
        error = "empty WAV";
        return nullptr;
    }
    s->path = path;
    s->name = stem(path);
    return s;
}

MakeResult makeSound(const std::vector<std::string>& files, const std::string& outPath, const Progress& progress) {
    MakeResult r;
    if (files.empty()) {
        r.error = "no files";
        return r;
    }
    const size_t maxFrames = size_t(kMaxSoundSeconds * kSoundRate);
    const int fade = int(0.005f * kSoundRate);
    std::vector<float> out;
    out.reserve(maxFrames);
    int skipped = 0;
    bool cut = false;
    for (size_t f = 0; f < files.size() && !cut; ++f) {
        if (progress) progress(0.8f * float(f) / float(files.size()), "reading " + ahz::baseName(files[f]));
        std::vector<float> mono;
        float rate = 0;
        std::string err;
        if (!ahz::loadWavMono(files[f], mono, rate, err, kMaxSoundSeconds) || mono.empty()) {
            ++skipped;
            continue;
        }
        mono = resample(mono, rate);
        if (out.size() + mono.size() > maxFrames) {
            mono.resize(maxFrames - out.size());
            cut = true;
        }
        const int n = int(mono.size()), fl = std::min(fade, n / 2);
        for (int i = 0; i < fl; ++i) {
            const float g = float(i) / float(fl);
            mono[size_t(i)] *= g;
            mono[size_t(n - 1 - i)] *= g;
        }
        out.insert(out.end(), mono.begin(), mono.end());
        ++r.sources;
    }
    if (out.empty()) {
        r.error = "none of the files could be read";
        return r;
    }
    if (progress) progress(0.85f, "normalising");
    float peak = 0;
    for (float v : out) peak = std::max(peak, std::fabs(v));
    if (peak > 1e-6f) {
        const float g = 0.891f / peak;  // -1 dBFS
        for (float& v : out) v *= g;
    }
    if (progress) progress(0.9f, "writing " + ahz::baseName(outPath));
    const auto slash = outPath.rfind('/');
    if (slash != std::string::npos) ahz::makeDirs(outPath.substr(0, slash));
    std::string err;
    if (!ahz::writeWavMono(outPath, out, int(kSoundRate), ahz::WavFormat::Pcm24, err, true)) {
        r.error = err;
        return r;
    }
    r.ok = true;
    r.seconds = float(out.size()) / kSoundRate;
    if (skipped) r.error = std::to_string(skipped) + (skipped == 1 ? " file" : " files") + " not readable";
    if (cut) r.error += std::string(r.error.empty() ? "" : ", ") + "cut at " + std::to_string(int(kMaxSoundSeconds)) + " s";
    if (progress) progress(1.0f, "done");
    return r;
}

}  // namespace tmpl
