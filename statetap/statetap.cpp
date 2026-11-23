// statetap: a wrapper around any SSP plugin (.so) that reports the plugin's complete state to the grid
// macros on the Pi and loads a state the Pi sends back, whether or not anything is MIDI mapped.
//
// Install: move the real plugin to /media/BOOT/statetap/<name>.so and copy statetap.so to
// /media/BOOT/plugins/<name>.so. The wrapper finds its own file name and loads the real plugin from
// there; the SSP sees the same module (same name, uid, jacks), and presets keep working.
//
// Everything is passed through. The state is the plugin's own getState() (what an SSP preset stores).
// A worker thread per instance reads it a moment after a button / encoder was used and every few
// seconds, sends it when it changed, and applies a state from the Pi with setState(). The SSP only calls
// frameStart() for the module on screen, so the worker can't wait for UI calls; instead every UI-thread
// call into the module and the worker's own calls hold one lock, so they never overlap.
//
// Network: the same UDP link as Surge / Hypha (StateLink.h), port 47140, one line of tab-separated text:
//   ssp1 <verb> tap.<name> <id> <payload>
//   plugin -> Pi  state    heartbeat every 5 s (payload: seq of the last blob), so the Pi knows where
//                          to answer and can ask again (query) for a blob it missed
//                 blob     <seq>.<index>.<count>.<base64 chunk>  the plugin's state, in chunks
//   Pi -> plugin  putblob  same format: load this state
//                 query    (plugin * or tap.<name>, id * or ours) send state + blob now
// <id> tells two instances of one plugin apart. It is random at first and kept in the SSP preset:
// the wrapper's own getState() is "STAP" 1 <id:4 bytes> + the plugin's state. A state without that
// header (a preset saved before wrapping) is passed through unchanged.
//
// AGPL-3.0, like the rest of this repository.

#include "Percussa.h"

#include <arpa/inet.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#define EXPORT extern "C" __attribute__((visibility("default")))

namespace SSP = Percussa::SSP;
using Clock = std::chrono::steady_clock;

namespace {

constexpr int kPiPort = 47140;
constexpr const char* kInnerDir = "/media/BOOT/statetap/";
constexpr size_t kChunk = 900;                 // raw bytes per datagram (~1.2 kB as base64)
constexpr double kSettle = 0.25;               // s after the last touch before the state is read
constexpr double kPoll = 2.0;                  // s between reads without a touch (MIDI, Pi, ...)
constexpr double kHeartbeat = 5.0;
constexpr double kMinSend = 0.25;              // s between two blobs at most

struct Inner {
    void* handle = nullptr;
    SSP::InstantiateFun create = nullptr;
    SSP::DescriptorFun describe = nullptr;
    SSP::VersionFun version = nullptr;
    std::string name;                          // "pmix"
    std::string error;
};

// --- log (for testing: /tmp/statetap-<name>.log, capped) -------------------------------------------
FILE* g_log = nullptr;
int g_logLines = 0;

std::mutex g_logMutex;

void logf(const char* fmt, ...) {
    std::lock_guard<std::mutex> l(g_logMutex);
    if (!g_log || g_logLines > 3000) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fputc('\n', g_log);
    fflush(g_log);
    g_logLines++;
}

std::string selfPath() {
    Dl_info info;
    if (dladdr(reinterpret_cast<void*>(&selfPath), &info) && info.dli_fname) return info.dli_fname;
    return {};
}

Inner& inner() {
    static Inner in = [] {
        Inner r;
        std::string self = selfPath();
        std::string base = self.substr(self.find_last_of('/') + 1);
        r.name = base.size() > 3 && base.compare(base.size() - 3, 3, ".so") == 0
                     ? base.substr(0, base.size() - 3) : base;
        g_log = fopen(("/tmp/statetap-" + r.name + ".log").c_str(), "a");
        const char* dir = getenv("STATETAP_DIR");     // tests on a desktop; the SSP uses kInnerDir
        std::string path = std::string(dir ? dir : kInnerDir) + base;
        r.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!r.handle) {
            const char* e = dlerror();
            r.error = e ? e : "dlopen failed";
            logf("load %s: %s", path.c_str(), r.error.c_str());
            return r;
        }
        r.create = reinterpret_cast<SSP::InstantiateFun>(dlsym(r.handle, SSP::createInstanceName));
        r.describe = reinterpret_cast<SSP::DescriptorFun>(dlsym(r.handle, SSP::createDescriptorName));
        r.version = reinterpret_cast<SSP::VersionFun>(dlsym(r.handle, SSP::getApiVersionName));
        logf("load %s (self %s): create %p describe %p version %p", path.c_str(), self.c_str(),
             (void*)r.create, (void*)r.describe, (void*)r.version);
        return r;
    }();
    return in;
}

