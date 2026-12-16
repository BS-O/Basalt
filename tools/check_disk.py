#!/usr/bin/env python3
"""Sanity-check a disk image that is supposed to boot via Limine BIOS."""
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "build/basalt-disk.img"
data = open(path, "rb").read()
total = len(data)

print("image: %s (%d bytes, %d sectors)" % (path, total, total // 512))

# ---- MBR ----
sig = struct.unpack_from("<H", data, 510)[0]
print("MBR signature: 0x%04x %s" % (sig, "OK" if sig == 0xAA55 else "BAD"))
print("MBR jump: %02x %02x %02x" % (data[0], data[1], data[2]))

part_lba = part_len = 0
for i in range(4):
    e = 0x1BE + i * 16
    if data[e + 4] == 0:
        continue
    part_lba, part_len = struct.unpack_from("<II", data, e + 8)
    print("partition %d: type=0x%02x start=%d len=%d (%d MiB)"
          % (i, data[e + 4], part_lba, part_len, part_len * 512 // 1024 // 1024))
    break

# ---- stage 2 presence (LBA 8..63) ----
s2 = data[8 * 512:64 * 512]
nz = sum(1 for b in s2 if b)
print("stage2 region LBA 8..63: %d/%d nonzero %s"
      % (nz, len(s2), "OK" if nz > 1000 else "MISSING"))

# ---- FAT volume ----
if part_lba:
    off = part_lba * 512
    bps = struct.unpack_from("<H", data, off + 11)[0]
    spc = data[off + 13]
    rsvd = struct.unpack_from("<H", data, off + 14)[0]
    nfats = data[off + 16]
    root = struct.unpack_from("<H", data, off + 17)[0]
    spf = struct.unpack_from("<H", data, off + 22)[0]
    hidden = struct.unpack_from("<I", data, off + 28)[0]
    print("FAT: bytes/sector=%d spc=%d rsvd=%d nfats=%d root=%d spf=%d hidden=%d"
          % (bps, spc, rsvd, nfats, root, spf, hidden))
    print("     hidden matches partition start: %s"
          % ("OK" if hidden == part_lba else "MISMATCH (stage2 will read wrong area)"))

    # root directory listing
    fat_start = part_lba + rsvd
    root_start = fat_start + nfats * spf
    root_bytes = data[root_start * 512:(root_start + (root * 32 + 511) // 512) * 512]
    print("root directory entries:")
    for i in range(root):
        e = root_bytes[i * 32:(i + 1) * 32]
        if len(e) < 32 or e[0] == 0:
            break
        if e[0] == 0xE5:
            continue
        if e[11] == 0x0F:
            print("   [LFN] %r" % e[1:27])
            continue
        name = e[0:8].decode("ascii", "replace").rstrip()
        ext = e[8:11].decode("ascii", "replace").rstrip()
        size = struct.unpack_from("<I", e, 28)[0]
        print("   %s.%s  %d bytes" % (name, ext, size))
