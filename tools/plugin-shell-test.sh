#!/usr/bin/env bash
# Boot the ISO headless, type "plugins<Enter>" through the QEMU monitor, and
# dump the tail of the serial log. Used to verify the bsh plugins command.
set -u
cd "$(dirname "$0")/.."

LOG=build/shell-test.log
rm -f "$LOG"

{
    sleep 30
    for k in p l u g i n s ret; do
        echo "sendkey $k"
        sleep 0.4
    done
    sleep 3
    echo quit
} | timeout 60 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

echo "--- serial tail ---"
tail -n 12 "$LOG"
