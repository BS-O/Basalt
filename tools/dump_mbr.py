#!/usr/bin/env python3
"""Dump the MBR partition table of an image and sanity-check the FAT16 volume."""
import struct
import sys

path = sys.argv[1] if len(sys.argv) > 1 else "build/fat16-ref.img"
with open(path, "rb") as f:
    mbr = f.read(512)

print(f"image: {path}")
print(f"MBR signature: {mbr[510]:02x} {mbr[511]:02x}")
print(f"MBR jump bytes: {mbr[0]:02x} {mbr[1]:02x} {mbr[2]:02x}")

found = 0
for i in range(4):
    e = 0x1BE + i * 16
    boot = mbr[e]
    ptype = mbr[e + 4]
    lba, cnt = struct.unpack("<II", mbr[e + 8:e + 16])
    if ptype == 0:
        continue
    found += 1
    print(f"  part{i}: boot=0x{boot:02x} type=0x{ptype:02x} lba={lba} count={cnt} "
          f"({cnt*512//1024//1024} MiB)")

if not found:
    print("  (no partitions - this is a superfloppy image)")

# If there is a partition, inspect the BPB at its start
if found:
    e = 0x1BE
    lba = struct.unpack("<I", mbr[e + 8:e + 12])[0]
    with open(path, "rb") as f:
        f.seek(lba * 512)
        bpb = f.read(64)
    bps = struct.unpack("<H", bpb[11:13])[0]
    spc = bpb[13]
    rsvd = struct.unpack("<H", bpb[14:16])[0]
    nfats = bpb[16]
    root = struct.unpack("<H", bpb[17:19])[0]
    spf = struct.unpack("<H", bpb[22:24])[0]
    print(f"  BPB @LBA{lba}: bytes/sector={bps} spc={spc} reserved={rsvd} "
          f"nfats={nfats} root_entries={root} sectors_per_fat={spf}")
    print(f"  volume label bytes: {bpb[43:54]!r}")
