#!/usr/bin/env python3
"""Where a module's screen spends its time, from sspkit's UiProfiler (common/sspkit/UiProfiler.h).

  tools/perf/uiprof.py <name> [host=ssp-wifi] [--seconds 20] [--top 40] [--so path/to/<name>.so]

Starts the profiler on the SSP (touch /tmp/<name>-uiprof; show the module's screen meanwhile),
waits for /tmp/<name>-uiprof.txt, fetches it to tools/perf/uiprof-<name>.txt and prints the
functions the screen's thread was in: the module's own .so resolved through its symbols
(<name>/build-ssp/<name>.so, not stripped), other libraries by name. --file <txt> analyses a
fetched file without the SSP. Needs arm-linux-gnueabihf-addr2line (or -nm) on the PATH.
"""
import argparse
import bisect
import collections
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
REPO = os.path.dirname(os.path.dirname(HERE))


def ssh(host, cmd):
    return subprocess.run(['ssh', 'root@' + host, cmd], capture_output=True, text=True).stdout


def symbols(so, dynamic=False):
    """sorted (address, name) of the .so's functions (nm -C, text symbols; -D: exported only)"""
    out = subprocess.run(['arm-linux-gnueabihf-nm', '-C', '--defined-only'] + (['-D'] if dynamic else []) + [so],
                         capture_output=True, text=True).stdout
    syms = []
    for line in out.splitlines():
        parts = line.split(' ', 2)
        if len(parts) == 3 and parts[1] in 'tTwW':
            syms.append((int(parts[0], 16) & ~1, parts[2]))
    syms.sort()
    return syms


def short(name):
    """drop argument lists and long template parts: juce::EdgeTable::EdgeTable(...) -> juce::EdgeTable::EdgeTable"""
    depth, out = 0, []
    for ch in name:
        if ch in '(<':
            if depth == 0 and ch == '(':
                break
            depth += 1
            if depth == 1:
                out.append('<>')
            continue
        if ch in ')>':
            depth = max(0, depth - 1)
            continue
        if depth == 0:
            out.append(ch)
    return ''.join(out)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('name')
    ap.add_argument('host', nargs='?', default='ssp-wifi')
    ap.add_argument('--seconds', type=int, default=20)
    ap.add_argument('--top', type=int, default=40)
    ap.add_argument('--so')
    ap.add_argument('--file')
    a = ap.parse_args()
    so = a.so or os.path.join(REPO, a.name, 'build-ssp', a.name + '.so')
    path = a.file
    if not path:
        ssh(a.host, 'rm -f /tmp/%s-uiprof.txt; touch /tmp/%s-uiprof' % (a.name, a.name))
        print('profiling the %s screen for %d s: keep it shown (and playing)' % (a.name, a.seconds))
        time.sleep(a.seconds)
        ssh(a.host, 'rm -f /tmp/%s-uiprof' % a.name)  # stops it at its next check
        for _ in range(10):
            time.sleep(1.5)
            text = ssh(a.host, 'cat /tmp/%s-uiprof.txt 2>/dev/null' % a.name)
            if text.startswith('uiprof'):
                break
        else:
            sys.exit('no profile: was the %s screen shown? (the profiler runs on its drawing thread)' % a.name)
        path = os.path.join(HERE, 'uiprof-%s.txt' % a.name)
        open(path, 'w').write(text)
    maps, pcs, ms, cpu = [], [], 0.0, None
    for line in open(path):
        if line.startswith('uiprof'):
            f = line.split()
            ms = float(f[1])
            cpu = float(f[4]) if len(f) > 4 else None
        elif line.startswith('map '):
            f = line.split()
            lo, hi = (int(x, 16) for x in f[1].split('-'))
            maps.append((lo, hi, int(f[3], 16), f[6] if len(f) > 6 else '?'))
        elif line.startswith('#'):
            print(line.strip())  # e.g. '# lost n': records the ring dropped
        elif line.strip():
            pcs.append(int(line, 16))
    syms = symbols(so) if os.path.exists(so) else []
    addrs = [s[0] for s in syms]
    # system libraries with many samples (libc's memcpy, ...): fetched once into tools/perf/libs
    libsyms = {}
    counts = collections.Counter(next((m[3] for m in maps if m[0] <= pc < m[1]), '?') for pc in pcs)
    for path, c in counts.items():
        if path == '?' or os.path.basename(path) == os.path.basename(so) or c < 0.03 * max(1, len(pcs)):
            continue
        local = os.path.join(HERE, 'libs', os.path.basename(path))
        if not os.path.exists(local) and not a.file:
            os.makedirs(os.path.dirname(local), exist_ok=True)
            data = subprocess.run(['ssh', 'root@' + a.host, 'cat ' + path], capture_output=True).stdout
            if data:
                open(local, 'wb').write(data)
        if os.path.exists(local):
            ls = symbols(local, dynamic=True)
            libsyms[path] = ([x[0] for x in ls], ls)
    funcs, libs = collections.Counter(), collections.Counter()
    for pc in pcs:
        m = next((m for m in maps if m[0] <= pc < m[1]), None)
        if not m:
            libs['?'] += 1
            continue
        lib = os.path.basename(m[3])
        libs[lib] += 1
        if lib == os.path.basename(so) and syms:
            off = pc - m[0] + m[2]
            i = bisect.bisect_right(addrs, off) - 1
            funcs[short(syms[i][1]) if i >= 0 else '?'] += 1
        elif m[3] in libsyms and libsyms[m[3]][0]:
            la, ls = libsyms[m[3]]
            i = bisect.bisect_right(la, pc - m[0] + m[2]) - 1
            funcs['%s [%s]' % (ls[i][1].split('@')[0] if i >= 0 else '?', lib)] += 1
        else:
            funcs['[' + lib + ']'] += 1
    n = max(1, len(pcs))
    # cpu: the perf event's own count, the thread's CPU time while profiling
    load = ('%.0f %% of a core' % (100.0 * cpu / max(1.0, ms))) if cpu else 'CPU time not recorded'
    print('%d samples over %.1f s; the screen thread used %s' % (len(pcs), ms / 1000.0, load))
    print('by library:')
    for lib, c in libs.most_common(8):
        print('  %5.1f %%  %s' % (100.0 * c / n, lib))
    print('by function:')
    for f, c in funcs.most_common(a.top):
        print('  %5.1f %%  %s' % (100.0 * c / n, f))


if __name__ == '__main__':
    main()
