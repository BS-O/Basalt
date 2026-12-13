#!/usr/bin/env bash
# Standalone diagnostic: run the M5.1 screenshot assertions verbosely.
set -u
cd /mnt/d/Basalt
ls -l build/m51-tui.ppm || { echo "no ppm"; exit 1; }
python3 - build/m51-tui.ppm <<'PY'
import sys
path = sys.argv[1]
data = open(path, "rb").read()
i = 2; vals = []
while len(vals) < 3:
    while data[i:i+1].isspace(): i += 1
    if data[i:i+1] == b"#":
        while data[i:i+1] != b"\n": i += 1
        continue
    s = i
    while not data[i:i+1].isspace(): i += 1
    vals.append(int(data[s:i]))
i += 1
w, h, _ = vals
pix = data[i:i+w*h*3]
def px(x, y):
    o = (y*w + x)*3
    return pix[o], pix[o+1], pix[o+2]
print("size", w, "x", h)

# scan a vertical strip for the top 6 rows: is there a band?
for y in range(0, 6):
    bright = sum(1 for x in range(0, w, 8) if sum(px(x, y)) > 60)
    print(f"row {y}: bright={bright} / {w//8}")

# panel glyphs
glyph = sum(1 for y in range(20, 200, 2) for x in range(20, 400, 2) if sum(px(x, y)) > 200)
print("panel glyph px:", glyph)

# hint row
for probe in (h-24, h-20, h-16, h-12):
    c = sum(1 for x in range(0, w, 4) if sum(px(x, probe)) > 120)
    print(f"hint row {probe}: {c}")
PY
