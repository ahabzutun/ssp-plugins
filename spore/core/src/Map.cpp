#include "spore/Map.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <sstream>

namespace spore {

namespace {

// --- a small JSON reader: just enough for .utu (objects, arrays, numbers, strings, literals) ---
class Json {
public:
    explicit Json(const std::string& s) : s_(s) {}
    bool ok() const { return ok_; }
    const std::string& error() const { return err_; }

    void ws() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool peek(char c) {
        ws();
        return i_ < s_.size() && s_[i_] == c;
    }
    bool eat(char c) {
        if (peek(c)) {
            ++i_;
            return true;
        }
        return false;
    }
    void expect(char c) {
        if (!eat(c)) fail(std::string("expected '") + c + "'");
    }
    void fail(const std::string& what) {
        if (ok_) {
            ok_ = false;
            err_ = what + " at byte " + std::to_string(i_);
        }
        i_ = s_.size();
    }
    std::string str() {
        std::string out;
        expect('"');
        while (ok_ && i_ < s_.size() && s_[i_] != '"') {
            if (s_[i_] == '\\' && i_ + 1 < s_.size()) {
                ++i_;
                if (s_[i_] == 'u') i_ += 4;  // names in .utu are plain; skip escapes we don't need
                else out += s_[i_];
                ++i_;
            } else {
                out += s_[i_++];
            }
        }
        if (i_ >= s_.size()) fail("unterminated string");
        else ++i_;
        return out;
    }
    double num() {
        ws();
        const char* begin = s_.c_str() + i_;
        char* end = nullptr;
        const double v = std::strtod(begin, &end);
        if (end == begin) {
            fail("expected a number");
            return 0.0;
        }
        i_ += size_t(end - begin);
        return v;
    }
    // reads [n, n, ...]; null entries become 0
    std::vector<float> numArray() {
        std::vector<float> out;
        expect('[');
        if (eat(']')) return out;
        while (ok_) {
            if (peek('n')) {
                literal();
                out.push_back(0.0f);
            } else {
                out.push_back(float(num()));
            }
            if (eat(']')) break;
            expect(',');
        }
        return out;
    }
    void literal() {
        ws();
        for (const char* lit : {"true", "false", "null"}) {
            const size_t n = std::char_traits<char>::length(lit);
            if (s_.compare(i_, n, lit) == 0) {
                i_ += n;
                return;
            }
        }
        fail("unexpected value");
    }
    void skip() {
        ws();
        if (i_ >= s_.size()) return fail("unexpected end");
        const char c = s_[i_];
        if (c == '{') {
            ++i_;
            if (eat('}')) return;
            while (ok_) {
                str();
                expect(':');
                skip();
                if (eat('}')) return;
                expect(',');
            }
        } else if (c == '[') {
            ++i_;
            if (eat(']')) return;
            while (ok_) {
                skip();
                if (eat(']')) return;
                expect(',');
            }
        } else if (c == '"') {
            str();
        } else if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            num();
        } else {
            literal();
        }
    }

private:
    const std::string& s_;
    size_t i_ = 0;
    bool ok_ = true;
    std::string err_;
};

bool isTrackKey(const std::string& k) {
    return k.size() > 1 && k[0] == 'p' &&
           std::all_of(k.begin() + 1, k.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

// value of a breakpoint list at time t (linear), clamped to the ends
float at(const std::vector<float>& time, const std::vector<float>& v, size_t& cursor, float t) {
    while (cursor + 1 < time.size() && time[cursor + 1] <= t) ++cursor;
    if (cursor + 1 >= time.size()) return v.back();
    const float t0 = time[cursor], t1 = time[cursor + 1];
    const float x = t1 > t0 ? (t - t0) / (t1 - t0) : 0.0f;
    return v[cursor] + (v[cursor + 1] - v[cursor]) * std::clamp(x, 0.0f, 1.0f);
}

}  // namespace

bool buildMap(const std::vector<Track>& tracksIn, float fundamental, const std::string& name, Map& out,
              std::string& error) {
    constexpr float kMaxSeconds = 120.0f;
    // usable tracks: at least one breakpoint, something audible, sizes agree
    std::vector<const Track*> tracks;
    for (const Track& t : tracksIn) {
        const size_t n = t.time.size();
        if (n == 0 || t.freq.size() != n || t.amp.size() != n || t.bw.size() != n) continue;
        if (*std::max_element(t.amp.begin(), t.amp.end()) <= 0.0f) continue;
        tracks.push_back(&t);
    }
    if (tracks.empty()) {
        error = "no audible partials";
        return false;
    }
    std::stable_sort(tracks.begin(), tracks.end(),
                     [](const Track* a, const Track* b) { return a->time.front() < b->time.front(); });

    // pack into lanes: a track takes the first lane that is free when it starts
    std::vector<std::vector<const Track*>> lanes(kLanes);
    std::vector<float> freeAt(kLanes, -1.0f);
    int dropped = 0;
    float end = 0.0f;
    for (const Track* t : tracks) {
        const float start = t->time.front(), stop = t->time.back();
        int lane = -1;
        for (int l = 0; l < kLanes; ++l)
            if (freeAt[size_t(l)] < start) {
                lane = l;
                break;
            }
        if (lane < 0) {
            ++dropped;
            continue;
        }
        lanes[size_t(lane)].push_back(t);
        freeAt[size_t(lane)] = stop;
        end = std::max(end, stop);
    }
    end = std::min(end, kMaxSeconds);

    Map m;
    m.name = name;
    m.fundamental = fundamental > 0.0f ? fundamental : 110.0f;
    m.tracksDropped = dropped;
    m.frames = std::max(2, int(std::ceil(end * kMapFrameRate)) + 1);
    const size_t cells = size_t(m.frames) * kLanes;
    m.freq.assign(cells, 0.0f);
    m.amp.assign(cells, 0.0f);
    m.bw.assign(cells, 0.0f);

    // resample each lane; between tracks the frequency holds (no glide while silent)
    std::vector<float> weight(kLanes, 0.0f), logSum(kLanes, 0.0f);
    float peak = 0.0f;
    for (int l = 0; l < kLanes; ++l) {
        const auto& lt = lanes[size_t(l)];
        if (lt.empty()) continue;
        size_t k = 0, cf = 0, ca = 0, cb = 0;
        for (int fr = 0; fr < m.frames; ++fr) {
            const float t = float(fr) / kMapFrameRate;
            while (k + 1 < lt.size() && lt[k]->time.back() < t) {
                ++k;
                cf = ca = cb = 0;
            }
            const Track& tr = *lt[k];
            const size_t i = size_t(fr) * kLanes + size_t(l);
            if (t < tr.time.front()) {  // before this lane's next track: hold its first pitch
                m.freq[i] = tr.freq.front();
                continue;
            }
            m.freq[i] = std::max(0.0f, at(tr.time, tr.freq, cf, t));
            if (t > tr.time.back()) continue;  // after the lane's last track: silent
            const float a = std::max(0.0f, at(tr.time, tr.amp, ca, t));
            m.amp[i] = a;
            m.bw[i] = std::clamp(at(tr.time, tr.bw, cb, t), 0.0f, 1.0f);
            peak = std::max(peak, a);
            if (m.freq[i] > 0.0f) {
                weight[size_t(l)] += a;
                logSum[size_t(l)] += a * std::log2(m.freq[i]);
            }
        }
    }
    if (peak <= 0.0f) {
        error = "no audible partials";
        return false;
    }
    // loudness, not peak: the energy of all partials together (sqrt of the summed squares) averaged
    // over the frames that sound, set to 1. So every map, and every frozen moment of a map, plays
    // at about the same level whatever its number of partials.
    double sum = 0.0;
    int counted = 0;
    std::vector<float> frameLoud(size_t(m.frames), 0.0f);
    float loudest = 0.0f;
    for (int fr = 0; fr < m.frames; ++fr) {
        double e = 0.0;
        for (int l = 0; l < kLanes; ++l) e += double(m.a(fr, l)) * m.a(fr, l);
        frameLoud[size_t(fr)] = float(std::sqrt(e));
        loudest = std::max(loudest, frameLoud[size_t(fr)]);
    }
    for (float v : frameLoud)
        if (v > 0.1f * loudest) {
            sum += v;
            ++counted;
        }
    const float norm = counted > 0 && sum > 0.0 ? float(double(counted) / sum) : 1.0f / peak;
    for (float& a : m.amp) a *= norm;

    // lanes low to high by amplitude-weighted mean pitch; empty lanes last
    std::vector<int> order(kLanes);
    std::iota(order.begin(), order.end(), 0);
    auto key = [&](int l) { return weight[size_t(l)] > 0.0f ? logSum[size_t(l)] / weight[size_t(l)] : 1e9f; };
    std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return key(a) < key(b); });
    Map sorted = m;
    for (int fr = 0; fr < m.frames; ++fr)
        for (int l = 0; l < kLanes; ++l) {
            const size_t dst = size_t(fr) * kLanes + size_t(l), src = size_t(fr) * kLanes + size_t(order[size_t(l)]);
            sorted.freq[dst] = m.freq[src];
            sorted.amp[dst] = m.amp[src];
            sorted.bw[dst] = m.bw[src];
        }
    sorted.lanes = int(std::count_if(weight.begin(), weight.end(), [](float w) { return w > 0.0f; }));
    out = std::move(sorted);
    return true;
}

