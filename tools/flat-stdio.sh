#!/usr/bin/env bash
# Boot the flat image with serial to stdout (not a file) to rule out the
# file backend.
set -u
cd "$(dirname "$0")/.."

echo "--- qemu -serial stdio, 15s ---"
timeout 15 qemu-system-x86_64 -M pc -m 256M \
    -drive file=build/flat/basalt-boot.img,format=raw,if=ide \
    -boot order=c -display none -serial stdio -no-reboot \
    < /dev/null 2>&1 | head -40

echo "--- done ---"
