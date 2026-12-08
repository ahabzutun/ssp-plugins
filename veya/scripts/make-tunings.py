#!/usr/bin/env python3
# Writes Veya's shipped tunings (tunings/*.scl, Scala format) and tunings/README.txt.
# scripts/deploy.sh copies the folder to /media/BOOT/veya/tunings on the SSP.
#   python3 scripts/make-tunings.py
import os

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "tunings")
os.makedirs(HERE, exist_ok=True)

def write(name, description, pitches, comment=""):
    lines = ["! " + name + ".scl", "!"]
    for c in comment.splitlines():
        lines.append("! " + c)
    if comment:
        lines.append("!")
    lines += [description, " " + str(len(pitches)), "!"]
    lines += [" " + p for p in pitches]
    with open(os.path.join(HERE, name + ".scl"), "w") as f:
        f.write("\n".join(lines) + "\n")

def edo(n, period="2/1", period_cents=1200.0):
    return ["%.5f" % (period_cents * i / n) for i in range(1, n)] + [period]

# equal divisions of the octave (the 12-EDO scales and 5/7/19/24-EDO are built in)
for n, note in [(13, "far from 12: no fifth, no major third"), (15, "three 5-note chains"),
                (17, "sharp fifths, neutral thirds"), (22, "Indian shruti-like, sharp fifths"),
                (31, "meantone-like: very good major thirds"), (41, "near-just 7-limit"),
                (53, "almost exactly Pythagorean and 5-limit just")]:
    write("%02d-edo" % n, "%d equal divisions of the octave" % n, edo(n), note)

# just intonation and history
write("ji-major", "5-limit just major scale", ["9/8", "5/4", "4/3", "3/2", "5/3", "15/8", "2/1"])
write("ji-minor", "5-limit just natural minor", ["9/8", "6/5", "4/3", "3/2", "8/5", "9/5", "2/1"])
write("ji-12", "5-limit just chromatic (12 notes)",
      ["16/15", "9/8", "6/5", "5/4", "4/3", "45/32", "3/2", "8/5", "5/3", "9/5", "15/8", "2/1"])
write("pythagorean-12", "Pythagorean chromatic: pure fifths",
      ["256/243", "9/8", "32/27", "81/64", "4/3", "729/512", "3/2", "128/81", "27/16", "16/9", "243/128", "2/1"])
write("meantone-quarter-comma", "1/4-comma meantone, Eb to G#: pure major thirds",
      ["76.04900", "193.15686", "310.26471", "386.31371", "503.42157", "579.47057", "696.57843",
       "772.62743", "889.73529", "1006.84314", "1082.89214", "2/1"])
write("harmonics-8-16", "harmonics 8 to 16 (an otonal scale)",
      ["9/8", "10/8", "11/8", "12/8", "13/8", "14/8", "15/8", "2/1"])
write("subharmonics-16-8", "subharmonics 16 to 8 (an utonal scale)",
      ["16/15", "16/14", "16/13", "16/12", "16/11", "16/10", "16/9", "2/1"])
write("septimal-pentatonic", "7-limit pentatonic: 1 7/6 4/3 3/2 7/4",
      ["7/6", "4/3", "3/2", "7/4", "2/1"])
write("partch-43", "Harry Partch's 43-tone scale (11-limit just)",
      ["81/80", "33/32", "21/20", "16/15", "12/11", "11/10", "10/9", "9/8", "8/7", "7/6", "32/27",
       "6/5", "11/9", "5/4", "14/11", "9/7", "21/16", "4/3", "27/20", "11/8", "7/5", "10/7", "16/11",
       "40/27", "3/2", "32/21", "14/9", "11/7", "8/5", "18/11", "5/3", "27/16", "12/7", "7/4", "16/9",
       "9/5", "20/11", "11/6", "15/8", "40/21", "64/33", "160/81", "2/1"])

# maqam with quarter tones (one common reading; 50 cents = a quarter tone)
write("maqam-rast", "maqam rast (quarter-tone 3rd and 7th)",
      ["200.0", "350.0", "500.0", "700.0", "900.0", "1050.0", "2/1"])
write("maqam-bayati", "maqam bayati (quarter-tone 2nd)",
      ["150.0", "300.0", "500.0", "700.0", "800.0", "1000.0", "2/1"])

# beyond the octave
write("bohlen-pierce", "Bohlen-Pierce, just: repeats every 3/1 (a tritave)",
      ["27/25", "25/21", "9/7", "7/5", "75/49", "5/3", "9/5", "49/25", "15/7", "7/3", "63/25", "25/9", "3/1"])
write("carlos-alpha", "Wendy Carlos alpha: steps of 78 cents, no octave", ["78.0"])
write("carlos-beta", "Wendy Carlos beta: steps of 63.8 cents, no octave", ["63.8"])
write("carlos-gamma", "Wendy Carlos gamma: steps of 35.1 cents, no octave", ["35.1"])
write("stretched-octave", "12 equal steps over a stretched octave of 1210 cents", edo(12, "1210.0", 1210.0))

readme = """Veya tunings
============

Scala .scl files: put your own here too, then pick them in Veya's TUNINGS screen (right shift).
Veya pulls partials toward the nearest degree, in every period (octave, tritave, ...).

Where a tuning sits: Veya puts degree 0 on the Root knob (in the C4 octave) - unless a .kbm file of
the same name lies next to the .scl (e.g. my-scale.scl + my-scale.kbm). Then the .kbm's reference
note and frequency say where it sits, and degrees its mapping leaves out ('x') are not used.

Format: https://www.huygens-fokker.org/scala/scl_format.html
A big library of .scl files: https://www.huygens-fokker.org/docs/scales.zip
scripts/deploy.sh replaces the files of these names; files of other names are left alone.
"""
with open(os.path.join(HERE, "README.txt"), "w") as f:
    f.write(readme)
print("wrote", len([n for n in os.listdir(HERE) if n.endswith(".scl")]), "tunings to", os.path.normpath(HERE))
