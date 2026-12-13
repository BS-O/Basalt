#!/usr/bin/env bash
# M5 TUI mode test: `tui` switches the prompt to "tui# ", `exit` switches back
# to "basalt# ", and both survive line editing (the prompt width is used for
# redraw bookkeeping, so a stale length would corrupt the display).
set -u
cd "$(dirname "$0")/.."

LOG=build/m5-tui-test.log
rm -f "$LOG"

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep 0.3
    done
}

{
    sleep 30
    send t u i ret                       # enter TUI mode
    send v e r ret                       # a command must still work inside it
    send e c h o spc t u i spc o k ret   # echo proves input path is intact
    send e x i t ret                     # leave TUI mode
    send v e r ret                       # bsh works again
    send t u i ret                       # re-enter (state must not stick wrongly)
    send e x i t ret                     # and leave again
    sleep 0.5
    echo quit
} | timeout 120 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0
check() {
    if ! grep -q "$1" "$LOG"; then
        echo "FAIL: $2"
        fail=1
    fi
}

check "TUI mode active (tui# prompt)"        "tui did not enter TUI mode"
check "Back to bsh mode (basalt# prompt)"    "exit did not leave TUI mode"
check "^tui ok"                              "echo did not run inside TUI mode"
check "x86-64 kernel, Limine Boot Protocol"  "ver output missing"

# Prompt must actually change on the wire, not just the banner text. Count only
# line-leading prompts (the banner text also mentions "tui# " inline).
t=$(grep -cE '^tui# ' "$LOG" || true)
b=$(grep -cE '^basalt# ' "$LOG" || true)
[ "$t" -ge 2 ] || { echo "FAIL: expected >=2 line-leading 'tui# ' prompts, got $t"; fail=1; }
[ "$b" -ge 2 ] || { echo "FAIL: expected >=2 line-leading 'basalt# ' prompts, got $b"; fail=1; }

# Two full round trips: tui -> exit happened twice.
x=$(grep -c "Back to bsh mode" "$LOG" || true)
[ "$x" -eq 2 ] || { echo "FAIL: expected 2 tui->bsh transitions, got $x"; fail=1; }

if [ "$fail" -eq 0 ]; then
    echo "M5 TUI TEST PASSED: tui/exit prompt switching, commands preserved"
else
    echo "--- serial tail ---"
    tail -n 60 "$LOG"
    exit 1
fi