// --- base64 --------------------------------------------------------------------------------------
const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string b64(const uint8_t* p, size_t n) {
    std::string out;
    out.reserve((n + 2) / 3 * 4);
    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = uint32_t(p[i]) << 16;
        if (i + 1 < n) v |= uint32_t(p[i + 1]) << 8;
        if (i + 2 < n) v |= p[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < n ? kB64[(v >> 6) & 63] : '=';
        out += i + 2 < n ? kB64[v & 63] : '=';
    }
    return out;
}

bool unb64(const std::string& s, std::vector<uint8_t>& out) {
    int map[256];
    for (int& m : map) m = -1;
    for (int i = 0; i < 64; i++) map[(unsigned char)kB64[i]] = i;
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char c : s) {
        if (c == '=') break;
        if (map[c] < 0) return false;
        acc = (acc << 6) | uint32_t(map[c]);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t(acc >> bits));
        }
    }
    return true;
}

uint64_t fnv(const uint8_t* p, size_t n) {
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
    return h ^ n;
}

double secs(Clock::time_point a, Clock::time_point b) {
    return std::chrono::duration<double>(b - a).count();
}

std::vector<std::string> split(const std::string& s, char sep) {
    std::vector<std::string> f;
    size_t a = 0;
    for (;;) {
        size_t b = s.find(sep, a);
        f.push_back(s.substr(a, b == std::string::npos ? std::string::npos : b - a));
        if (b == std::string::npos) break;
        a = b + 1;
    }
    return f;
}

class Tap;

class TapEditor : public SSP::PluginEditorInterface {
public:
    explicit TapEditor(Tap& t) : tap_(t) {}
    void frameStart() override;
    void visibilityChanged(bool b) override;
    void renderToImage(unsigned char* buffer, int width, int height) override;
    void draw(int width, int height) override;
    SSP::PluginEditorInterface* inner = nullptr;

private:
    Tap& tap_;
};

