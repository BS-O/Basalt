#!/usr/bin/env python3
"""Emit a Basalt plugin module (.bpl).

Layout of a .bpl blob (BSPL v2, see kernel/plugins/bplugin.h):

    offset 0    struct bspl_header (32 bytes, little-endian)
    offset 32   optional flat payload (position-independent code + data)
    ...         name (NUL-terminated)
    ...         version (NUL-terminated)

Header fields are *module-relative offsets*, not addresses: name/version point
at their byte offsets in the blob, and init points at the entry point (32 when
a payload is supplied, 0 for a header-only blob).

Usage:
    python3 tools/bplugin.py <name> <version> <out.bpl>              # header-only
    python3 tools/bplugin.py <name> <version> <out.bpl> <payload.bin>
"""
import struct
import sys

MAGIC = 0x4253504C  # 'BSPL'
API = 2
HEADER_SIZE = 0x20  # 32

def main():
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__ or "usage: bplugin.py <name> <version> <out> [payload]")

    name, version, out = sys.argv[1], sys.argv[2], sys.argv[3]
    payload = b""
    if len(sys.argv) == 5:
        with open(sys.argv[4], "rb") as f:
            payload = f.read()

    body = bytearray(payload)
    init_off = HEADER_SIZE if payload else 0

    name_off = HEADER_SIZE + len(body)
    body += name.encode("ascii") + b"\x00"
    ver_off = HEADER_SIZE + len(body)
    body += version.encode("ascii") + b"\x00"

    # pad the strings region to a 64-byte boundary for tidiness
    body += b"\x00" * ((-(HEADER_SIZE + len(body))) % 0x40)

    hdr = struct.pack("<IIQQQ", MAGIC, API, init_off, name_off, ver_off)
    with open(out, "wb") as f:
        f.write(hdr + body)

if __name__ == "__main__":
    main()
