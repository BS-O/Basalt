#!/usr/bin/env bash
# Diagnose the flat image: wait longer, capture registers and a screendump.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/flat-dd.ppm build/flat-dd.log build/flat-dd-mon.log

{
    sleep 12
    echo "info registers"
    sleep 1
    echo "screendump build/flat-dd.ppm"
    sleep 2
    echo quit
} | timeout 30 qemu-system-x86_64 -M pc -m 256M \
    -drive file=build/flat/basalt-boot.img,format=raw,if=ide -boot order=c \
    -display none -serial file:build/flat-dd.log -monitor stdio -no-reboot \
    > build/flat-dd-mon.log 2>&1 || true

echo "=== registers (key lines) ==="
grep -E "EIP|E??AX=|CS =|CR0=" build/flat-dd-mon.log | head -8
echo "=== screendump ==="
ls -l build/flat-dd.ppm 2>&1
echo "=== serial ==="
cat build/flat-dd.log 2>/dev/null | head -5
echo "(bytes: $(wc -c < build/flat-dd.log 2>/dev/null || echo 0))"
