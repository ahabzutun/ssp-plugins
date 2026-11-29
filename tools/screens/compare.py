#!/usr/bin/env python3
"""compare.py <old-dir> <new-dir>: per screen 'same', or the box (x0 y0 x1 y1) where pixels differ."""
import os, sys
from PIL import Image, ImageChops

a, b = sys.argv[1], sys.argv[2]
names = sorted(set(os.listdir(a)) | set(os.listdir(b)))
same = 0
for n in names:
    if not n.endswith(".png"): continue
    pa, pb = os.path.join(a, n), os.path.join(b, n)
    if not os.path.exists(pa) or not os.path.exists(pb):
        print(f"  MISSING  {n} ({'old' if not os.path.exists(pa) else 'new'})")
        continue
    ia, ib = Image.open(pa).convert("RGB"), Image.open(pb).convert("RGB")  # getbbox on RGBA looks at alpha only
    box = ImageChops.difference(ia, ib).getbbox()
    if box is None:
        same += 1
    else:
        print(f"  DIFFERS  {n}  in x {box[0]}..{box[2]}  y {box[1]}..{box[3]}")
print(f"  {same} of {len([n for n in names if n.endswith('.png')])} identical")
