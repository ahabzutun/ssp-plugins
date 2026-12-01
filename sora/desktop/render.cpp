// Offline renderer: runs Sora's Spectral over a WAV (or a built-in test sound) and writes a
// 4-channel float WAV, so the engine can be heard without the module.
//
//   sora-render [options] <in.wav | -> <out.wav>
//     --size N          FFT size (1024..16384, default 8192)
//     --overlap O       4, 8 or 16 (default 8)
//     --capture K       averaging frames 1..16 (default 4)
//     --fade S          live <-> frozen crossfade seconds (default 0.3)
//     --drift D         0..1 (default 0.1)
//     --mix M           0..1 (default 1)
//     --seconds S       output length (default: input length + 4 s tail; test sound 16 s)
//     --freeze C:ON[:OFF]  freeze channel C (0..3, or "all") from ON to OFF seconds; repeatable
//     --grab C:L:T      capture channel C (or "all") into layer L (0..3 = A..D) at T seconds; repeatable
//     --morph T:P       morph position P (0..3) from T seconds on; repeatable (glides by --glide)
//     --glide S         morph glide seconds (default 0.05)
//     --front W         front width 0..1 (default 0.3)   --flow F  0..1 (default 1)   --down
//     --hold            freezes play the stored layers (default: a freeze captures where it is)
//     --clean           test sound without its noise bursts
//
// Input channels map onto FL FR RL RR in turn (stereo: L -> FL, RL; R -> FR, RR). "-" uses a test
// sound: per channel a chord that changes every 4 s (four chords, then again) with a noise burst
// every 2 s. Freeze times snap to 128-sample blocks, as
// on the SSP.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "ahz/Wav.h"
#include "sora/Spectral.h"

namespace {

struct FreezeSpan {
    int ch = 0;  // -1 = all
    double on = 0.0, off = 1e9;
};

void testSound(std::vector<std::vector<float>>& ch, int frames, int sr, bool bursts) {
    // four chords (root, third, fifth, an octave colour), shifted per channel
    const double chords[4][4] = { { 220.0, 277.18, 329.63, 880.0 }, { 196.0, 246.94, 392.0, 587.33 },
                                  { 164.81, 246.94, 329.63, 1318.5 }, { 146.83, 220.0, 349.23, 698.46 } };
    ch.assign(4, std::vector<float>(size_t(frames), 0.0f));
    uint32_t seed = 12345u;
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < frames; ++i) {
            const double t = double(i) / sr;
            double v = 0.0;
            const int which = (int(t / 4.0) + c) % 4;
            const double spread = 1.0 + 0.0595 * c;  // each channel a little higher
            for (int k = 0; k < 4; ++k)
                v += (k == 3 ? 0.05 : 0.1) * std::sin(2.0 * 3.14159265358979 * chords[which][k] * spread * t);
            seed = seed * 1664525u + 1013904223u;
            const double burst = bursts && std::fmod(t + 0.37 * c, 2.0) < 0.15 ? 0.25 : 0.0;  // a noise hit every 2 s
            v += burst * (double(seed >> 8) / 8388608.0 - 1.0);
            ch[size_t(c)][size_t(i)] = float(v);
        }
}

}  // namespace

