// Crash log for the SSP: when the host process faults (SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT),
// write what is needed to find the cause to a file on the card, then let the crash go on exactly
// as before (the previous handler, or the default, runs next and SYNTHOR is restarted by its script).
//
//   ---- signal 11 (SIGSEGV) fault addr 0x...  pc 0x...  lr 0x...  sp 0x...  thread 1234
//   backtrace (as far as the unwinder gets on ARM)
//   /proc/self/maps lines for .so files: base addresses, to turn pc / lr into source lines with
//     arm-linux-gnueabihf-addr2line -f -C -e build-ssp/trip.so <pc - base of trip.so>
//
// Only async-signal-safe calls in the handler (open, write, read, close, fsync); backtrace() is
// called once at install so its library is loaded before a crash.
// The handler stays installed while the plugin is loaded; uninstall() puts the previous one back
// (only if ours is still the current one) before the .so can be unloaded.
#pragma once

#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

#include <atomic>
#include <cstdint>
#include <cstring>

namespace crashlog {

constexpr int kSignals[] = { SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT };

struct State {
    struct sigaction old[NSIG];
    const char* path = "/media/BOOT/trip/crash.log";
    std::atomic<int> users{ 0 };
};
inline State& state() {
    static State s;
    return s;
}

inline void put(int fd, const char* s) { (void)!write(fd, s, std::strlen(s)); }
inline void putHex(int fd, uintptr_t v) {
    char b[11] = "0x00000000";
    for (int i = 0; i < 8; ++i) {
        const int d = int((v >> (28 - 4 * i)) & 15u);
        b[2 + i] = char(d < 10 ? '0' + d : 'a' + d - 10);
    }
    (void)!write(fd, b, 10);
}
inline void putDec(int fd, long v) {
    char b[24];
    int n = 0;
    const bool neg = v < 0;
    unsigned long u = neg ? 0ul - (unsigned long)v : (unsigned long)v;
    do {
        b[n++] = char('0' + u % 10);
        u /= 10;
    } while (u && n < 22);
    if (neg) b[n++] = '-';
    char out[24];
    for (int i = 0; i < n; ++i) out[i] = b[n - 1 - i];
    (void)!write(fd, out, size_t(n));
}

inline const char* name(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGBUS: return "SIGBUS";
        case SIGILL: return "SIGILL";
        case SIGFPE: return "SIGFPE";
        case SIGABRT: return "SIGABRT";
        default: return "?";
    }
}

// copy the lines of /proc/self/maps that name a shared object (their start addresses = bases)
inline void copyMaps(int fd) {
    const int m = open("/proc/self/maps", O_RDONLY);
    if (m < 0) return;
    char buf[4096], line[512];
    int len = 0;
    for (;;) {
        const ssize_t n = read(m, buf, sizeof buf);
        if (n <= 0) break;
        for (ssize_t i = 0; i < n; ++i) {
            if (len < int(sizeof line) - 1) line[len++] = buf[i];
            if (buf[i] != '\n') continue;
            line[len] = 0;
            if (std::strstr(line, ".so") && std::strstr(line, "r-xp")) (void)!write(fd, line, size_t(len));
            len = 0;
        }
    }
    close(m);
}

inline void handler(int sig, siginfo_t* si, void* ctx) {
    State& st = state();
    const int fd = open(st.path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd >= 0) {
        put(fd, "---- signal ");
        putDec(fd, sig);
        put(fd, " (");
        put(fd, name(sig));
        put(fd, ") fault addr ");
        putHex(fd, uintptr_t(si ? si->si_addr : nullptr));
#if defined(__arm__)
        const auto* uc = static_cast<const ucontext_t*>(ctx);
        put(fd, "  pc ");
        putHex(fd, uintptr_t(uc->uc_mcontext.arm_pc));
        put(fd, "  lr ");
        putHex(fd, uintptr_t(uc->uc_mcontext.arm_lr));
        put(fd, "  sp ");
        putHex(fd, uintptr_t(uc->uc_mcontext.arm_sp));
#else
        (void)ctx;
#endif
        put(fd, "  thread ");
        putDec(fd, long(syscall(SYS_gettid)));
        put(fd, "\nbacktrace:\n");
        void* frames[48];
        const int n = backtrace(frames, 48);
        backtrace_symbols_fd(frames, n, fd);
        put(fd, "modules:\n");
        copyMaps(fd);
        fsync(fd);
        close(fd);
    }
    // carry on as if we had never been here: the previous handler (or the default) handles it
    sigaction(sig, &st.old[sig], nullptr);
    raise(sig);
}

inline void install() {
    State& st = state();
    if (st.users.fetch_add(1) != 0) return;
    void* warm[4];
    (void)backtrace(warm, 4);  // loads the unwinder now, not inside the handler
    for (int sig : kSignals) {
        struct sigaction sa;
        std::memset(&sa, 0, sizeof sa);
        sa.sa_sigaction = handler;
        sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
        sigemptyset(&sa.sa_mask);
        sigaction(sig, &sa, &st.old[sig]);
    }
}

inline void uninstall() {
    State& st = state();
    if (st.users.fetch_sub(1) != 1) return;
    for (int sig : kSignals) {
        struct sigaction cur;
        if (sigaction(sig, nullptr, &cur) == 0 && (cur.sa_flags & SA_SIGINFO) && cur.sa_sigaction == handler)
            sigaction(sig, &st.old[sig], nullptr);
    }
}

}  // namespace crashlog
