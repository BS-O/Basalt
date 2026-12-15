#!/usr/bin/env bash
# Full regression: every check target in sequence.
#
# Notes:
#  - `if make ... | tail` would test tail's exit status, not make's, so each
#    run's status is captured through PIPESTATUS instead.
#  - Running several QEMU guests back to back slows SeaBIOS down on a busy
#    host; BOOT_WAIT gives the keyboard-driven tests more slack.
set -uo pipefail
cd /mnt/d/Basalt

export BOOT_WAIT="${BOOT_WAIT:-50}"

fail=0
declare -a failed=()

run() {
    local name="$1"
    echo "=== $name ==="
    make "$name" > "/tmp/check-$name.out" 2>&1
    local rc=$?
    tail -3 "/tmp/check-$name.out"
    if [ $rc -ne 0 ]; then
        echo "  -> FAILED (log: /tmp/check-$name.out)"
        failed+=("$name")
        fail=1
    fi
    echo
    # let the previous guest fully release its ports/resources
    sleep 3
}

run check-isa
run check
run check-shell
run check-line
run check-tui
run check-lang

echo "=========================================="
if [ "$fail" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
else
    echo "SOME CHECKS FAILED: ${failed[*]}"
    exit 1
fi