bool parseUtu(const std::string& text, const std::string& name, Map& out, std::string& error) {
    Json j(text);
    std::vector<Track> tracks;
    float fundamental = 0.0f;
    j.expect('{');
    if (!j.eat('}')) {
        while (j.ok()) {
            const std::string key = j.str();
            j.expect(':');
            if (key == "fundamental" && !j.peek('n')) {
                fundamental = float(j.num());
            } else if (isTrackKey(key) && j.peek('{')) {
                Track t;
                j.expect('{');
                if (!j.eat('}')) {
                    while (j.ok()) {
                        const std::string field = j.str();
                        j.expect(':');
                        if (field == "time") t.time = j.numArray();
                        else if (field == "freq") t.freq = j.numArray();
                        else if (field == "amp") t.amp = j.numArray();
                        else if (field == "bw") t.bw = j.numArray();
                        else j.skip();
                        if (j.eat('}')) break;
                        j.expect(',');
                    }
                }
                if (t.bw.empty()) t.bw.assign(t.time.size(), 0.0f);
                tracks.push_back(std::move(t));
            } else {
                j.skip();
            }
            if (j.eat('}')) break;
            j.expect(',');
        }
    }
    if (!j.ok()) {
        error = "not a .utu file: " + j.error();
        return false;
    }
    return buildMap(tracks, fundamental, name, out, error);
}

