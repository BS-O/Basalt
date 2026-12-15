#!/usr/bin/env bash
# Convert one PPM to PNG. Usage: ppm2png.sh <in.ppm> <out.png>
set -uo pipefail
IN="${1:?input ppm}"
OUT="${2:?output png}"
python3 - "$IN" "$OUT" <<'PY'
import struct, sys, zlib
src, dst = sys.argv[1], sys.argv[2]
data = open(src, "rb").read()
i = 2; vals = []
while len(vals) < 3:
    while data[i:i+1].isspace(): i += 1
    s = i
    while not data[i:i+1].isspace(): i += 1
    vals.append(int(data[s:i]))
i += 1
w, h, _ = vals
pix = data[i:i+w*h*3]
png = bytearray(b"\x89PNG\r\n\x1a\n")
def ch(t, p):
    c = struct.pack(">I", len(p)) + t + p
    return c + struct.pack(">I", zlib.crc32(t + p) & 0xffffffff)
png += ch(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
raw = bytearray()
for y in range(h):
    raw += b"\x00" + pix[y*w*3:(y+1)*w*3]
png += ch(b"IDAT", zlib.compress(bytes(raw), 9))
png += ch(b"IEND", b"")
open(dst, "wb").write(png)
print(dst, w, "x", h)
PY
