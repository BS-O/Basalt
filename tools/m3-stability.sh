#!/usr/bin/env bash
# Stability probe: run the M3 shell test twice and report both results.
set -u
cd /mnt/d/Basalt
for i in 1 2; do
    echo "--- run $i ---"
    bash tools/m3-shell-test.sh > "/tmp/m3-$i.out" 2>&1
    tail -3 "/tmp/m3-$i.out"
done
