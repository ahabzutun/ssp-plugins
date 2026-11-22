#!/usr/bin/env python3
"""
schwarm-pack: turn a few audio files into a Schwarm pack folder.

    python3 tools/schwarm-pack.py <pack-folder> <file.wav> [<file.wav> ...] [--fragments 128] (up to 128) [--name NAME]

Writes <pack-folder>/audio.wav (all fragments back to back, mono, 48 kHz, 32-bit float),
fragments.txt (start length source loud bright noisy len pitch homeX homeY per line) and pack.txt.

Chopping: loudness in 5 ms windows; strong rises become fragment starts. Fragments are shared out
across the sources in proportion to their length, with a minimum gap so one attack cannot fill the list.
Needs only numpy. Reads WAV (PCM 8/16/24/32-bit, float 32/64, any channel count, WAVE_FORMAT_EXTENSIBLE).
"""
import argparse
import os
import struct
import sys

import numpy as np

SR = 48000
MAX_FRAG_S = 2.0
MIN_FRAG_S = 0.04
MAX_PACK_S = 180.0
FADE_S = 0.002


def read_wav(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:4] != b"RIFF" or data[8:12] != b"WAVE":
        raise ValueError("not a WAV file")
    pos, fmt, raw = 12, None, None
    while pos + 8 <= len(data):
        cid, size = data[pos:pos + 4], struct.unpack("<I", data[pos + 4:pos + 8])[0]
        body = data[pos + 8:pos + 8 + size]
        if cid == b"fmt ":
            tag, ch, rate = struct.unpack("<HHI", body[:8])
            bits = struct.unpack("<H", body[14:16])[0]
            if tag == 0xFFFE and len(body) >= 26:
                tag = struct.unpack("<H", body[24:26])[0]
            fmt = (tag, ch, rate, bits)
        elif cid == b"data":
            raw = body
        pos += 8 + size + (size & 1)
    if fmt is None or raw is None:
        raise ValueError("missing fmt or data chunk")
    tag, ch, rate, bits = fmt
    bps = bits // 8
    n = len(raw) // (bps * ch)
    raw = raw[: n * bps * ch]
    if tag == 3 and bits == 32:
        x = np.frombuffer(raw, "<f4").astype(np.float64)
    elif tag == 3 and bits == 64:
        x = np.frombuffer(raw, "<f8")
    elif tag == 1 and bits == 8:
        x = (np.frombuffer(raw, np.uint8).astype(np.float64) - 128.0) / 128.0
    elif tag == 1 and bits == 16:
        x = np.frombuffer(raw, "<i2") / 32768.0
    elif tag == 1 and bits == 24:
        b = np.frombuffer(raw, np.uint8).reshape(-1, 3).astype(np.int32)
        v = b[:, 0] | (b[:, 1] << 8) | (b[:, 2] << 16)
        v = np.where(v >= 1 << 23, v - (1 << 24), v)
        x = v / 8388608.0
    elif tag == 1 and bits == 32:
        x = np.frombuffer(raw, "<i4") / 2147483648.0
    else:
        raise ValueError(f"unsupported WAV format {tag}/{bits} bit")
    x = x.reshape(-1, ch).mean(axis=1)
    return x, rate


def resample(x, rate):
    if rate == SR or len(x) < 2:
        return x
    n = int(round(len(x) * SR / rate))
    t = np.arange(n) * (rate / SR)
    return np.interp(t, np.arange(len(x)), x)


