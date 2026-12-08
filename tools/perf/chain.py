#!/usr/bin/env python3
"""The patch's audio chain in real time: when our modules finish each host block.

  tools/perf/chain.py [host=ssp-wifi] [--block 128] [--rate 48000] [--worst 5]
  tools/perf/chain.py --dir <folder with chain-*.txt>        (analyse fetched files only)

Starts sspkit's chain trace (touch /tmp/ssp-chain: every instance of our modules records 10 s of
its blocks' start and end on the shared steady clock, see common/sspkit/PerfDump.h), fetches
/tmp/chain-*.txt into tools/perf/chain-<time>/ and puts the host's blocks back together.

A host block (128 samples = 2.67 ms) starts when the host wakes its audio threads; our modules
start shortly after. The block boundaries are found from the starts: the part of the period in
which no module ever starts is the idle tail, the boundary sits at its end. Per block it prints
when our LAST module finished, as a share of the block ("done at"): above 100 % our part of the
chain ran into the next block. Other modules (GRID, pmix, mmx4) and the host's mixing come on top
and are not measured: ours are a lower bound. The worst blocks are shown as a timeline.
"""
import argparse
import glob
import os
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def ssh(host, cmd):
    return subprocess.run(['ssh', 'root@' + host, cmd], capture_output=True, text=True).stdout


def fetch(host):
    ssh(host, 'rm -f /tmp/chain-*.txt; touch /tmp/ssp-chain')
    print('tracing 10 s on %s (play as usual; screens as you like)' % host)
    time.sleep(13)
    names = []
    for _ in range(8):  # each instance writes a second after its 10 s (housekeeping, 1 / s)
        names = ssh(host, 'ls /tmp/chain-*.txt 2>/dev/null').split()
        time.sleep(1.5)
        if names and len(ssh(host, 'ls /tmp/chain-*.txt 2>/dev/null').split()) == len(names):
            break
    ssh(host, 'rm -f /tmp/ssp-chain')
    if not names:
        sys.exit('no traces: are the modules running (and built with the chain trace)?')
    out = os.path.join(HERE, time.strftime('chain-%Y%m%d-%H%M%S'))
    os.makedirs(out, exist_ok=True)
    for n in names:
        open(os.path.join(out, os.path.basename(n)), 'w').write(ssh(host, 'cat ' + n))
    return out


def load(folder):
    mods = {}
    for path in sorted(glob.glob(os.path.join(folder, 'chain-*.txt'))):
        lines = open(path).read().split('\n')
        if not lines or not lines[0].startswith('chain'):
            continue
        _, name, ident, _ = lines[0].split()
        iv = [tuple(int(x) for x in l.split()) for l in lines[1:] if l.strip()]
        if iv:
            mods['%s-%s' % (name, ident)] = iv
    return mods


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('host', nargs='?', default='ssp-wifi')
    ap.add_argument('--dir')
    ap.add_argument('--block', type=int, default=128)
    ap.add_argument('--rate', type=float, default=48000.0)
    ap.add_argument('--worst', type=int, default=5)
    a = ap.parse_args()
    folder = a.dir or fetch(a.host)
    mods = load(folder)
    if not mods:
        sys.exit('no traces in ' + folder)
    P = a.block / a.rate * 1e9  # ns
    # a common time span: where every module was tracing
    t_lo = max(iv[0][0] for iv in mods.values())
    t_hi = min(iv[-1][0] for iv in mods.values())
    # block phase: starts modulo P; the boundary is at the end of the widest gap without starts
    bins = 200
    hist = [0] * bins
    for iv in mods.values():
        for s, e in iv:
            if t_lo <= s <= t_hi:
                hist[int(((s - t_lo) % P) / P * bins) % bins] += 1
    best, best_len = 0, -1
    for i in range(bins):  # longest circular run of empty bins starting at i
        if hist[i] or hist[i - 1] == 0:
            continue
        j = i
        while hist[j % bins] == 0 and j - i < bins:
            j += 1
        if j - i > best_len:
            best, best_len = i, j - i
    phase = ((best + max(best_len, 0)) % bins) / bins * P  # first bin after the gap
    base = t_lo + phase - P  # a boundary before everything
    blocks = {}
    for name, iv in mods.items():
        for s, e in iv:
            if not (t_lo <= s <= t_hi):
                continue
            k = int((s - base) // P)
            blocks.setdefault(k, []).append((s, e, name))
    done = []
    for k, items in blocks.items():
        b0 = base + k * P
        done.append(((max(e for s, e, n in items) - b0) / P, k))
    done.sort()
    vals = [d for d, k in done]
    pc = lambda q: 100.0 * vals[min(len(vals) - 1, int(q * (len(vals) - 1)))]
    late = sum(1 for v in vals if v > 1.0)
    print('%d modules, %d host blocks (%.1f s); block %d samples = %.2f ms' % (
        len(mods), len(vals), len(vals) * P / 1e9, a.block, P / 1e6))
    print('our last module done at (share of the block, from its start):')
    print('  median %.0f %%  p90 %.0f %%  p99 %.0f %%  p99.9 %.0f %%  max %.0f %%   blocks past 100 %%: %d'
          % (pc(0.5), pc(0.9), pc(0.99), pc(0.999), pc(1.0), late))
    # per module: when it starts and ends within the block (median / p99), its own time
    print('per module (in the block: start median, end median / p99; own time median / max):')
    per = {}
    for k, items in blocks.items():
        b0 = base + k * P
        for s, e, n in items:
            per.setdefault(n, []).append(((s - b0) / P, (e - b0) / P, (e - s) / P))
    for n in sorted(per, key=lambda n: sorted(x[1] for x in per[n])[len(per[n]) // 2]):
        st = sorted(x[0] for x in per[n])
        en = sorted(x[1] for x in per[n])
        ow = sorted(x[2] for x in per[n])
        m = len(en) // 2
        print('  %-14s start %4.0f %%  end %4.0f / %4.0f %%  own %4.0f / %4.0f %%' % (
            n, 100 * st[m], 100 * en[m], 100 * en[int(0.99 * (len(en) - 1))], 100 * ow[m], 100 * ow[-1]))
    print('the %d worst blocks (start - end of each module, %% of the block):' % a.worst)
    for d, k in reversed(done[-a.worst:]):
        b0 = base + k * P
        items = sorted(blocks[k])
        row = '  '.join('%s %.0f-%.0f' % (n.split('-')[0], 100 * (s - b0) / P, 100 * (e - b0) / P) for s, e, n in items)
        print('  %.0f %%: %s' % (100 * d, row))
    print('(traces in %s)' % folder)


if __name__ == '__main__':
    main()
