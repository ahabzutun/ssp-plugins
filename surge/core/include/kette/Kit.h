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
#include <algorithm>
#include <cmath>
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
// (mixed down to mono; common/audio's ahz::loadWavMono / decodeWavMono). Stops after maxSeconds. On failure returns false and sets error.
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
// rate: extra speed factor (tune, tape stop). A retrigger fades the old sound out over a few ms.
class SampleVoice {
public:
    void trigger(const Sample* s, float velocity, float outputRate) {
        if (sample_) {  // keep the old one for a short fade instead of a click
            tail_ = sample_;
            tailPos_ = pos_;
            tailInc_ = inc_;
            tailVel_ = vel_ * env_;
            tailLeft_ = kTail;
        }
        sample_ = s;
        pos_ = 0.0;
        inc_ = double(s->sampleRate) / double(outputRate);
        vel_ = velocity;
        env_ = 1.0f;
    }
    void stop() {
        sample_ = nullptr;
        tail_ = nullptr;
    }
    bool active() const { return sample_ != nullptr; }
    size_t length() const { return sample_ ? sample_->data.size() : 0; }

    // envMul: per-sample envelope factor (1 = no fade); gateLeft > 0 counts down to a quick fade
    float tick(double rate, float envMul) {
        float out = 0.0f;
        if (tail_) {
            out += read(tail_, tailPos_, tailInc_ * rate) * tailVel_ * float(tailLeft_) / float(kTail);
            if (--tailLeft_ <= 0) tail_ = nullptr;
        }
        if (!sample_) return out;
        if (pos_ + 1.0 >= double(sample_->data.size()) || env_ < 1e-4f) {
            sample_ = nullptr;
            return out;
        }
        out += read(sample_, pos_, inc_ * rate) * vel_ * env_;
        env_ *= envMul;
        return out;
    }

private:
    static constexpr int kTail = 96;  // 2 ms at 48 kHz
    static float read(const Sample*& s, double& pos, double inc) {
        const size_t n = s->data.size();
        const size_t i = size_t(pos);
        if (i + 1 >= n) {
            s = nullptr;
            return 0.0f;
        }
        const float frac = float(pos - double(i));
        const float a = s->data[i], b = s->data[i + 1];
        pos += inc;
        return a + (b - a) * frac;
    }
    const Sample* sample_ = nullptr;
    double pos_ = 0.0;
    double inc_ = 1.0;
    float vel_ = 0.0f;
    float env_ = 1.0f;
    const Sample* tail_ = nullptr;
    double tailPos_ = 0.0, tailInc_ = 1.0;
    float tailVel_ = 0.0f;
    int tailLeft_ = 0;
};

// A roll gesture as hits relative to the step: offset in steps, velocity factor.
struct GestureHit {
    float offset;    // steps after the hit's own time
    float velocity;  // multiplies the hit's velocity
    float gate;      // steps the sound may last (0 = as long as it is)
};
// Writes the hits of a gesture (ROLL_NONE = one plain hit) to out (room for 8), returns how many.
int gesture(int roll, GestureHit* out);

// Plays the active kit; boxes without a sample fall back to the test voices.
// Per box: tune, decay and level (setBox); per sample: a global rate (tape stop) and gain.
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

    void setBox(int box, float tune, float decay, float level) {
        if (box < 0 || box >= kBoxes) return;
        auto& b = boxes_[size_t(box)];
        b.pitch = std::pow(2.0, double(tune) / 12.0);
        b.decay = decay;
        b.level = level;
    }
    void setRate(double r) { rate_ = r; }  // tape stop: 1 = normal

    // gateSamples > 0: the sound fades out quickly after that many samples (stutter).
    // semis: this hit's pitch from the box's tune (a pitched note; samples only, not test voices)
    void trigger(int box, float velocity, int gateSamples = 0, float semis = 0.0f) {
        if (box < 0 || box >= kBoxes) return;
        auto& b = boxes_[size_t(box)];
        b.note = semis == 0.0f ? 1.0 : std::pow(2.0, double(semis) / 12.0);
        b.gate = gateSamples > 0 ? gateSamples : -1;
        b.gateEnv = 1.0f;
        float lengthS = 1.5f;  // test voices last about this long
        if (kit_ && !kit_->samples[box].empty()) {
            voices_[box].trigger(&kit_->samples[box], velocity, sr_);
            lengthS = float(kit_->samples[box].data.size()) / kit_->samples[box].sampleRate;
        } else {
            test_.trigger(box, velocity);
        }
        // decay < 1: fade so the sound is ~40 dB down after decay x its length
        b.envMul = b.decay >= 0.999f ? 1.0f
                                     : std::exp(-4.6f / std::max(1.0f, std::max(0.05f, b.decay) * lengthS * sr_ / float(b.pitch * b.note)));
        b.env = 1.0f;
    }

    // One sample: writes each box to perBox (room for kBoxes, may be null) and returns the sum.
    float tick(float* perBox = nullptr) {
        float sum = 0.0f;
        for (int i = 0; i < kBoxes; ++i) {
            auto& b = boxes_[size_t(i)];
            float s = voices_[i].tick(b.pitch * b.note * rate_, b.envMul);
            float t = test_.tickBox(i) * b.env;
            if (test_.active(i)) b.env *= b.envMul;
            float v = (s + t) * b.level;
            if (b.gate >= 0) {
                if (b.gate > 0) --b.gate;
                else b.gateEnv *= 0.995f;
                v *= b.gateEnv;
            }
            if (perBox) perBox[i] = v;
            sum += v;
        }
        return sum;
    }

private:
    struct BoxSound {
        double pitch = 1.0;  // the box's tune
        double note = 1.0;   // the last hit's own pitch (pitched notes)
        float decay = 1.0f, level = 1.0f;
        float envMul = 1.0f, env = 1.0f;
        int gate = -1;
        float gateEnv = 1.0f;
    };
    float sr_ = 48000.0f;
    double rate_ = 1.0;
    const Kit* kit_ = nullptr;
    std::array<SampleVoice, kBoxes> voices_;
    std::array<BoxSound, kBoxes> boxes_{};
    TestKit test_;
};

// Damage: 0 = clean; up to 0.5 drives a soft saturation, above that a bit-crush and a
// sample-rate crush come in on top.
class Damage {
public:
    float process(float x, float amount) {
        if (amount <= 0.0001f) return x;
        const float drive = 1.0f + 16.0f * std::min(amount, 0.5f);      // 1..9
        float y = std::tanh(x * drive) / std::sqrt(drive);
        if (amount > 0.5f) {
            const float c = (amount - 0.5f) * 2.0f;          // 0..1
            const float bits = 12.0f - 9.0f * c;              // 12 down to 3 bits
            const float q = std::pow(2.0f, bits - 1.0f);
            const int hold = 1 + int(c * 11.0f);              // down to 1/12 of the rate
            if (++count_ >= hold) {
                count_ = 0;
                held_ = std::round(y * q) / q;
            }
            y = held_;
        }
        return y;
    }

private:
    int count_ = 0;
    float held_ = 0.0f;
};

}  // namespace kette
