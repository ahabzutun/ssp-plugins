#!/usr/bin/env python3
"""Converts CRD Machine presets into Surge patterns (.kette).

  scripts/crd-presets.py <CRD Machine plugin or a presets .json> [out-folder=presets/crd]

Reads the factory presets built into your copy of the plugin (the VST3 / AU binary, or the
.vst3 / .component folder), or an exported user_presets.json / crd-machine-presets.json.
The patterns are for your own use: they are not part of the Surge repository (presets/crd is
git-ignored). Copy them to /media/BOOT/surge/patterns on the SSP card.

What changes on the way:
  - CRD boxes go to Surge's 8 boxes by sound, as the kit maker lays out a kit:
    1 kick, 2 rim/click, 3 snare, 4 clap/ghost, 5 perc, 6 tom/low, 7 hat, 8 open hat/cymbal.
    A preset with more than 8 boxes loses its quietest, least wired ones.
  - CRD's built-in sounds become whatever your Surge kit has in those boxes.
  - The start box gets the first pulse and is lit again when the chain dies (restart);
    a kick set to "on beat" / "thirds" plays that by itself and its incoming wires are dropped.
  - Pause rates, gaps, lengths and kinds, the hit on return, damage, swing, flood and tempo are kept.
"""
import json
import os
import re
import sys

ROLE_SLOTS = {  # preferred boxes (1-based) per CRD sound
    "kick": [1, 6], "snare": [3, 4, 2], "hat": [7, 8], "crash": [8, 7], "click": [2, 5],
    "knock": [5, 6, 2], "shard": [5, 4, 2], "blip": [5, 2, 6], "zap": [5, 4, 6], "sub": [6, 1],
    "rev": [8, 5],
}
GESTURES = {"roll": "roll", "flam": "flam", "burst": "burst", "accel": "accel", "rit": "rit",
            "stut": "stutter", "tri": "triplet"}
PAUSE_KINDS = ["cut", "hold", "throw", "stop", "rush", "half"]


def load_presets(path):
    if os.path.isdir(path):  # a plugin bundle: find its binary
        for root, _, files in os.walk(path):
            if os.path.basename(root) == "MacOS" and files:
                path = os.path.join(root, files[0])
                break
    data = open(path, "rb").read()
    if path.endswith(".json"):
        doc = json.loads(data.decode("utf-8"))
        return doc["presets"] if isinstance(doc, dict) else doc
    marker = data.find(b'"format": "crd-machine-presets"')
    if marker < 0:
        sys.exit(f"no CRD Machine presets found in {path}")
    start = data.rfind(b"{", 0, marker)
    text = data[start:start + 2_000_000].decode("utf-8", "replace")
    doc, _ = json.JSONDecoder().raw_decode(text)
    return doc["presets"]


def num(x, fmt="{:.3g}"):
    return fmt.format(x)


