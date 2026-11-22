// Sample kits: one WAV per box, loaded into RAM, played back by KitPlayer.
//
// A kit is a folder of WAV files. Files whose names start with 1-8 (followed by
// '-', '_', ' ' or '.') go to that box; the other boxes are filled with the
// remaining WAVs in alphabetical order. A box without a sample uses its test sound.
//
// Loading (loadWav, loadKit) allocates and reads files: never call it on the audio thread.
// KitPlayer is real-time safe.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "kette/Engine.h"
#include "kette/TestVoices.h"

namespace kette {

constexpr float kMaxSampleSeconds = 10.0f;

struct Sample {
    std::vector<float> data;  // mono
    float sampleRate = 48000.0f;
    std::string name;         // file name, for the UI
    bool empty() const { return data.empty(); }
};

struct Kit {
    std::string name;  // folder name
    std::string path;  // folder path
    std::array<Sample, kBoxes> samples;
};

// Decodes a RIFF/WAVE file: PCM 8/16/24/32-bit, IEEE float 32/64-bit, any channel count
// (mixed down to mono). Stops after maxSeconds. On failure returns false and sets error.
bool decodeWav(const uint8_t* bytes, size_t size, Sample& out, std::string& error,
               float maxSeconds = kMaxSampleSeconds);
bool loadWav(const std::string& path, Sample& out, std::string& error, float maxSeconds = kMaxSampleSeconds);

// Which file goes to which box (empty string = no file). Takes plain file names, not paths;
// non-WAV names are ignored.
std::array<std::string, kBoxes> assignKitFiles(std::vector<std::string> fileNames);

// Loads a kit folder. The caller lists the folder (JUCE on the SSP, std::filesystem on the
// desktop) and passes the file names. Problems with single files go to log; the kit still loads.
std::unique_ptr<Kit> loadKit(const std::string& dir, const std::vector<std::string>& fileNames, std::string& log);

// One-shot sample playback with linear interpolation and rate conversion.
class SampleVoice {
public:
    void trigger(const Sample* s, float velocity, float outputRate) {
        sample_ = s;
        pos_ = 0.0;
        inc_ = double(s->sampleRate) / double(outputRate);
        vel_ = velocity;
    }
    void stop() { sample_ = nullptr; }
    bool active() const { return sample_ != nullptr; }

    float tick() {
        if (!sample_) return 0.0f;
        const size_t n = sample_->data.size();
        const size_t i = size_t(pos_);
        if (i + 1 >= n) {
            sample_ = nullptr;
            return 0.0f;
        }
        const float frac = float(pos_ - double(i));
        const float a = sample_->data[i], b = sample_->data[i + 1];
        pos_ += inc_;
        return (a + (b - a) * frac) * vel_;
    }

private:
    const Sample* sample_ = nullptr;
    double pos_ = 0.0;
    double inc_ = 1.0;
    float vel_ = 0.0f;
};

// Plays the active kit; boxes without a sample fall back to the test voices.
class KitPlayer {
public:
    void setSampleRate(float sr) {
        sr_ = sr;
        test_.setSampleRate(sr);
    }
    // Switches kits and silences sample voices that point into the old one.
    // After this returns, the old kit is no longer referenced and may be freed.
    void setKit(const Kit* kit) {
        kit_ = kit;
        for (auto& v : voices_) v.stop();
    }
    const Kit* kit() const { return kit_; }

    void trigger(int box, float velocity) {
        if (box < 0 || box >= kBoxes) return;
        if (kit_ && !kit_->samples[box].empty())
            voices_[box].trigger(&kit_->samples[box], velocity, sr_);
        else
            test_.trigger(box, velocity);
    }

    float tick() {
        float sum = test_.tick();
        for (auto& v : voices_) sum += v.tick();
        return sum;
    }

private:
    float sr_ = 48000.0f;
    const Kit* kit_ = nullptr;
    std::array<SampleVoice, kBoxes> voices_;
    TestKit test_;
};

}  // namespace kette