def onsets(x, count):
    """Up to `count` fragment start points, from strong rises in 5 ms loudness."""
    hop = int(0.005 * SR)
    frames = len(x) // hop
    if frames < 4:
        return [0]
    rms = np.sqrt(np.mean(x[: frames * hop].reshape(frames, hop) ** 2, axis=1) + 1e-12)
    db = 20 * np.log10(rms + 1e-9)
    # rise in dB over the lowest of the previous 3 windows (15 ms)
    prev = np.minimum.reduce([np.r_[np.full(k, db[0]), db[:-k]] for k in (1, 2, 3)])
    rise = np.maximum(0.0, db - prev) * (db > db.max() - 50)  # ignore the noise floor
    min_gap = max(1, int((len(x) / SR / max(count, 1)) * 0.35 / 0.005))  # spread starts over the file
    min_gap = max(min_gap, int(MIN_FRAG_S / 0.005))
    order = np.argsort(-rise)
    chosen = []
    taken = np.zeros(frames, bool)
    for f in order:
        if len(chosen) >= count or rise[f] <= 0.5:
            break
        if taken[max(0, f - min_gap): f + min_gap].any():
            continue
        taken[f] = True
        chosen.append(f)
    if 0 not in chosen and len(chosen) < count:
        chosen.append(0)
    # quiet material with few rises: fill with even cuts
    if len(chosen) < count:
        step = max(min_gap, frames // max(count, 1))
        for f in range(0, frames, step):
            if len(chosen) >= count:
                break
            if not taken[max(0, f - min_gap // 2): f + min_gap // 2 + 1].any():
                taken[f] = True
                chosen.append(f)
    # back off each start to the quiet point just before the rise (keeps the attack whole)
    starts = []
    for f in sorted(chosen):
        s = f * hop
        lo = max(0, s - hop * 2)
        seg = np.abs(x[lo: s + hop])
        starts.append(lo + int(np.argmin(seg)) if len(seg) else s)
    return sorted(set(starts))


def features(seg):
    rms = float(np.sqrt(np.mean(seg ** 2) + 1e-12))
    spec = np.abs(np.fft.rfft(seg[: 8192] * np.hanning(min(len(seg), 8192))))
    freqs = np.fft.rfftfreq(min(len(seg), 8192), 1.0 / SR)
    energy = spec ** 2
    bright = float(energy[freqs > 2000].sum() / (energy.sum() + 1e-12))
    zc = float(np.mean(np.abs(np.diff(np.sign(seg[: 8192])))) / 2.0)
    pitch = 0.0
    w = seg[: 4096]
    if len(w) > 1024 and rms > 1e-3:
        ac = np.correlate(w, w, "full")[len(w) - 1:]
        ac /= ac[0] + 1e-12
        lo, hi = int(SR / 1000), int(SR / 50)
        if hi < len(ac):
            k = lo + int(np.argmax(ac[lo:hi]))
            if ac[k] > 0.5:
                pitch = float(np.clip((np.log2(SR / k / 50.0)) / np.log2(1000 / 50.0), 0, 1))
    return rms, bright, zc, pitch


def ranks(v):
    v = np.asarray(v, float)
    if len(v) < 2:
        return np.full(len(v), 0.5)
    r = np.argsort(np.argsort(v, kind="stable"), kind="stable")
    return r / (len(v) - 1)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pack")
    ap.add_argument("files", nargs="+")
    ap.add_argument("--fragments", type=int, default=128)
    ap.add_argument("--name")
    a = ap.parse_args()
    total_frags = int(np.clip(a.fragments, 2, 128))

    sources = []
    for path in a.files:
        try:
            x, rate = read_wav(path)
        except Exception as e:
            print(f"skipping {path}: {e}", file=sys.stderr)
            continue
        x = resample(x, rate)
        sources.append((os.path.basename(path), x))
    if not sources:
        sys.exit("no readable audio")

    total_len = sum(len(x) for _, x in sources)
    budget = MAX_PACK_S * SR
    frags = []  # (source index, segment)
    for si, (name, x) in enumerate(sources):
        share = max(1, int(round(total_frags * len(x) / total_len)))
        starts = onsets(x, share)
        for k, s in enumerate(starts):
            e = starts[k + 1] if k + 1 < len(starts) else len(x)
            e = min(e, s + int(MAX_FRAG_S * SR))
            if e - s < int(MIN_FRAG_S * SR):
                continue
            frags.append((si, x[s:e].copy()))
    frags = frags[:total_frags]
    while sum(len(seg) for _, seg in frags) > budget:
        frags.pop()  # stay under the SSP's memory budget
    if not frags:
        sys.exit("no fragments found")

    fade = int(FADE_S * SR)
    feats = []
    for _, seg in frags:
        ramp = np.linspace(0, 1, fade)
        seg[:fade] *= ramp
        seg[-fade:] *= ramp[::-1]
        feats.append(features(seg))
    rms, bright, zc, pitch = (np.array(c) for c in zip(*feats))
    lengths = np.array([len(seg) for _, seg in frags], float)
    loud_n = ranks(rms)
    bright_n = ranks(bright)
    noisy_n = ranks(zc)
    len_n = np.clip(lengths / (MAX_FRAG_S * SR), 0, 1)

    # home position: brightness left -> right, noisiness bottom -> top, nudged apart where crowded
    hx = 0.08 + 0.84 * bright_n
    hy = 0.08 + 0.84 * (1.0 - noisy_n)
    rng = np.random.default_rng(1)
    for _ in range(60):
        for i in range(len(hx)):
            d = np.hypot(hx - hx[i], hy - hy[i])
            d[i] = 1
            j = int(np.argmin(d))
            if d[j] < 0.05:
                ang = rng.uniform(0, 2 * np.pi) if d[j] < 1e-6 else np.arctan2(hy[i] - hy[j], hx[i] - hx[j])
                hx[i] = np.clip(hx[i] + 0.01 * np.cos(ang), 0.05, 0.95)
                hy[i] = np.clip(hy[i] + 0.01 * np.sin(ang), 0.05, 0.95)

    audio = np.concatenate([seg for _, seg in frags])
    peak = np.max(np.abs(audio)) + 1e-9
    audio = (audio / peak * 0.9).astype("<f4")

    os.makedirs(a.pack, exist_ok=True)
    with open(os.path.join(a.pack, "audio.wav"), "wb") as f:
        raw = audio.tobytes()
        f.write(b"RIFF" + struct.pack("<I", 36 + len(raw)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<IHHIIHH", 16, 3, 1, SR, SR * 4, 4, 32))
        f.write(b"data" + struct.pack("<I", len(raw)) + raw)
    with open(os.path.join(a.pack, "fragments.txt"), "w") as f:
        f.write("# start length source loud bright noisy len pitch homeX homeY\n")
        pos = 0
        for i, (si, seg) in enumerate(frags):
            f.write(f"{pos} {len(seg)} {si} {loud_n[i]:.4f} {bright_n[i]:.4f} {noisy_n[i]:.4f} {len_n[i]:.4f} "
                    f"{pitch[i]:.4f} {hx[i]:.4f} {hy[i]:.4f}\n")
            pos += len(seg)
    with open(os.path.join(a.pack, "pack.txt"), "w") as f:
        f.write(f"name {a.name or os.path.basename(os.path.normpath(a.pack))}\n")
        for name, _ in sources:
            f.write(f"source {name}\n")
        f.write(f"fragments {len(frags)}\nseconds {len(audio) / SR:.2f}\n")
    print(f"{a.pack}: {len(frags)} fragments, {len(audio) / SR:.1f} s from {len(sources)} source(s)")


if __name__ == "__main__":
    main()