int main(int argc, char** argv) {
    sora::SpectralConfig cfg;
    float capture = 4.0f, fade = 0.3f, drift = 0.1f, mix = 1.0f;
    float glide = 0.05f, front = 0.3f, flow = 1.0f;
    bool down = false, hold = false, clean = false;
    struct Grab { int ch, layer; double t; bool done; };
    struct Move { double t; float pos; };
    std::vector<Grab> grabs;
    std::vector<Move> moves;
    double seconds = -1.0;
    bool room = false;
    float spread = 0.0f, rotate = 0.0f;
    std::vector<FreezeSpan> spans;
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto val = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::cerr << a << " needs a value\n";
                std::exit(1);
            }
            return argv[++i];
        };
        if (a == "--size") cfg.size = std::atoi(val());
        else if (a == "--overlap") cfg.overlap = std::atoi(val());
        else if (a == "--capture") capture = float(std::atof(val()));
        else if (a == "--fade") fade = float(std::atof(val()));
        else if (a == "--drift") drift = float(std::atof(val()));
        else if (a == "--mix") mix = float(std::atof(val()));
        else if (a == "--seconds") seconds = std::atof(val());
        else if (a == "--glide") glide = float(std::atof(val()));
        else if (a == "--front") front = float(std::atof(val()));
        else if (a == "--flow") flow = float(std::atof(val()));
        else if (a == "--down") down = true;
        else if (a == "--hold") hold = true;
        else if (a == "--clean") clean = true;
        else if (a == "--room") {
            room = true;
            if (std::sscanf(val(), "%f:%f", &spread, &rotate) < 1) {
                std::cerr << "--room SPREAD[:ROTATE]\n";
                return 1;
            }
        }
        else if (a == "--grab") {
            const std::string v = val();
            const size_t p1 = v.find(':'), p2 = v.find(':', p1 + 1);
            if (p1 == std::string::npos || p2 == std::string::npos) {
                std::cerr << "--grab C:L:T\n";
                return 1;
            }
            const std::string c = v.substr(0, p1);
            grabs.push_back({ c == "all" ? -1 : std::atoi(c.c_str()), std::atoi(v.substr(p1 + 1, p2 - p1 - 1).c_str()),
                              std::atof(v.substr(p2 + 1).c_str()), false });
        } else if (a == "--morph") {
            const std::string v = val();
            const size_t p1 = v.find(':');
            if (p1 == std::string::npos) {
                std::cerr << "--morph T:P\n";
                return 1;
            }
            moves.push_back({ std::atof(v.substr(0, p1).c_str()), float(std::atof(v.substr(p1 + 1).c_str())) });
        }
        else if (a == "--freeze") {
            FreezeSpan s;
            const std::string v = val();
            const size_t p1 = v.find(':'), p2 = v.find(':', p1 == std::string::npos ? p1 : p1 + 1);
            if (p1 == std::string::npos) {
                std::cerr << "--freeze C:ON[:OFF]\n";
                return 1;
            }
            const std::string c = v.substr(0, p1);
            s.ch = c == "all" ? -1 : std::atoi(c.c_str());
            s.on = std::atof(v.substr(p1 + 1, p2 == std::string::npos ? std::string::npos : p2 - p1 - 1).c_str());
            if (p2 != std::string::npos) s.off = std::atof(v.substr(p2 + 1).c_str());
            spans.push_back(s);
        } else
            files.push_back(a);
    }
    if (files.size() != 2) {
        std::cerr << "usage: sora-render [--size N] [--overlap O] [--capture K] [--fade S] [--drift D] [--mix M]\n"
                     "                   [--seconds S] [--freeze C:ON[:OFF]]... [--grab C:L:T]... [--morph T:P]...\n"
                     "                   [--glide S] [--front W] [--flow F] [--down] [--hold] [--clean]\n"
                     "                   [--room SPREAD[:ROTATE]] <in.wav | -> <out.wav>\n";
        return 1;
    }

    int sr = 48000;
    std::vector<std::vector<float>> src;
    if (files[0] == "-") {
        testSound(src, int((seconds > 0.0 ? seconds : 16.0) * sr), sr, !clean);
    } else {
        std::string err;
        if (!ahz::loadWav(files[0], src, sr, err)) {
            std::cerr << files[0] << ": " << err << "\n";
            return 1;
        }
    }
    const int inFrames = int(src[0].size());
    const int frames = seconds > 0.0 ? int(seconds * sr) : inFrames + (files[0] == "-" ? 0 : 4 * sr);

    sora::Spectral s;
    if (!s.prepare(float(sr), cfg)) {
        std::cerr << "bad size / overlap\n";
        return 1;
    }
    s.setCapture(capture);
    s.setFade(fade);
    s.setDrift(drift);
    s.setMix(mix);
    s.setMorphGlide(glide);
    s.setFront(front);
    s.setFlow(flow);
    s.setFrontDown(down);
    s.setFreezeCaptures(!hold);
    s.setRoom(room);
    s.setSpread(spread);
    s.setRotate(rotate);

    std::vector<std::vector<float>> out(4, std::vector<float>(size_t(frames), 0.0f));
    for (int c = 0; c < 4; ++c) {
        const auto& from = src[size_t(c) % src.size()];
        for (int i = 0; i < std::min(frames, inFrames); ++i) out[size_t(c)][size_t(i)] = from[size_t(i)];
    }
    const int block = sr > 48000 ? 256 : 128;
    for (int at = 0; at < frames; at += block) {
        const double t = double(at) / sr;
        for (auto& g : grabs)
            if (!g.done && t >= g.t) {
                for (int c = 0; c < 4; ++c)
                    if (g.ch == -1 || g.ch == c) s.requestCapture(c, g.layer);
                g.done = true;
            }
        for (const auto& m : moves)
            if (t >= m.t) s.setMorph(m.pos);  // the last one that has started wins
        for (int c = 0; c < 4; ++c) {
            bool on = false;
            for (const auto& sp : spans)
                if ((sp.ch == -1 || sp.ch == c) && t >= sp.on && t < sp.off) on = true;
            s.setFreeze(c, on);
        }
        float* io[4];
        for (int c = 0; c < 4; ++c) io[c] = out[size_t(c)].data() + at;
        s.process(io, std::min(block, frames - at));
    }
    std::string err;
    if (!ahz::writeWav(files[1], out, sr, ahz::WavFormat::Float32, err)) {
        std::cerr << err << "\n";
        return 1;
    }
    const auto& st = s.stats();
    std::printf("%s: %.1f s, 4 ch, N %d, hop %d, latency %.1f ms; forward %llu (skipped %llu), inverse %llu, captures %llu, partials A-D ch0: %d %d %d %d\n",
                files[1].c_str(), double(frames) / sr, s.size(), s.hop(), 1000.0 * s.latency() / sr,
                (unsigned long long)st.forwardJobs, (unsigned long long)st.forwardSkipped,
                (unsigned long long)st.inverseJobs, (unsigned long long)st.captures, s.layerPartials(0, 0),
                s.layerPartials(0, 1), s.layerPartials(0, 2), s.layerPartials(0, 3));
    return 0;
}
