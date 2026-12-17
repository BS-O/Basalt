#!/usr/bin/env bash
# Trace the READ PIO command (0x20) to see why DRQ never arrives.
set -u
cd "$(dirname "$0")/.."

LOG=/tmp/ata-read-trace.log
rm -f "$LOG"

timeout 25 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -drive file=build/testdisk.img,format=raw,if=ide -boot order=d \
    -display none -serial file:/tmp/ata-ser3.log \
    -d trace:ide_* \
    -D "$LOG" -no-reboot >/dev/null 2>&1 || true

echo "trace lines: $(wc -l < "$LOG")"
LINE=$(grep -n 'cmd 0x20' "$LOG" | head -1 | cut -d: -f1)
if [ -n "${LINE:-}" ]; then
    echo "=== around first READ (cmd 0x20) at line $LINE ==="
    sed -n "$((LINE - 8)),$((LINE + 12))p" "$LOG"
else
    echo "=== NO cmd 0x20 found - the read command never reached the device ==="
    echo "--- last 20 IDE ops before serial stop ---"
    tail -20 "$LOG"
fi
