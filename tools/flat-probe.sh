#!/usr/bin/env bash
# Minimal flat-image boot probe: serial only, no monitor, no pipe games.
set -u
cd "$(dirname "$0")/.."

rm -f build/f1.log
timeout 15 qemu-system-x86_64 -M pc -m 256M \
    -drive file=build/flat/basalt-boot.img,format=raw,if=ide \
    -boot order=c -display none -serial file:build/f1.log -no-reboot \
    > /dev/null 2>&1

echo "serial bytes: $(wc -c < build/f1.log)"
echo "--- content ---"
cat build/f1.log
