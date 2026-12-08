#include "veya/Scala.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace veya {

namespace {

// the lines that are not comments ('!'), with their ends trimmed
std::vector<std::string> lines(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ' || l.back() == '\t')) l.pop_back();
        if (!l.empty() && l[0] == '!') continue;
        out.push_back(l);
    }
    return out;
}

std::string firstToken(const std::string& l) {
    size_t a = l.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    size_t b = l.find_first_of(" \t", a);
    return l.substr(a, b == std::string::npos ? std::string::npos : b - a);
}

// one pitch line -> cents; false if it is not a pitch
bool pitchCents(const std::string& line, double& cents) {
    const std::string t = firstToken(line);
    if (t.empty()) return false;
    char* end = nullptr;
    if (t.find('.') != std::string::npos) {
        cents = std::strtod(t.c_str(), &end);
        return end != t.c_str() && *end == '\0';
    }
    const size_t slash = t.find('/');
    const std::string num = t.substr(0, slash), den = slash == std::string::npos ? "1" : t.substr(slash + 1);
    const double a = std::strtod(num.c_str(), &end);
    if (end == num.c_str() || *end != '\0') return false;
    const double b = std::strtod(den.c_str(), &end);
    if (end == den.c_str() || *end != '\0') return false;
    if (a <= 0 || b <= 0) return false;
    cents = 1200.0 * std::log2(a / b);
    return true;
}

bool intLine(const std::string& l, int& v) {
    const std::string t = firstToken(l);
    if (t.empty()) return false;
    char* end = nullptr;
    const long x = std::strtol(t.c_str(), &end, 10);
    if (end == t.c_str() || *end != '\0') return false;
    v = int(x);
    return true;
}

// the cents of scale degree j (any whole number: j / count periods up, then degree j mod count)
double degreeCents(const Tuning& t, int j) {
    const int n = std::max(1, t.count);
    const int oct = j >= 0 ? j / n : -((-j + n - 1) / n);
    return double(oct) * t.period + double(t.degrees[j - oct * n]);
}

}  // namespace

bool parseScl(const std::string& text, ScalaFile& out, std::string& error) {
    const auto ls = lines(text);
    if (ls.size() < 2) {
        error = "too short";
        return false;
    }
    out = ScalaFile{};
    out.description = ls[0];
    int n = 0;
    if (!intLine(ls[1], n) || n < 1) {
        error = "no pitch count";
        return false;
    }
    std::vector<double> p;
    for (size_t i = 2; i < ls.size() && int(p.size()) < n; ++i) {
        if (firstToken(ls[i]).empty()) continue;  // blank
        double c;
        if (!pitchCents(ls[i], c)) {
            error = "bad pitch: " + firstToken(ls[i]);
            return false;
        }
        p.push_back(c);
    }
    if (int(p.size()) < n) {
        error = "fewer pitches than the count says";
        return false;
    }
    const double period = p.back();
    if (period <= 0.5) {
        error = "the period (last pitch) must be above 1/1";
        return false;
    }
    std::vector<double> d{ 0.0 };
    for (int i = 0; i + 1 < n; ++i) {
        double c = std::fmod(p[size_t(i)], period);
        if (c < 0) c += period;
        d.push_back(c);
    }
    std::sort(d.begin(), d.end());
    Tuning& t = out.tuning;
    t.period = float(period);
    t.count = 0;
    for (double c : d) {
        if (t.count > 0 && c - double(t.degrees[t.count - 1]) < 0.01) continue;  // the same degree twice
        if (period - c < 0.01) continue;                                        // the period itself
        if (t.count == kMaxDegrees) break;
        t.degrees[t.count++] = float(c);
    }
    out.pitches = n;
    return true;
}

bool parseKbm(const std::string& text, Kbm& out, std::string& error) {
    auto ls = lines(text);
    ls.erase(std::remove_if(ls.begin(), ls.end(), [](const std::string& l) { return firstToken(l).empty(); }), ls.end());
    if (ls.size() < 7) {
        error = "too short";
        return false;
    }
    out = Kbm{};
    double hz = 0;
    if (!intLine(ls[0], out.size) || !intLine(ls[1], out.first) || !intLine(ls[2], out.last) ||
        !intLine(ls[3], out.middle) || !intLine(ls[4], out.reference) || !intLine(ls[6], out.octaveDegree)) {
        error = "bad header";
        return false;
    }
    {
        const std::string t = firstToken(ls[5]);
        char* end = nullptr;
        hz = std::strtod(t.c_str(), &end);
        if (end == t.c_str() || hz <= 0) {
            error = "bad reference frequency";
            return false;
        }
        out.referenceHz = float(hz);
    }
    if (out.size < 0 || out.size > 128) {
        error = "map size out of range";
        return false;
    }
    for (int i = 0; i < out.size; ++i) {
        out.map[i] = i;  // missing entries map straight
        if (size_t(7 + i) >= ls.size()) continue;
        const std::string t = firstToken(ls[size_t(7 + i)]);
        if (t == "x" || t == "X") {
            out.map[i] = -1;
        } else if (!intLine(ls[size_t(7 + i)], out.map[i])) {
            error = "bad mapping entry";
            return false;
        }
    }
    return true;
}

Tuning applyKbm(const Tuning& t, const Kbm& k) {
    Tuning r = t;
    if (t.count <= 0) return r;
    // the reference key's degree, counted from the middle key (degree 0)
    const int d = k.reference - k.middle;
    double cents;
    if (k.size <= 0) {
        cents = degreeCents(t, d);
    } else {
        const int oct = d >= 0 ? d / k.size : -((-d + k.size - 1) / k.size);
        const int pos = d - oct * k.size;
        const int deg = k.map[pos] >= 0 ? k.map[pos] : pos;
        const double formal = k.octaveDegree > 0 ? degreeCents(t, k.octaveDegree) : double(t.period);
        cents = double(oct) * formal + degreeCents(t, deg);
    }
    r.rootHz = float(double(k.referenceHz) / std::exp2(cents / 1200.0));
    // degrees the mapping uses
    if (k.size > 0) {
        bool used[kMaxDegrees] = {};
        int nUsed = 0;
        for (int i = 0; i < k.size; ++i)
            if (k.map[i] >= 0) {
                const int j = ((k.map[i] % t.count) + t.count) % t.count;
                if (!used[j]) ++nUsed;
                used[j] = true;
            }
        if (nUsed > 0) {
            r.count = 0;
            for (int j = 0; j < t.count; ++j)
                if (used[j]) r.degrees[r.count++] = t.degrees[j];
        }
    }
    return r;
}

}  // namespace veya