class Tap : public SSP::PluginInterface {
public:
    explicit Tap(SSP::PluginInterface* in) : in_(in), editor_(*this) {
        uint32_t r = 0;
        int fd = open("/dev/urandom", O_RDONLY);
        if (fd >= 0) {
            if (read(fd, &r, sizeof r) != sizeof r) r = 0;
            close(fd);
        }
        id_ = 1 + (r ^ uint32_t(Clock::now().time_since_epoch().count())) % 99999;
        plugin_ = "tap." + inner().name;
        sock_ = socket(AF_INET, SOCK_DGRAM, 0);
        if (sock_ >= 0) {
            int yes = 1;
            setsockopt(sock_, SOL_SOCKET, SO_BROADCAST, &yes, sizeof yes);
            fcntl(sock_, F_SETFL, fcntl(sock_, F_GETFL) | O_NONBLOCK);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_ANY);
            a.sin_port = 0;
            bind(sock_, reinterpret_cast<sockaddr*>(&a), sizeof a);
        }
        if (const char* t = getenv("STATETAP_PI")) {  // tests: "host:port" instead of the broadcast
            std::string hp(t);
            size_t c = hp.find(':');
            testPi_.sin_family = AF_INET;
            testPi_.sin_port = htons(uint16_t(atoi(hp.c_str() + c + 1)));
            inet_pton(AF_INET, hp.substr(0, c).c_str(), &testPi_.sin_addr);
            haveTestPi_ = c != std::string::npos;
        }
        logf("instance %u created (inner %p)", id_.load(), (void*)in_);
        worker_ = std::thread([this] { run(); });
    }

    ~Tap() override {
        quit_ = true;
        if (worker_.joinable()) worker_.join();
        logf("instance %u deleted (frames %lu, reads %lu)", id_.load(), frames_.load(), reads_);
        delete in_;
        if (sock_ >= 0) close(sock_);
    }

    // Every call the SSP makes on its UI thread holds ui_, and so does the worker while it touches the
    // module: for the module, the worker's calls are just more UI-thread calls. The audio thread's calls
    // (process, encoderTurned) are left alone, as the SSP itself does when it calls getState / setState.
    SSP::PluginEditorInterface* getEditor() override {
        std::lock_guard<std::mutex> l(ui_);
        if (!editor_.inner) {
            editor_.inner = in_->getEditor();
            logf("instance %u getEditor -> %p", id_.load(), (void*)editor_.inner);
        }
        return &editor_;
    }

    void buttonPressed(int n, bool v) override { { std::lock_guard<std::mutex> l(ui_); in_->buttonPressed(n, v); } touched(); }
    void encoderPressed(int n, bool v) override { { std::lock_guard<std::mutex> l(ui_); in_->encoderPressed(n, v); } touched(); }
    void encoderTurned(int n, int v) override { in_->encoderTurned(n, v); touched(); }
    void inputEnabled(int n, bool v) override { std::lock_guard<std::mutex> l(ui_); in_->inputEnabled(n, v); }
    void outputEnabled(int n, bool v) override { std::lock_guard<std::mutex> l(ui_); in_->outputEnabled(n, v); }
    void prepare(double sr, int bs) override { std::lock_guard<std::mutex> l(ui_); in_->prepare(sr, bs); }
    void process(float** ch, int n, int s) override { in_->process(ch, n, s); }

    void getState(void** buffer, size_t* size) override {
        void* ib = nullptr;
        size_t is = 0;
        {
            std::lock_guard<std::mutex> l(ui_);
            in_->getState(&ib, &is);
        }
        size_t total = 9 + is;
        auto* out = new char[total];
        memcpy(out, "STAP", 4);
        out[4] = 1;
        uint32_t id = id_;
        memcpy(out + 5, &id, 4);
        if (ib && is) memcpy(out + 9, ib, is);
        delete[] static_cast<char*>(ib);
        *buffer = out;
        *size = total;
        logf("instance %u host getState: %zu bytes", id, is);
    }

    void setState(void* buffer, size_t size) override {
        auto* p = static_cast<char*>(buffer);
        std::lock_guard<std::mutex> l(ui_);
        if (size >= 9 && memcmp(p, "STAP", 4) == 0 && p[4] == 1) {
            uint32_t id;
            memcpy(&id, p + 5, 4);
            logf("instance %u host setState: id %u, %zu bytes", id_.load(), id, size - 9);
            id_ = id;
            in_->setState(p + 9, size - 9);
        } else {
            logf("instance %u host setState: unwrapped preset, %zu bytes", id_.load(), size);
            in_->setState(buffer, size);
        }
        touched();
    }

    std::mutex ui_;
    std::atomic<bool> visible{ false };
    std::atomic<unsigned long> frames_{ 0 };

