#!/usr/bin/env bash
# M5.3 test: boot the self-booting flat image as a disk and see if BasaltCore
# comes up without Limine.
set -uo pipefail
cd "$(dirname "$0")/.."

IMG=build/flat/basalt-boot.img
LOG=build/flat-boot.log
rm -f "$LOG"

[ -f "$IMG" ] || { echo "FAIL: $IMG missing"; exit 1; }

# Attach as the ONLY disk: no CD, no Limine. If it boots, the image is
# genuinely self-contained.
timeout 40 qemu-system-x86_64 -M pc -m 256M \
    -drive file="$IMG",format=raw,if=ide -boot order=c \
    -display none -serial file:"$LOG" -no-reboot >/dev/null 2>&1 || true

echo "serial bytes: $(wc -c < "$LOG" 2>/dev/null || echo 0)"
echo "=== serial ==="
head -20 "$LOG" 2>/dev/null

if grep -q "BasaltCore" "$LOG" 2>/dev/null; then
    echo "SELF-BOOT OK: BasaltCore started without Limine"
else
    echo "NOT YET: kernel did not reach its banner"
fi
