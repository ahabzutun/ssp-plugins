#!/usr/bin/env python3
"""Analyse a recording of cpurec.sh: the whole SSP per screen, each module's audio load and slowest
blocks, and the moments when a module's slowest block went high (spikes).

    python3 tools/perf/cpuana.py cpulog.txt [--spike 60]

100 % = one core (the SSP has four). Threads: `dsp` = audio, `ALSA` = host I/O, the SYNTHOR main
thread = UI. The screen shown is the module whose frame count rises (PerfDump.h), so a tour's order
doesn't matter; "(none, ...)" is the patching screen (UI quiet) or a module that is not ours (busy).
"""
import argparse
from collections import defaultdict


def load(path):
    S, cur = [], None
    for l in open(path).read().split('\n'):
        if l.startswith('T '):
            if cur:
                S.append(cur)
            cur = {'t': float(l[2:]), 'cpu': {}, 'th': {}, 'p': {}}
        elif cur is None:
            continue
        elif l.startswith('cpu'):
            f = l.split()
            v = list(map(int, f[1:8]))
            cur['cpu'][f[0]] = (sum(v) - v[3] - v[4], sum(v))
        elif l.startswith('S '):
            s = l[2:]
            if '(' not in s or ')' not in s:
                continue  # a thread that ended while being read
            a, b = s.index('('), s.rindex(')')
            r = s[b + 2:].split()
            cur['th'][int(s[:a])] = (s[a + 1:b], int(r[11]) + int(r[12]))
        elif l.startswith('P '):
            f = l.split()
            if len(f) < 17:
                continue
            g = lambda k: int(f[k]) if len(f) > 19 else 0
            cur['p'][f[1] + '-' + f[2]] = dict(
                name=f[1], ms=float(f[3]), busy=int(f[5]), audio=int(f[6]), peak=float(f[8]), frames=int(f[10]),
                painted=int(f[11]), gl=int(f[12]), paint=int(f[13]), copy=int(f[14]), ovl=int(f[15]), glus=int(f[16]),
                pin=g(17), pdraw=g(18), pout=g(19))
    if cur:
        S.append(cur)
    return S


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('log')
    ap.add_argument('--spike', type=float, default=60.0, help='slowest block above this %% is listed')
    args = ap.parse_args()
    S = load(args.log)
    if len(S) < 3:
        print('too few samples')
        return
    pid = min(S[0]['th'])

    def cat(tid, comm):
        return 'UI' if tid == pid else 'dsp' if comm == 'dsp' else 'ALSA' if comm == 'ALSA' else 'other'

    # per sample: thread loads, the screen shown
    rows = []
    for a, b in zip(S, S[1:]):
        dt = b['t'] - a['t']
        c = defaultdict(float)
        for tid, (comm, tk) in b['th'].items():
            if tid in a['th']:
                c[cat(tid, comm)] += (tk - a['th'][tid][1]) / dt
        ca, cb = a['cpu']['cpu'], b['cpu']['cpu']
        tot = 400.0 * (cb[0] - ca[0]) / max(1, cb[1] - ca[1])
        shown = None
        for k, p in b['p'].items():
            q = a['p'].get(k)
            if q and p['frames'] > q['frames']:
                shown = p['name']
        rows.append(dict(t=b['t'] - S[0]['t'], c=c, tot=tot, shown=shown, a=a, b=b))
    # modules write once a second: keep the screen across one-sample gaps
    for i in range(1, len(rows) - 1):
        if rows[i]['shown'] is None and rows[i - 1]['shown'] and rows[i - 1]['shown'] == rows[i + 1]['shown']:
            rows[i]['shown'] = rows[i - 1]['shown']

    segs = []
    for r in rows:
        lab = r['shown'] or ('(none, UI %s)' % ('quiet' if r['c']['UI'] < 12 else 'busy'))
        if segs and segs[-1]['lab'] == lab:
            segs[-1]['rows'].append(r)
        else:
            segs.append({'lab': lab, 'rows': [r]})

    print('SCREENS (segments of 4 samples or more, in order; per second of the segment)')
    print('%-22s %5s %6s %6s %6s %6s | module screen: frames, repaints x ms, copy, overlay, GL (ms/s)' %
          ('screen', 'from', 'UI%', 'audio%', 'ALSA%', 'total%'))
    for s in segs:
        R = s['rows']
        if len(R) < 4:
            continue
        avg = lambda f: sum(f(r) for r in R) / len(R)
        extra = ''
        if not s['lab'].startswith('('):
            a, b = R[0]['a']['p'], R[-1]['b']['p']
            ks = [k for k in b if b[k]['name'] == s['lab'] and k in a]
            if ks:
                p, q = b[ks[0]], a[ks[0]]
                sec = (p['ms'] - q['ms']) / 1000.0
                if sec > 0:
                    d = lambda key: (p[key] - q[key]) / 1000.0 / sec
                    rp = (p['painted'] - q['painted'])
                    extra = '%4.1f fps, %4.1f x %5.1f ms = %4.0f, copy %3.0f, overlay %3.0f, GL %3.0f' % (
                        (p['frames'] - q['frames']) / sec, rp / sec, (p['paint'] - q['paint']) / 1000.0 / max(1, rp),
                        d('paint'), d('copy'), d('ovl'), d('glus'))
                    if p['pin'] or p['pdraw']:
                        extra += '  [patch in %3.0f, draw %3.0f, out %3.0f]' % (d('pin'), d('pdraw'), d('pout'))
        print('%-22s %5.0f %6.1f %6.1f %6.1f %6.1f | %s' % (
            s['lab'], R[0]['t'], avg(lambda r: r['c']['UI']), avg(lambda r: r['c']['dsp']),
            avg(lambda r: r['c']['ALSA']), avg(lambda r: r['tot']), extra))

    print('\nAUDIO per module instance (whole recording)')
    tot, res = 0.0, []
    for k in sorted(set(k for s in S for k in s['p'])):
        seen = [s['p'][k] for s in S if k in s['p']]
        busy = (seen[-1]['busy'] - seen[0]['busy']) / 1e9
        aud = (seen[-1]['audio'] - seen[0]['audio']) / 1e9
        if aud <= 0:
            continue
        peaks = sorted(p['peak'] for p in seen)
        res.append((100 * busy / aud, k, peaks[-1], peaks[len(peaks) // 2]))
        tot += 100 * busy / aud
    for ld, k, pk, med in sorted(res, reverse=True):
        print('  %-18s %5.1f %%  slowest block (2 s windows): median %4.1f %%, max %5.1f %%' % (k, ld, 100 * med, 100 * pk))
    dsp = sum(r['c']['dsp'] for r in rows) / len(rows)
    print('  %-18s %5.1f %%' % ('sum of ours', tot))
    print('  audio threads %.1f %% -> not ours (other modules, host mixing): %.1f %%' % (dsp, dsp - tot))
    print('  ALSA %.1f %%, other threads %.1f %%' % (sum(r['c']['ALSA'] for r in rows) / len(rows),
                                                   sum(r['c']['other'] for r in rows) / len(rows)))

    print('\nSPIKES (a module\'s slowest block above %.0f %%; the meter holds a peak ~2 s)' % args.spike)
    prev, n = {}, 0
    for s in S:
        hi = [(k, v['peak']) for k, v in s['p'].items() if 100 * v['peak'] > args.spike and
              (k not in prev or prev[k]['peak'] != v['peak'])]
        if hi:
            shown = [v['name'] for k, v in s['p'].items() if k in prev and v['frames'] > prev[k]['frames']]
            print('  %5.0f s  %s   (screen: %s)' % (s['t'] - S[0]['t'], ', '.join('%s %.0f %%' % (k, 100 * p) for k, p in hi),
                                                  ', '.join(shown) or 'none of ours'))
            n += 1
        prev = s['p']
    if not n:
        print('  none')


if __name__ == '__main__':
    main()
