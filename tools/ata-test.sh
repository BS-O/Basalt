#!/usr/bin/env bash
# M5.2 ATA driver self-test: boot with an attached virtual disk and run `ata`.
set -uo pipefail
cd "$(dirname "$0")/.."

DISK=build/testdisk.img
LOG=build/ata-test.log
rm -f "$LOG"

# 16 MiB virtual disk, created once
[ -f "$DISK" ] || dd if=/dev/zero of="$DISK" bs=1M count=16 status=none
# stamp an MBR signature so the read check has something to find
printf '\x55\xaa' | dd of="$DISK" bs=1 seek=510 conv=notrunc status=none

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep 0.25
    done
}

{
    sleep 30
    send a t a spc d ret
    sleep 3
    echo quit
} | timeout 70 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

echo "=== ata command output ==="
sed -n '/basalt# ata/,/basalt# $/p' "$LOG" | head -20
