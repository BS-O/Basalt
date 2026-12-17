#!/usr/bin/env bash
# Deep trace of the IDENTIFY transfer: show register reads around cmd 0xec.
set -u
cd "$(dirname "$0")/.."

LOG=/tmp/ata-trace2.log
rm -f "$LOG"

timeout 25 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -drive file=build/testdisk.img,format=raw,if=ide -boot order=d \
    -display none -serial file:/tmp/ata-ser2.log \
    -d trace:ide_* \
    -D "$LOG" -no-reboot >/dev/null 2>&1 || true

echo "trace lines: $(wc -l < "$LOG")"
echo "=== around the first cmd 0xec ==="
LINE=$(grep -n 'cmd 0xec' "$LOG" | head -1 | cut -d: -f1)
if [ -n "$LINE" ]; then
    START=$((LINE - 3))
    sed -n "${START},$((START + 45))p" "$LOG"
else
    echo "(no 0xec found; showing first 40 lines)"
    head -40 "$LOG"
fi