bool loadUtu(const std::string& path, Map& out, std::string& error) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        error = "cannot open " + path;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string name = path.substr(path.find_last_of("/\\") + 1);
    if (const size_t dot = name.find_last_of('.'); dot != std::string::npos) name.resize(dot);
    return parseUtu(ss.str(), name, out, error);
}

Map makeHarmonicMap(float fundamental, int partials, float seconds) {
    partials = std::clamp(partials, 1, kLanes);
    std::vector<Track> tracks(static_cast<size_t>(partials));
    const int points = std::max(2, int(seconds * 20.0f));
    for (int p = 0; p < partials; ++p) {
        Track& t = tracks[size_t(p)];
        const float n = float(p + 1);
        for (int k = 0; k < points; ++k) {
            const float time = seconds * float(k) / float(points - 1);
            const float breathe = 0.75f + 0.25f * std::sin(6.2831853f * (time / seconds) * (1.0f + 0.13f * n));
            t.time.push_back(time);
            t.freq.push_back(fundamental * n);
            t.amp.push_back(breathe / n);
            t.bw.push_back(n <= 12.0f ? 0.0f : std::min(0.15f, 0.005f * (n - 12.0f)));  // a breath on top
        }
    }
    Map m;
    std::string error;
    buildMap(tracks, fundamental, "harmonic", m, error);
    return m;
}

}  // namespace spore
