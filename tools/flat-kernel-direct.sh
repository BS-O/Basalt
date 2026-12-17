#!/usr/bin/env bash
# M5.3 step A: does the flat kernel itself boot when QEMU loads it directly?
#
# `qemu -kernel` uses its built-in ELF loader, bypassing our boot sector. If
# the kernel reaches its banner this way, the boot sector is the only broken
# part; if it does not, the flat link / entry stub is at fault.
set -u
cd "$(dirname "$0")/.."

ELF=build/flat/kernel-flat.elf
LOG=build/flat-kernel-direct.log
rm -f "$LOG"

[ -f "$ELF" ] || { echo "FAIL: $ELF missing"; exit 1; }
echo "ELF entry:"
readelf -h "$ELF" | grep -E 'Entry point|Type|Machine'

echo "--- booting with qemu -kernel ---"
timeout 20 qemu-system-x86_64 -M pc -m 256M \
    -kernel "$ELF" -display none -serial file:"$LOG" -no-reboot \
    > /dev/null 2>&1

echo "serial bytes: $(wc -c < "$LOG")"
echo "--- content ---"
head -30 "$LOG"
