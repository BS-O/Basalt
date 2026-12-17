#!/usr/bin/env bash
# M5.2 ATA deep diagnostic: capture QEMU's IDE trace to see what the device
# actually does during IDENTIFY.
set -u
cd "$(dirname "$0")/.."

LOG=/tmp/ata-trace.log
rm -f "$LOG"

# -d trace:ide_* logs every register access and command
timeout 25 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -drive file=build/testdisk.img,format=raw,if=ide -boot order=d \
    -display none -serial file:/tmp/ata-ser.log \
    -d trace:ide_* -D "$LOG" -no-reboot >/dev/null 2>&1 || true

echo "=== trace lines: $(wc -l < "$LOG") ==="
echo "=== IDENTIFY-related events (first 40) ==="
grep -iE 'identify|cmd|0xec|drq|status' "$LOG" | head -40
echo
echo "=== all raw IDE events (first 30) ==="
head -30 "$LOG"
