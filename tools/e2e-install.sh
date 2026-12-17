#!/usr/bin/env bash
# M5.3 end-to-end: boot the installer ISO, install to a blank disk, then boot
# that disk with no CD attached.
set -uo pipefail
cd "$(dirname "$0")/.."

ISO=build/installer/basalt-install.iso
DISK=build/installed.img
LOG=build/e2e-install.log

[ -f "$ISO" ] || { echo "FAIL: $ISO missing (run: make iso-install)"; exit 1; }

rm -f "$DISK" "$LOG"
dd if=/dev/zero of="$DISK" bs=1M count=64 status=none

echo "== phase 1: install =="
{
    sleep "${BOOT_WAIT:-45}"
    echo "sendkey ret"; sleep 3          # welcome -> target
    echo "sendkey ret"; sleep 3          # target  -> confirm
    echo "sendkey y";   sleep 110         # confirm -> write (FAT16 + 350 KB stage3)
    echo "screendump build/e2e-done.ppm"; sleep 2
    echo quit
} | timeout 220 qemu-system-x86_64 -M pc -m 256M \
    -cdrom "$ISO" -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

grep -q "installer finished" "$LOG" && echo "installer returned"
tail -4 "$LOG"

echo "== phase 2: boot the installed disk (no CD) =="
BOOTLOG=build/e2e-boot.log
rm -f "$BOOTLOG"
timeout 50 qemu-system-x86_64 -M pc -m 256M \
    -drive file="$DISK",format=raw,if=ide -boot order=c \
    -display none -serial "file:$BOOTLOG" -no-reboot >/dev/null 2>&1 || true

echo "serial bytes: $(wc -c < "$BOOTLOG" 2>/dev/null || echo 0)"
head -16 "$BOOTLOG" 2>/dev/null

if grep -q "BasaltCore shell" "$BOOTLOG" 2>/dev/null; then
    echo "E2E PASSED: installer wrote a disk that boots on its own"
else
    echo "E2E FAILED: installed disk did not reach the shell"
    echo "--- disk structure ---"
    python3 tools/check_disk.py "$DISK" 2>/dev/null | head -14
fi
