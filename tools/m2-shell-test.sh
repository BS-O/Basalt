#!/usr/bin/env bash
# M2 interactive shell smoke test: Tab completion, history (Up), and panic dump.
# Types into a headless QEMU through the monitor and asserts on the serial log.
set -u
cd "$(dirname "$0")/.."

LOG=build/m2-shell-test.log
rm -f "$LOG"

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep "${KEY_DELAY:-0.6}"
    done
}

{
    # BOOT_WAIT, not a fixed 30s: past a certain kernel size the shell is
    # not up within 30 seconds on a busy host, and every keypress then
    # arrives before there is anything to receive it.
    sleep "${BOOT_WAIT:-50}"
    send m e m tab ret          # "mem" + Tab -> meminfo
    sleep 1
    send v e r ret              # ver
    sleep 1
    send up ret                 # history: rerun ver
    sleep 1
    send p a n i c ret          # trigger #BP -> panic dump
    sleep "${PANIC_WAIT:-12}"
    echo quit
} | timeout "${TEST_TIMEOUT:-200}" qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0
grep -q "Memory:" "$LOG" || { echo "FAIL: meminfo not reached (Tab completion)"; fail=1; }
n=$(grep -c "x86-64 kernel, Limine Boot Protocol" "$LOG" || true)
[ "$n" -ge 2 ] || { echo "FAIL: history rerun missing (ver count=$n)"; fail=1; }
grep -q "PANIC: exception 3 #BP breakpoint" "$LOG" || { echo "FAIL: no #BP panic dump"; fail=1; }
grep -q "System halted. Reboot required." "$LOG" || { echo "FAIL: panic did not halt"; fail=1; }

if [ "$fail" -eq 0 ]; then
    echo "M2 SHELL TEST PASSED: tab completion, history, panic dump"
else
    echo "--- serial tail ---"
    tail -n 40 "$LOG"
    exit 1
fi