private:
    void touched() { touches_.fetch_add(1, std::memory_order_relaxed); }

    // the worker thread: network, reading the state, applying states from the Pi
    void run() {
        auto now = Clock::now();
        Clock::time_point lastTouch = now, lastPoll = now - std::chrono::seconds(60);
        Clock::time_point lastBeat = lastPoll, lastSend = lastPoll, lastAlive = now;
        unsigned seen = touches_.load();
        bool pending = true;                    // read once at the start
        while (!quit_) {
            waitForPacket(10);
            receive();
            now = Clock::now();
            unsigned t = touches_.load(std::memory_order_relaxed);
            if (t != seen) {
                seen = t;
                lastTouch = now;
                pending = true;
            }
            // a big state is read less often (GRID: ~60 kB in ~20 ms)
            double poll = std::max(kPoll, readSecs_ * 200.0);
            bool due = (pending && secs(lastTouch, now) >= kSettle) || secs(lastPoll, now) >= poll || forceSend_;
            if (due && (secs(lastSend, now) >= kMinSend || forceSend_)) {
                pending = false;
                lastPoll = now;
                if (readAndSend()) lastSend = now;
            }
            if (secs(lastBeat, now) >= kHeartbeat) {
                lastBeat = now;
                send(line("state", std::to_string(seq_)), true);
            }
            if (secs(lastAlive, now) >= 60.0) {
                lastAlive = now;
                logf("instance %u alive: frames %lu, reads %lu, visible %d", id_.load(), frames_.load(), reads_,
                     (int)visible.load());
            }
        }
    }

    void waitForPacket(int ms) {
        if (sock_ < 0) {
            usleep(ms * 1000);
            return;
        }
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(sock_, &fds);
        timeval tv{ 0, ms * 1000 };
        select(sock_ + 1, &fds, nullptr, nullptr, &tv);
    }

    std::string line(const char* verb, const std::string& payload) const {
        return std::string("ssp1\t") + verb + "\t" + plugin_ + "\t" + std::to_string(id_.load()) + "\t" + payload;
    }

    void send(const std::string& text, bool broadcast) {
        if (sock_ < 0) return;
        sockaddr_in a{};
        if (haveTestPi_ && (broadcast || !havePi_)) {
            a = testPi_;
        } else if (broadcast || !havePi_) {
            a.sin_family = AF_INET;
            a.sin_port = htons(kPiPort);
            a.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        } else {
            a = pi_;
        }
        sendto(sock_, text.data(), text.size(), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
    }

    bool readAndSend() {
        void* b = nullptr;
        size_t n = 0;
        auto t0 = Clock::now();
        {
            std::lock_guard<std::mutex> l(ui_);
            in_->getState(&b, &n);
        }
        readSecs_ = secs(t0, Clock::now());
        auto* p = static_cast<const uint8_t*>(b);
        uint64_t h = p ? fnv(p, n) : 0;
        bool changed = h != lastHash_;
        if (reads_++ < 3 || changed)
            logf("instance %u read state: %zu bytes in %.0f us%s", id_.load(), n, readSecs_ * 1e6,
                 changed ? " (changed)" : "");
        bool sent = false;
        if (changed || forceSend_) {
            lastHash_ = h;
            seq_++;
            size_t count = n ? (n + kChunk - 1) / kChunk : 1;
            for (size_t i = 0; i < count; i++) {
                size_t off = i * kChunk, len = std::min(kChunk, n - std::min(n, off));
                send(line("blob", std::to_string(seq_) + "." + std::to_string(i) + "." +
                                      std::to_string(count) + "." + b64(p ? p + off : nullptr, len)),
                     false);
                if (count > 4) usleep(1500);  // Wi-Fi: don't burst a big state
            }
            sent = true;
        }
        forceSend_ = false;
        delete[] static_cast<char*>(b);
        return sent;
    }

    void receive() {
        if (sock_ < 0) return;
        static thread_local char buf[65536];
        for (;;) {
            sockaddr_in from{};
            socklen_t fl = sizeof from;
            ssize_t r = recvfrom(sock_, buf, sizeof buf, 0, reinterpret_cast<sockaddr*>(&from), &fl);
            if (r <= 0) break;
            std::string text(buf, size_t(r));
            while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
            auto f = split(text, '\t');
            if (f.size() < 4 || f[0] != "ssp1") continue;
            bool forUs = (f[2] == "*" || f[2] == plugin_) && (f[3] == "*" || f[3] == std::to_string(id_.load()));
            if (!forUs) continue;
            pi_ = from;
            havePi_ = true;
            if (f[1] == "query") {
                send(line("state", std::to_string(seq_)), false);
                forceSend_ = true;
            } else if (f[1] == "putblob" && f.size() > 4) {
                putChunk(f[4]);
            }
        }
    }

    void putChunk(const std::string& payload) {
        auto f = split(payload, '.');
        if (f.size() != 4) return;
        unsigned long seq = strtoul(f[0].c_str(), nullptr, 10);
        size_t idx = strtoul(f[1].c_str(), nullptr, 10), count = strtoul(f[2].c_str(), nullptr, 10);
        if (count == 0 || count > 4096 || idx >= count) return;
        if (seq != inSeq_ || inParts_.size() != count) {
            inSeq_ = seq;
            inParts_.assign(count, {});
            inHave_.assign(count, false);
        }
        std::vector<uint8_t> bytes;
        if (!unb64(f[3], bytes)) return;
        inParts_[idx] = std::move(bytes);
        inHave_[idx] = true;
        for (bool h : inHave_)
            if (!h) return;
        std::vector<uint8_t> all;
        for (auto& part : inParts_) all.insert(all.end(), part.begin(), part.end());
        inParts_.clear();
        inHave_.clear();
        inSeq_ = ~0ul;
        auto t0 = Clock::now();
        {
            std::lock_guard<std::mutex> l(ui_);
            in_->setState(all.data(), all.size());
        }
        logf("instance %u state from the Pi applied: %zu bytes in %.0f us (visible %d)", id_.load(), all.size(),
             secs(t0, Clock::now()) * 1e6, (int)visible.load());
        forceSend_ = true;                     // report it back, so the Pi knows it took
    }

    SSP::PluginInterface* in_;
    TapEditor editor_;
    std::atomic<uint32_t> id_{ 0 };
    std::string plugin_;
    int sock_ = -1;
    sockaddr_in pi_{}, testPi_{};
    bool havePi_ = false, haveTestPi_ = false;
    std::atomic<unsigned> touches_{ 0 };
    std::atomic<bool> quit_{ false };
    bool forceSend_ = false;
    double readSecs_ = 0;
    uint64_t lastHash_ = 0;
    unsigned long seq_ = 0, reads_ = 0;
    unsigned long inSeq_ = ~0ul;
    std::vector<std::vector<uint8_t>> inParts_;
    std::vector<bool> inHave_;
    std::thread worker_;
};

