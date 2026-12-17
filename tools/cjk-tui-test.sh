#!/usr/bin/env bash
# M5.3 CJK TUI test: boot, enter the TUI, screendump the Chinese UI, toggle
# with F2, screendump the English UI.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/cjk-*.ppm build/cjk-tui.log

{
    sleep 32
    echo "sendkey t"; sleep 0.3
    echo "sendkey u"; echo "sendkey i"; sleep 0.3
    echo "sendkey ret"; sleep 5
    echo "screendump build/cjk-zh.ppm"; sleep 3
    echo "sendkey f2"; sleep 3
    echo "screendump build/cjk-en.ppm"; sleep 2
    echo "sendkey esc"; sleep 1
    echo quit
} | timeout 80 qemu-system-x86_64 -M pc -m 256M \
    -cdrom build/basalt.iso -display none \
    -serial file:build/cjk-tui.log -monitor stdio -no-reboot >/dev/null 2>&1 || true

echo "screenshots:"
ls -l build/cjk-*.ppm 2>/dev/null | awk '{print $5, $9}'
echo "serial tail:"
tail -5 build/cjk-tui.log
