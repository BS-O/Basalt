#!/usr/bin/env bash
# Build a bootable FAT16 disk for Limine's BIOS path - final recipe.
#
# Layout (all offsets are LBA):
#   0        : MBR (stage 1), partition table with one active FAT16 partition
#   8..63    : stage 2, written by `limine bios-install`
#   2048     : FAT16 volume boot sector (BPB)
#   2048+128 : FAT1, FAT2, root directory, data
#
# Requirements discovered the hard way
# ------------------------------------
# 1. The partition must start at >= 63 (Limine refuses lower) and stage 2 must
#    not overlap the partition, so the volume sits at the conventional 2048.
# 2. The BPB's "hidden sectors" field must equal the partition start. mkfs.fat
#    leaves it 0 when used with --offset, and stage 2 then computes cluster
#    addresses relative to the wrong origin and never reads the volume.
# 3. Limine's stage 3 searches for the *long* name "limine-bios.sys" (it tries
#    /limine-bios.sys, /boot/limine-bios.sys, /limine/limine-bios.sys,
#    /boot/limine/limine-bios.sys). A bare 8.3 LIMINE.SYS is not matched.
# 4. limine.conf must use the post-9.x syntax: a menu entry is introduced by
#    "/name" and its keys are PROTOCOL and PATH. The old ":name" + KERNEL_PATH
#    form parses as "no valid entries".
#
# Everything is written with mtools so the FAT bookkeeping is correct.
set -euo pipefail
cd "$(dirname "$0")/.."

# The `limine` host tool is gitignored (it is a build product), so a fresh
# checkout - CI, another machine - does not have it. Build it from the vendored
# source instead of failing: its own Makefile only needs a C compiler.
if [ ! -x third_party/limine/limine ]; then
    echo "building the limine host tool"
    if ! make -C third_party/limine >/dev/null 2>&1; then
        echo "ERROR: could not build third_party/limine/limine" >&2
        echo "       (needs a C compiler; see third_party/limine/Makefile)" >&2
        exit 1
    fi
fi

IMG="${1:-build/basalt-disk.img}"
SIZE_MB="${SIZE_MB:-64}"
PART_LBA="${PART_LBA:-2048}"
RESERVED=128

rm -f "$IMG"
dd if=/dev/zero of="$IMG" bs=1M count="$SIZE_MB" status=none

# ---- 1. MBR with one active FAT16 partition ----
python3 - "$IMG" "$PART_LBA" "$SIZE_MB" <<'PY'
import struct, sys

path, part_lba, size_mb = sys.argv[1], int(sys.argv[2]), int(sys.argv[3])
total = size_mb * 1024 * 1024 // 512
length = total - part_lba

with open(path, "r+b") as f:
    mbr = bytearray(512)
    e = 0x1BE
    mbr[e] = 0x80                                       # active
    mbr[e + 1] = mbr[e + 2] = mbr[e + 3] = 0xFF         # CHS start: use LBA
    mbr[e + 4] = 0x06                                   # FAT16
    mbr[e + 5] = mbr[e + 6] = mbr[e + 7] = 0xFF         # CHS end: use LBA
    struct.pack_into("<I", mbr, e + 8, part_lba)
    struct.pack_into("<I", mbr, e + 12, length)
    mbr[510] = 0x55
    mbr[511] = 0xAA
    f.seek(0)
    f.write(mbr)
print(f"MBR: FAT16 partition at LBA {part_lba}, {length} sectors")
PY

# ---- 2. format, then fix the hidden-sectors field ----
mkfs.fat -F 16 -n BASALT -R "$RESERVED" --offset "$PART_LBA" "$IMG" >/dev/null 2>&1
python3 - "$IMG" "$PART_LBA" <<'PY'
import struct, sys

path, part_lba = sys.argv[1], int(sys.argv[2])
off = part_lba * 512 + 28          # BPB 0x1C = hidden sectors
with open(path, "r+b") as f:
    f.seek(off)
    old = struct.unpack("<I", f.read(4))[0]
    f.seek(off)
    f.write(struct.pack("<I", part_lba))
print(f"BPB hidden sectors: {old} -> {part_lba}")
PY

# ---- 3. populate ----
OFFSET_BYTES=$((PART_LBA * 512))
mk() { MTOOLS_SKIP_CHECK=1 "$@"; }

# Everything goes in the root: mcopy into a subdirectory proved unreliable
# here, and Limine searches both the root and /boot anyway.
mk mcopy -i "$IMG@@$OFFSET_BYTES" third_party/limine/limine-bios.sys ::/limine-bios.sys
# Only the boot region of this image is used (the installer embeds LBA 0..63),
# so the kernel placed here is irrelevant. A placeholder keeps the build from
# depending on build/basalt.elf, which would be circular.
if [ -f build/basalt.elf ]; then
    KERNEL_SRC=build/basalt.elf
else
    KERNEL_SRC=$(mktemp)
    printf "\\177ELF placeholder" > "$KERNEL_SRC"
fi
mk mcopy -i "$IMG@@$OFFSET_BYTES" "$KERNEL_SRC" ::/BASALT.ELF
[ "$KERNEL_SRC" = build/basalt.elf ] || rm -f "$KERNEL_SRC"

# Post-9.x syntax: "/name" opens an entry, keys are PROTOCOL and PATH.
# Copy the syntax that the working ISO uses: lowercase keys followed by a
# colon, not KEY=VALUE. `limine.conf b` would otherwise parse as an entry with
# no recognised keys, which shows up as "config file contains no valid entries".
cat > /tmp/basalt-limine.conf <<'EOF'
timeout: 3

/BasaltCore (M5.3)
    protocol: limine
    path: boot():/BASALT.ELF
    resolution: 1024x768x32
EOF
mk mcopy -i "$IMG@@$OFFSET_BYTES" /tmp/basalt-limine.conf ::/limine.conf

echo "volume contents:"
mk mdir -i "$IMG@@$OFFSET_BYTES" ::/ | head -8

# ---- 4. install the BIOS stages last (stage 1 + stage 2 at LBA 8) ----
./third_party/limine/limine bios-install "$IMG" 2>&1 |
    grep -E 'Stage|success|failed|error' | head -3

echo "image: $IMG ($(stat -c %s "$IMG") bytes)"
