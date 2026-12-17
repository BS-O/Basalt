#!/usr/bin/env bash
# M5.1 TUI visual check: enter the TUI, let it render, screendump, leave.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/tui-shot.ppm build/tui-serial.log

{
    sleep 32                     # boot + shell banner
    echo "sendkey t"; sleep 0.4
    echo "sendkey u"; sleep 0.4
    echo "sendkey i"; sleep 0.4
    echo "sendkey ret"; sleep 5   # let the TUI draw several frames
    echo "screendump build/tui-shot.ppm"; sleep 3
    echo "sendkey esc"; sleep 2
    echo "sendkey v"; echo "sendkey e"; echo "sendkey r"; echo "sendkey ret"; sleep 2
    echo quit
} | timeout 60 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial file:build/tui-serial.log -monitor stdio -no-reboot \
    >/dev/null 2>&1 || true

ls -l build/tui-shot.ppm 2>/dev/null || echo "NO SCREENSHOT"
echo "=== serial tail ==="
tail -n 15 build/tui-serial.log
