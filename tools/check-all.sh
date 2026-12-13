#!/usr/bin/env bash
# Full regression: every check target in sequence, stop on first failure.
set -uo pipefail
cd /mnt/d/Basalt

fail=0
run() {
    echo "=== $1 ==="
    if make "$1" 2>&1 | tail -2; then :; else fail=1; fi
    echo
}

run check-isa
run check
run check-shell
run check-line
run check-tui

echo "=========================================="
if [ "$fail" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
else
    echo "SOME CHECKS FAILED"
    exit 1
fi
