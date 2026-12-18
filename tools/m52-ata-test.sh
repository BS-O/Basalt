#!/usr/bin/env bash
# M5.2 ATA driver test: identify, single-sector read, and a write/read-back
# round trip on a scratch sector. Operates on a THROWAWAY image only.
# -e matters: without it a failed `cd` (or a missing tool) let the script run on
# in the wrong directory and still print PASSED, which is how this test stayed
# green while checking nothing.
set -euo pipefail
cd "$(dirname "$0")/.."
[ -f build/basalt.iso ] || { echo "FAIL: build/basalt.iso missing (run make iso)"; exit 1; }

DISK=build/ata-check.img
LOG=build/ata-check.log
rm -f "$LOG"

# fresh 16 MiB scratch disk with a known MBR signature
dd if=/dev/zero of="$DISK" bs=1M count=16 status=none
printf '\x55\xaa' | dd of="$DISK" bs=1 seek=510 conv=notrunc status=none

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep 0.25
    done
}

{
    sleep 30
    send a t a spc d ret      # verbose identify
    sleep 2
    send a t a spc w ret      # write/read-back round trip
    sleep 3
    echo quit
} | timeout 80 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0
check() {
    grep -q "$1" "$LOG" || { echo "FAIL: $2"; fail=1; }
}

check "QEMU HARDDISK"            "IDENTIFY did not return the model string"
check "32768 sectors"            "IDENTIFY did not return the sector count"
check "read LBA0 ok, sig aa55"   "MBR read failed or signature mismatched"
check "write/read round trip ok" "write + read-back mismatch"
check "pattern verified"         "read-back data did not match what was written"

if [ "$fail" -eq 0 ]; then
    echo "M5.2 ATA TEST PASSED: identify, read, write round trip"
else
    echo "--- serial tail ---"
    tail -30 "$LOG"
    exit 1
fi
