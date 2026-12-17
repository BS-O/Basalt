#!/usr/bin/env bash
# M3 interactive shell test: readline-style line editing, Ctrl chords, history,
# Tab completion, and the panic path. Types into headless QEMU via the monitor.
set -u
cd "$(dirname "$0")/.."

LOG=build/m3-shell-test.log
rm -f "$LOG"

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep "${KEY_DELAY:-0.45}"
    done
}

{
    # BOOT_WAIT is overridable: running several QEMU guests back to back (as
    # tools/check-all.sh does) slows SeaBIOS down noticeably, so the suite
    # passes a larger value.
    sleep "${BOOT_WAIT:-30}"
    send m e m tab ret                       # Tab -> meminfo
    sleep 0.5
    send v e r ret                           # ver (1)
    send x v e r home delete end ret         # Home/Delete/End -> ver (2)
    send e c h o spc m 3 e d t left i ret    # insert mid-line -> m3edit
    send e c h o spc m 3 e d x i t left left backspace ret  # mid backspace -> m3edit
    send e c h o spc m 3 e d t left right i ret  # Right moves back to end -> m3edti
    send j u n k ctrl-u p l u g i n s ret    # Ctrl+U -> plugins
    send h e x l p left left backspace ret   # mid backspace -> help
    send x v e r ctrl-a delete ctrl-e ret    # Ctrl+A / Ctrl+E -> ver (3)
    send e c h o spc a l p h a spc b e t a ctrl-w g a m m a ret
    send e c h o spc m 3 spc k e e p x x left left ctrl-k ret
    send e c h o spc m 3 x e d i t left left left left left ctrl-d ret
    send v e r ctrl-l ret                    # Ctrl+L -> ver (4)
    send p a n i c ctrl-c v e r ret          # Ctrl+C cancels panic -> ver (5)
    sleep 0.5
    send up ret                              # history rerun -> ver (6)
    sleep 0.5
    send p a n i c ret                       # real #BP panic
    sleep "${PANIC_WAIT:-8}"
    echo quit
} | timeout "${TEST_TIMEOUT:-150}" qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0
check() {
    if ! grep -q "$1" "$LOG"; then
        echo "FAIL: $2"
        fail=1
    fi
}
check "Memory:" "meminfo not reached (Tab completion)"
check "^m3edit" "mid-line insert/backspace did not produce m3edit"
check "^m3edti" "Right did not move the cursor back to the end"
check "m3 keep" "Ctrl+K did not truncate the line"
check "^alpha gamma" "Ctrl+W did not erase the previous word"
check "1 plugin(s) installed:" "Ctrl+U did not clear junk before plugins"
check "Commands:" "help was not reached after mid-line backspace"
check "x86-64 kernel, Limine Boot Protocol" "ver output missing"

n=$(grep -c "x86-64 kernel, Limine Boot Protocol" "$LOG" || true)
[ "$n" -ge 6 ] || { echo "FAIL: expected >=6 ver runs, got $n"; fail=1; }
p=$(grep -c "PANIC: exception 3 #BP breakpoint" "$LOG" || true)
[ "$p" -eq 1 ] || { echo "FAIL: expected exactly 1 panic dump, got $p"; fail=1; }
grep -q "System halted. Reboot required." "$LOG" || { echo "FAIL: panic did not halt"; fail=1; }

if [ "$fail" -eq 0 ]; then
    echo "M3 SHELL TEST PASSED: line editing, Ctrl chords, history, panic dump"
else
    echo "--- serial tail ---"
    tail -n 60 "$LOG"
    exit 1
fi
