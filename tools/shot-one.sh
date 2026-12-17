#!/usr/bin/env bash
# Capture one TUI app at a time, with generous settle time per step.
# Usage: shot-one.sh <fkey> <outname>
set -uo pipefail
cd "$(dirname "$0")/.."

FKEY="${1:?fkey e.g. f7}"
OUT="${2:?output name}"
PPM="build/one-${OUT}.ppm"

rm -f "$PPM"

send() { for k in "$@"; do echo "sendkey $k"; sleep 0.45; done; }

{
    sleep 45
    send t u i
    echo "sendkey ret"
    sleep 6
    echo "screendump build/one-base.ppm"; sleep 2
    echo "sendkey $FKEY"
    sleep 6
    echo "screendump $PPM"
    sleep 2
    echo quit
} | timeout 75 qemu-system-x86_64 -M pc -m 256M \
    -cdrom build/basalt.iso -display none \
    -serial file:build/one-${OUT}.log -monitor stdio -no-reboot >/dev/null 2>&1 || true

if [ -f "$PPM" ]; then
    bash tools/ppm2png.sh "$PPM" "build/one-${OUT}.png"
else
    echo "FAIL: no screendump produced"
    tail -5 build/one-${OUT}.log
    exit 1
fi
