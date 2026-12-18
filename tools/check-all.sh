#!/usr/bin/env bash
# Full regression: every gate in sequence.
#
# History worth keeping:
#  - `if make ... | tail` tested tail's status, not make's.
#  - Logs lived in /tmp, which WSL clears between tool invocations, so failures
#    could not be inspected afterwards.
#  - `local rc=$?` captured local's own status (always 0) and, with no `set -e`,
#    a failing gate was reported as a pass: the suite printed ALL CHECKS PASSED
#    even when every make had failed.
set -uo pipefail
cd "$(dirname "$0")/.."

export BOOT_WAIT="${BOOT_WAIT:-50}"
# The kernel echoes every keystroke with IRQs off, so keyboard-driven tests
# need a slow injection rate and a generous wall-clock budget on top of it.
export KEY_DELAY="${KEY_DELAY:-0.6}"
export TEST_TIMEOUT="${TEST_TIMEOUT:-700}"
export PANIC_WAIT="${PANIC_WAIT:-12}"

mkdir -p build/logs

fail=0
declare -a failed=()

run() {
    local name="$1"
    echo "=== $name ==="

    make "$name" > "build/logs/$name.out" 2>&1
    rc=$?

    if [ -f "build/logs/$name.out" ]; then
        tail -3 "build/logs/$name.out"
    else
        echo "  (no log produced - did make run?)"
        rc=1
    fi

    if [ "$rc" -ne 0 ]; then
        echo "  -> FAILED (log: build/logs/$name.out)"
        failed+=("$name")
        fail=1
    fi

    echo
    sleep 3   # let the previous guest release its ports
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
    exit 0
fi
echo "SOME CHECKS FAILED: ${failed[*]}"
exit 1
