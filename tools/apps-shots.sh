#!/usr/bin/env bash
# M5.3 TUI apps: enter the TUI and screendump each app.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/app-*.ppm build/app-tui.log

send() { for k in "$@"; do echo "sendkey $k"; sleep 0.3; done; }

{
    sleep 32
    send t u i ret
    sleep 5
    echo "screendump build/app-0-overview.ppm"; sleep 2

    echo "sendkey f3"; sleep 3                       # top
    echo "screendump build/app-1-top.ppm"; sleep 2

    echo "sendkey f4"; sleep 3                       # fm
    echo "screendump build/app-2-fm.ppm"; sleep 2

    echo "sendkey f5"; sleep 3                       # view
    echo "screendump build/app-3-view.ppm"; sleep 2

    echo "sendkey f6"; sleep 3                       # calc
    send 1 2 add 3 4 ret; sleep 2
    echo "screendump build/app-4-calc.ppm"; sleep 2

    echo "sendkey f7"; sleep 3                       # settings
    echo "screendump build/app-5-settings.ppm"; sleep 2

    echo "sendkey esc"; sleep 1
    echo "sendkey esc"; sleep 1
    echo quit
} | timeout 110 qemu-system-x86_64 -M pc -m 256M \
    -cdrom build/basalt.iso -display none \
    -serial file:build/app-tui.log -monitor stdio -no-reboot >/dev/null 2>&1 || true

echo "screenshots:"
ls -l build/app-*.ppm 2>/dev/null | awk '{print $5, $9}'
