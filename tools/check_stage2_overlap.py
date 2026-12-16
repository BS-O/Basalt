#!/usr/bin/env python3
"""Check whether Limine's stage 2 (written at byte 0x1000 / LBA 8) lands inside
the FAT tables, the root directory, or the data area of a given image.

If stage 2 overlaps the FAT, installing the bootloader destroys the filesystem,
which would explain a "Stage 3 file not found" panic.
"""
import struct
import sys


def bpb_at(f, off):
    """Read the BPB fields found at absolute byte offset `off`."""
    f.seek(off)
    data = f.read(64)
    bps = struct.unpack_from("<H", data, 11)[0]
    spc = data[13]
    rsvd = struct.unpack_from("<H", data, 14)[0]
    nfats = data[16]
    root = struct.unpack_from("<H", data, 17)[0]
    spf = struct.unpack_from("<H", data, 22)[0]
    return bps, spc, rsvd, nfats, root, spf


def report(path):
    with open(path, "rb") as f:
        head = f.read(512)

        print("")
        print("=== %s ===" % path)
        part_lba = 0
        for i in range(4):
            e = 0x1BE + i * 16
            if head[e + 4] != 0:
                part_lba = struct.unpack_from("<I", head, e + 8)[0]
                print("  partition %d: type=0x%02x start_lba=%d"
                      % (i, head[e + 4], part_lba))
                break

        try:
            bps, spc, rsvd, nfats, root, spf = bpb_at(f, part_lba * 512)
        except struct.error:
            print("  could not read a BPB")
            return

        print("  filesystem starts at LBA %d" % part_lba)
        print("  bytes/sector=%d sectors/cluster=%d reserved=%d"
              % (bps, spc, rsvd))
        print("  fats=%d sectors/fat=%d root_entries=%d" % (nfats, spf, root))
        if spc == 0 or spf == 0:
            print("  BPB looks invalid")
            return

        fat_start = part_lba + rsvd
        fat_end = fat_start + nfats * spf
        root_start = fat_end
        root_secs = (root * 32 + bps - 1) // bps
        data_start = root_start + root_secs

        print("  FAT  : LBA %d .. %d" % (fat_start, fat_end - 1))
        print("  ROOT : LBA %d .. %d" % (root_start, data_start - 1))
        print("  DATA : LBA %d .." % data_start)

        s2_start = 8
        s2_end = s2_start + 8
        print("  stage2 written at LBA %d..%d (byte 0x1000)"
              % (s2_start, s2_end - 1))

        if s2_end <= fat_start:
            print("  -> stage2 sits before the FAT: SAFE")
        elif s2_start < fat_end and s2_end > fat_start:
            print("  -> ** stage2 OVERLAPS THE FAT: filesystem destroyed **")
        elif s2_start < data_start and s2_end > root_start:
            print("  -> stage2 overlaps the ROOT DIRECTORY: fatal")
        else:
            print("  -> stage2 overlaps file data (may corrupt files)")


for p in sys.argv[1:]:
    report(p)
