#!/usr/bin/env python3
"""Fills /tmp/BOOT with the same test card every time: samples, kits, patterns (and later packs,
maps) for the screen renders. The modules' /media/BOOT paths point here in the render builds."""
import math, os, shutil, struct

BOOT = "/tmp/BOOT"


def wav(path, seconds, rate=48000, channels=1, bits=16, is_float=False, seed=1):
    """A short deterministic tone + noise burst, in the given format."""
    n = int(seconds * rate)
    x = seed * 2654435761 % 2**32
    frames = bytearray()
    for i in range(n):
        x = (1103515245 * x + 12345) % 2**31
        v = 0.4 * math.sin(2 * math.pi * (110 + 40 * seed) * i / rate) * math.exp(-3.0 * i / rate)
        v += 0.1 * ((x / 2**31) - 0.5) * math.exp(-20.0 * i / rate)
        for c in range(channels):
            s = v * (1.0 if c == 0 else 0.8)
            if is_float:
                frames += struct.pack("<f", s)
            elif bits == 16:
                frames += struct.pack("<h", int(s * 32767))
            elif bits == 24:
                frames += struct.pack("<i", int(s * 8388607))[:3]
    bps = 4 if is_float else bits // 8
    fmt = struct.pack("<HHIIHH", 3 if is_float else 1, channels, rate, rate * channels * bps, channels * bps,
                      32 if is_float else bits)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + len(frames)) + b"WAVE")
        f.write(b"fmt " + struct.pack("<I", 16) + fmt)
        f.write(b"data" + struct.pack("<I", len(frames)) + frames)


def main():
    shutil.rmtree(BOOT, ignore_errors=True)
    s = f"{BOOT}/samples"
    wav(f"{s}/drums/a-float.wav", 16.0, channels=2, is_float=True, seed=1)
    wav(f"{s}/drums/b-16.wav", 16.0, rate=44100, channels=2, seed=2)
    wav(f"{s}/drums/a much longer file name than fits in the row at all.wav", 11.3, bits=24, seed=3)
    wav(f"{s}/drums/more/d-mono16.wav", 10.0, seed=4)
    wav(f"{s}/pads/pad.wav", 75.0, rate=22050, seed=5)  # over a minute: shown as m:ss
    wav(f"{s}/top.wav", 2.5, seed=6)
    wav(f"{s}/.hidden.wav", 0.1, seed=7)

    roles = ["kick", "rim", "snare", "clap", "perc", "tom", "hat", "open hat"]
    for b, role in enumerate(roles):  # a Surge kit: one file per box
        wav(f"{BOOT}/surge/kits/rust kit/{b + 1}-{role} rust.wav", 0.2 + 0.05 * b, seed=10 + b)
    for b, role in enumerate(roles[:5]):
        wav(f"{BOOT}/surge/kits/glass/{b + 1}-{role} glass.wav", 0.3, seed=20 + b)
    os.makedirs(f"{BOOT}/surge/kits/empty one")
    os.makedirs(f"{BOOT}/surge/patterns")
    for i in range(1, 13):
        with open(f"{BOOT}/surge/patterns/p{i}.kette", "w") as f:
            f.write(f"# pattern {i}\nseed {i}\n")
    with open(f"{BOOT}/surge/patterns/long.kette", "w") as f:  # more lines than the preview shows
        f.write("# a long one\n" + "".join(f"box {k} chance 0.{k}\n" for k in range(1, 17)))

    for k, ms in enumerate([60, 37, 22, 14, 8, 5]):  # Frond kits: micro grains, a Surge import
        wav(f"{BOOT}/frond/kits/micro/{k + 3}-micro top {ms}ms.wav", ms / 1000.0, is_float=True, seed=30 + k)
    for b, role in enumerate(["kick", "snare", "rim", "clap", "perc", "tom", "hat", "open hat"]):
        wav(f"{BOOT}/frond/kits/imported/{b + 1}-{role} rust.wav", 0.25, seed=40 + b)
    # Hypha packs: audio.wav + fragments.txt + pack.txt; one broken, one with a long pack.txt
    for name, lines in [("forest", ["name forest", "sources 3", "fragments 128", "seconds 42.0"]),
                        ("long notes", [f"note{k} line {k}" for k in range(12)])]:
        d = f"{BOOT}/hypha/packs/{name}"
        wav(f"{d}/audio.wav", 1.0, seed=50)
        with open(f"{d}/fragments.txt", "w") as f:
            f.write("0 1000\n")
        with open(f"{d}/pack.txt", "w") as f:
            f.write("\n".join(lines) + "\n")
    os.makedirs(f"{BOOT}/hypha/packs/broken")
    with open(f"{BOOT}/hypha/packs/broken/pack.txt", "w") as f:
        f.write("name broken\n")

    # Spore maps (.utu, sub-folders too); fixed times, the browser shows them
    for rel in ["bell.utu", "voices/choir.utu", "voices/hum.utu"]:
        p = f"{BOOT}/spore/maps/{rel}"
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write('{"partials": []}\n' + " " * (1500 * len(rel)))
        os.utime(p, (1764000000, 1764000000))

    # Trip packs: pack.trip + loops (one over a minute), one with a loop missing
    def trip_pack(name, slots):
        d = f"{BOOT}/trip/packs/{name}"
        os.makedirs(f"{d}/loops", exist_ok=True)
        lines = ["trip-pack 1", "seed 7"]
        for n, (secs, src) in slots.items():
            loop = f"loops/{n:02d}.wav"
            if secs > 0:
                wav(f"{d}/{loop}", secs, rate=8000, channels=2, seed=60 + n)
            lines.append(f'slot {n} loop="{loop}" source="/media/BOOT/samples/{src}.wav" start=0 length={secs} xfade=4')
        with open(f"{d}/pack.trip", "w") as f:
            f.write("\n".join(lines) + "\n")
    trip_pack("walk", {1: (20, "rain on a roof"), 2: (75, "market"), 3: (12, "a very long recording name here"),
                       6: (30, "birds")})
    trip_pack("short", {1: (5, "tap")})
    trip_pack("missing loop", {1: (8, "ok"), 2: (0, "gone")})

    # template sounds: two WAVs and one that isn't
    wav(f"{BOOT}/tmpl/sounds/bell.wav", 1.5, seed=70)
    wav(f"{BOOT}/tmpl/sounds/drums mix.wav", 6.2, seed=71)
    with open(f"{BOOT}/tmpl/sounds/broken.wav", "wb") as f:
        f.write(b"not a wav")
    print(f"test card in {BOOT}")


if __name__ == "__main__":
    main()