void TapEditor::frameStart() {
    tap_.frames_++;
    std::lock_guard<std::mutex> l(tap_.ui_);
    if (inner) inner->frameStart();
}
void TapEditor::visibilityChanged(bool b) {
    tap_.visible = b;
    std::lock_guard<std::mutex> l(tap_.ui_);
    if (inner) inner->visibilityChanged(b);
}
void TapEditor::renderToImage(unsigned char* buffer, int width, int height) {
    std::lock_guard<std::mutex> l(tap_.ui_);
    if (inner) inner->renderToImage(buffer, width, height);
}
void TapEditor::draw(int width, int height) {
    std::lock_guard<std::mutex> l(tap_.ui_);
    if (inner) inner->draw(width, height);
}

}  // namespace

EXPORT SSP::PluginDescriptor* createDescriptor() {
    auto& in = inner();
    if (!in.describe) {
        auto* d = new SSP::PluginDescriptor;
        d->name = "statetap: " + in.name + " missing";
        d->descriptiveName = in.error;
        d->manufacturerName = "statetap";
        d->version = "0";
        return d;
    }
    return in.describe();
}

EXPORT SSP::PluginInterface* createInstance() {
    auto& in = inner();
    if (!in.create) return nullptr;
    SSP::PluginInterface* p = in.create();
    return p ? new Tap(p) : nullptr;
}

EXPORT void getApiVersion(unsigned& major, unsigned& minor) {
    auto& in = inner();
    if (in.version) {
        in.version(major, minor);
        return;
    }
    major = SSP::API_MAJOR_VERSION;
    minor = SSP::API_MINOR_VERSION;
}
