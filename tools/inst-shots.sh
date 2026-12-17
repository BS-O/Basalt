#!/usr/bin/env bash
# M5.2 installer visual walkthrough: boot the installer ISO with a target disk
# and screendump each screen.
set -uo pipefail
cd "$(dirname "$0")/.."

DISK=build/inst-target.img
ISO=build/installer/basalt-install.iso
rm -f "$DISK"
dd if=/dev/zero of="$DISK" bs=1M count=32 status=none

shot() {
    echo "screendump build/inst-$1.ppm"
}

{
    sleep 32
    shot welcome; sleep 2
    echo "sendkey ret"; sleep 2          # -> target screen
    shot target; sleep 2
    echo "sendkey ret"; sleep 2          # -> confirm screen
    shot confirm; sleep 2
    echo "sendkey y"; sleep 6            # -> progress, then done
    shot done; sleep 2
    echo quit
} | timeout 90 qemu-system-x86_64 -M pc -m 256M \
    -cdrom "$ISO" \
    -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial file:build/inst-ser.log -monitor stdio -no-reboot >/dev/null 2>&1 || true

echo "=== screenshots ==="
ls -l build/inst-*.ppm 2>/dev/null | awk '{print $5, $9}'
echo "=== serial tail ==="
tail -12 build/inst-ser.log