def convert(p):
    nodes = {n["id"]: n for n in p.get("nodes", [])}
    links = [l for l in p.get("links", []) if l.get("from") in nodes and l.get("to") in nodes]
    degree = {i: 0 for i in nodes}
    for l in links:
        degree[l["from"]] += 1
        degree[l["to"]] += 1
    # most important first: the start box, then loud and well-wired ones
    order = sorted(nodes, key=lambda i: (not nodes[i].get("seed"), -nodes[i].get("level", 1) - 0.1 * degree[i]))
    keep = order[:8]
    dropped = [nodes[i].get("label") or nodes[i].get("v") for i in order[8:]]

    slot = {}
    free = set(range(1, 9))
    for i in keep:
        for s in ROLE_SLOTS.get(nodes[i].get("v", ""), []):
            if s in free:
                slot[i] = s
                free.discard(s)
                break
    for i in keep:
        if i not in slot:
            slot[i] = min(free)
            free.discard(slot[i])

    kick_mode = p.get("kick", "chain")
    locked_kicks = set()
    if kick_mode in ("beat", "thirds"):
        locked_kicks = {i for i in keep if nodes[i].get("v") == "kick"}

    out = [f"# {p.get('name', 'crd')}: converted from CRD Machine"]
    for i in sorted(keep, key=lambda i: slot[i]):
        n = nodes[i]
        out.append(f"# box {slot[i]}: {n.get('label') or n.get('v')} ({n.get('v')})")
    if dropped:
        out.append("# left out (more than 8 boxes): " + ", ".join(dropped))

    seed = int(p.get("seed", 1)) % 9999 + 1
    loop_bars = int(p.get("loopBars", 2)) if p.get("loop") else 0
    lock = min([0, 1, 2, 4, 8], key=lambda v: abs(v - loop_bars)) if loop_bars else 0
    out += [f"seed {seed}", f"lock {lock}", f"density {num(min(2.0, float(p.get('chaos', 1))))}", "chaos 0"]
    if p.get("bpm"):
        out.append(f"bpm {num(float(p['bpm']))}")
    if p.get("swing"):
        out.append(f"swing {num(min(0.5, float(p['swing'])))}")
    if p.get("damage"):
        out.append(f"damage {num(float(p['damage']))}")
    if p.get("flood"):
        out.append(f"flood {int(p['flood'])}")

    start = next((i for i in keep if nodes[i].get("seed")), keep[0] if keep else None)
    rests = [int(r) for r in p.get("rest", [1])] or [1]
    if start is not None:
        out.append(f"restart {rests[0] if len(set(rests)) == 1 else 'rnd'} {slot[start]}")

    rate, pauses = float(p.get("holeRate", 0)), float(p.get("pauses", 0))
    if rate > 0 and pauses > 0:
        out.append(f"pauses {num(min(1.0, rate * pauses * 20))}")
        out.append(f"pause-gap {int(p.get('holeGap', 8))}")
        lens = p.get("holeLens") or [8]
        out.append(f"pause-max {min(16, max(int(x) for x in lens))}")
        mix = p.get("holeMix") or {}
        out.append("pause-mix " + " ".join(num(float(mix.get(k, 0))) for k in PAUSE_KINDS))
    slam = p.get("slam") or []
    if p.get("slamChance") and slam:
        boxes = sorted({slot[i] for v in slam for i in keep if nodes[i].get("v") == v
                        and i == next(j for j in keep if nodes[j].get("v") == v)})
        if boxes:
            out.append(f"return {num(float(p['slamChance']))} " + " ".join(map(str, boxes)))

    for i in sorted(keep, key=lambda i: slot[i]):
        n = nodes[i]
        parts = []
        if n.get("mode") == "pick":
            parts.append("mode pick")
        if i in locked_kicks:
            parts.append("start " + ("beats" if kick_mode == "beat" else "thirds"))
        else:
            parts.append("start off")  # CRD boxes have no steps of their own: only wires and restarts
        g = n.get("rollGesture") or n.get("g") or ""
        if g in GESTURES:
            chance = float(n.get("rollChance", 0.35 if n.get("g") else 0))
            if chance > 0:
                parts.append(f"roll {num(min(1.0, chance))} {GESTURES[g]}")
        if n.get("tune"):
            parts.append(f"tune {num(max(-24, min(24, float(n['tune']))))}")
        if float(n.get("decay", 1)) < 1:
            parts.append(f"decay {num(max(0.05, float(n['decay'])))}")
        if float(n.get("level", 1)) != 1:
            parts.append(f"level {num(max(0.0, min(1.0, float(n['level']))))}")
        if parts:
            out.append(f"box {slot[i]} " + " ".join(parts))

    for l in links:
        a, b = l["from"], l["to"]
        if a not in slot or b not in slot or b in locked_kicks:
            continue
        delay = max(0, min(16, int(l.get("steps", 1))))
        out.append(f"wire {slot[a]} {slot[b]} {num(float(l.get('chance', 0)) * 100, '{:.0f}')} {delay} 100")
    return "\n".join(out) + "\n"


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    here = os.path.dirname(os.path.abspath(__file__))
    dest = sys.argv[2] if len(sys.argv) > 2 else os.path.join(here, "..", "presets", "crd")
    os.makedirs(dest, exist_ok=True)
    presets = load_presets(sys.argv[1])
    for p in presets:
        name = re.sub(r"[^A-Za-z0-9 _.()-]", "", p.get("name", "preset")).strip() or "preset"
        path = os.path.join(dest, f"crd {name}.kette")
        with open(path, "w") as f:
            f.write(convert(p))
        print(path)


if __name__ == "__main__":
    main()
