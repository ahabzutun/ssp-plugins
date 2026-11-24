#!/usr/bin/env python3
"""Draws a preview of Frond's main screen (1600 x 480) from a hit log, to judge the layout on the
desktop. Same geometry and colours as MainView in ssp/Source/PluginEditor.cpp (keep in step).

    FROND_HITS=hits.csv build-desktop/frond-render 8 /tmp/x.wav dense
    tools/preview.py hits.csv out.png [playhead-in-steps] [bpm]
"""
import csv, math, sys
from PIL import Image, ImageDraw, ImageFont

FX, FY, FW, FH = 14, 40, 1500, 334
BAR_X, BAR_W, BASE_Y, ROW_H, TOP_Y = FX, 1060, 300, 40, FY + 6
ROOM_CX, ROOM_CY, ROOM_HALF = 1440.0, 296.0, 66.0
GREEN, ACCENT, TEXT, DIM = (0x9f, 0xd3, 0x6a), (0xff, 0x9a, 0x1f), (0xfa, 0xfb, 0xfb), (0x60, 0x65, 0x6a)
COL = {4: (0xff, 0x4f, 0x4f), 1: ACCENT, 2: (0xb0, 0x7c, 0xff), 8: (0x5f, 0xb4, 0xff)}


def fx_colour(fx):
    for bit in (4, 1, 2, 8):
        if fx & bit:
            return COL[bit]
    return GREEN


def mix(c, a):  # colour at alpha a over black
    return tuple(int(v * a) for v in c)


def level_y(l):
    return BASE_Y - 8 - l * ROW_H


def main():
    hits = [{k: float(v) for k, v in r.items()} for r in csv.DictReader(open(sys.argv[1]))]
    out = sys.argv[2]
    now = float(sys.argv[3]) if len(sys.argv) > 3 else 58.5
    bpm = float(sys.argv[4]) if len(sys.argv) > 4 else 120.0
    img = Image.new("RGB", (1600, 480), (0, 0, 0))
    d = ImageDraw.Draw(img)
    try:
        font = lambda s: ImageFont.truetype("/System/Library/Fonts/Menlo.ttc", s)
        font(10)
    except OSError:
        font = lambda s: ImageFont.load_default()

    x_of = lambda p: BAR_X + (p % 16.0) / 16.0 * BAR_W
    for k in range(17):
        x = BAR_X + k * BAR_W / 16
        d.line([(x, TOP_Y), (x, BASE_Y + 30)], fill=mix(DIM, 0.7 if k % 4 == 0 else 0.25))
    for l in range(1, 7):
        d.line([(BAR_X, level_y(l)), (BAR_X + BAR_W, level_y(l))], fill=mix(DIM, 0.12))
    d.line([(BAR_X, BASE_Y), (BAR_X + BAR_W, BASE_Y)], fill=mix(DIM, 0.6))

    visible = sum(1 for h in hits if h["kind"] == 2 and -0.5 <= now - h["pos"] <= 16)
    line_alpha = 0.45 * min(1.0, 120.0 / max(visible, 1))
    shown = [h for h in hits if h["pos"] <= now + 0.5][-320:]  # the newest 320, as MainView
    for h in shown:
        age = now - h["pos"]
        if age < -0.5 or age > 16:
            continue
        a = min(1.0, max(0.12, 1 - max(0.0, age) / 16))
        x = x_of(h["pos"])
        if h["kind"] < 2:
            kick = h["kind"] == 0
            w = (4 + 8 * h["velocity"]) / 2
            y0 = BASE_Y + (3 if kick else 17)
            d.rectangle([x - w, y0, x + w, y0 + 11], fill=mix(TEXT if kick else GREEN, a))
            continue
        lvl = int(h["level"])
        c = fx_colour(int(h["fx"]))
        xp, xn = x_of(h["parentPos"]), x_of(h["nodePos"])
        if age < 8 and xn >= xp - 1 and h["nodePos"] - h["parentPos"] < 16:
            d.line([(xp, level_y(lvl - 1)), (xn, level_y(lvl))], fill=mix(c, a * line_alpha), width=2)
        r = 2.5 + 5 * h["velocity"] * (1.6 if age < 0.25 else 1.0)
        y = level_y(lvl)
        d.ellipse([x - r, y - r, x + r, y + r], fill=mix(c, a))
        if int(h["fx"]) & 16:
            d.ellipse([x - r - 3, y - r - 3, x + r + 3, y + r + 3], outline=mix(TEXT, a * 0.8))
    px = x_of(now)
    d.line([(px, TOP_Y), (px, BASE_Y + 30)], fill=ACCENT, width=2)

    # status (static example values)
    x = BAR_X + BAR_W + 30
    d.text((x, FY + 8), "RUN", fill=GREEN, font=font(46))
    bar, step = int(now // 16) + 1, int(now % 16) + 1
    d.text((x + 230, FY + 8), f"{bar}.{step:02d}", fill=TEXT, font=font(46))
    d.text((x, FY + 70), "1/16", fill=TEXT, font=font(26))
    d.text((x + 140, FY + 70), "GATE", fill=DIM, font=font(26))
    d.text((x + 240, FY + 70), "BURSTS", fill=GREEN, font=font(26))
    d.text((x, FY + 108), "lock off   seed 1   undo 0", fill=mix(TEXT, 0.55), font=font(19))
    d.text((x, FY + 136), f"MIDI {bpm:.1f} LOCK    voices 16", fill=mix(TEXT, 0.55), font=font(19))
    d.text((x, FY + 164), "kit frond-printed", fill=GREEN, font=font(19))

    # room: hits of the last 1.2 s
    cx, cy, half = ROOM_CX, ROOM_CY, ROOM_HALF
    d.rectangle([cx - half, cy - half, cx + half, cy + half], outline=DIM, width=2)
    window = 1.2 * bpm / 60 * 4  # steps in 1.2 s
    for h in hits:
        age = now - h["pos"]
        if h["kind"] < 2 or age < 0 or age > window:
            continue
        ang, al = 2 * math.pi * h["angle"], 1 - age / window
        hx, hy = cx + math.sin(ang) * h["dist"] * half, cy - math.cos(ang) * h["dist"] * half
        r = 2 + 4 * h["velocity"]
        d.ellipse([hx - r, hy - r, hx + r, hy + r], fill=mix(fx_colour(int(h["fx"])), al))
    rot = 2 * math.pi * (now / 64.0)
    d.line([(cx, cy), (cx + math.sin(rot) * half * 0.85, cy - math.cos(rot) * half * 0.85)], fill=GREEN, width=2)

    # page name and the SSP's parameter row (grey placeholder)
    d.text((FX, FY + FH - 28), "BURST  4/12", fill=TEXT, font=font(22))
    d.rectangle([0, 379, 1529, 479], outline=mix(DIM, 0.5))
    d.text((20, 400), "(parameter row: drawn by the SSP framework)", fill=DIM, font=font(18))
    img.save(out)
    print("wrote", out)


main()
