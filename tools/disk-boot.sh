#!/usr/bin/env bash
set -u
cd "$(dirname "$0")/.."
IMG=build/basalt-disk.img
LOG=build/disk-boot.log
rm -f "$LOG"
timeout 60 qemu-system-x86_64 -M pc -m 256M \
    -drive file="$IMG",format=raw,if=ide -boot order=c \
    -display none -serial file:"$LOG" -no-reboot >/dev/null 2>&1 || true
echo "serial bytes: $(wc -c < "$LOG" 2>/dev/null || echo 0)"
head -20 "$LOG" 2>/dev/null
if grep -q 'BasaltCore' "$LOG" 2>/dev/null; then
    echo "DISK BOOT OK"
else
    echo "still failing"
fi
