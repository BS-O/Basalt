#!/usr/bin/env bash
# Trace the flat boot: log CPU exceptions/interrupts and capture registers
# immediately before the guest stops, to see how far it got.
set -uo pipefail
cd "$(dirname "$0")/.."

rm -f build/flat-int.log build/flat-mon.log build/flat-ser.log

{
    sleep 10
    echo "info registers"
    sleep 2
    echo quit
} | timeout 25 qemu-system-x86_64 -M pc -m 256M \
    -drive file=build/flat/basalt-boot.img,format=raw,if=ide -boot order=c \
    -display none -serial file:build/flat-ser.log -monitor stdio \
    -d int -D build/flat-int.log -no-reboot \
    > build/flat-mon.log 2>&1 || true

echo "=== registers ==="
grep -E "EIP=|EAX=|CS =|CR0=0|CR3=" build/flat-mon.log | head -6
echo
echo "=== serial (probes A/B/C would appear here) ==="
cat build/flat-ser.log 2>/dev/null
echo "(bytes: $(wc -c < build/flat-ser.log 2>/dev/null || echo 0))"
echo
echo "=== last exceptions ==="
grep -E "v=" build/flat-int.log 2>/dev/null | tail -5
echo "(total exception lines: $(grep -c 'v=' build/flat-int.log 2>/dev/null || echo 0))"
