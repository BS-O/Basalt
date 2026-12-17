#!/usr/bin/env bash
# Trace the disk accesses a real BIOS makes while booting the FAT16 image.
# qemu logs every IDE command; comparing the LBAs read tells us whether stage 1
# found stage 2 and whether it ever reached the FAT.
set -uo pipefail
cd "$(dirname "$0")/.."

IMG="${1:-build/fat16-ref.img}"
OUT=build/io-trace.log
rm -f "$OUT"

timeout 12 qemu-system-x86_64 -M pc -m 256M \
    -drive file="$IMG",format=raw,if=ide -boot order=c \
    -display none -serial file:/dev/null \
    -d trace:ide_* \
    -D "$OUT" -no-reboot >/dev/null 2>&1 || true

echo "trace lines: $(wc -l < "$OUT" 2>/dev/null || echo 0)"
echo "--- READ commands and sectors (first 40) ---"
grep -E "cmd 0x20|ide_sector_read" "$OUT" 2>/dev/null | head -40
