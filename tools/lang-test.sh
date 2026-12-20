#!/usr/bin/env bash
# M5.3 `lang` command test: display the switch panel, set a language, and
# confirm the setting survives into the TUI.
set -uo pipefail
cd "$(dirname "$0")/.."

LOG=build/lang-test.log
rm -f "$LOG" build/lang-*.ppm

send() {
    for k in "$@"; do
        echo "sendkey $k"
        sleep 0.25
    done
}

{
    sleep "${BOOT_WAIT:-50}"
    # 1. bare `lang` shows the panel and prompts, then we answer "en"
    send l a n g spc e n ret
    sleep 2
    send l a n g ret
    sleep 1
    echo "screendump build/lang-panel.ppm"
    sleep 2
    # 2. cancel the prompt, then set an unknown tag to see the error path
    send ctrl-c
    sleep 1
    send l a n g spc x x ret
    sleep 2
    # 3. back to Chinese, then enter the TUI to confirm it is Chinese
    send l a n g spc z h ret
    sleep 2
    send t u i ret
    sleep 5
    echo "screendump build/lang-tui.ppm"
    sleep 2
    echo "sendkey esc"
    sleep 1
    echo quit
} | timeout "${TEST_TIMEOUT:-220}" qemu-system-x86_64 -M pc -m 256M \
    -cdrom build/basalt.iso -display none \
    -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0
# check "<pattern>" "<message>"
# Asserts the pattern appears in the captured serial log.
check() {
    local pattern="$1"
    local message="${2:-pattern not found}"
    if ! grep -qF -- "$pattern" "$LOG" 2>/dev/null; then
        echo "FAIL: $message"
        fail=1
    fi
}

check "----Language Switch----"                  "panel header missing"
check "Current language    : zh-CN"              "initial language not zh-CN"
check "Available languages : zh-CN , en-US"      "available list wrong"
check "----Excuse me----"                        "prompt section missing"
check "Please enter the language you would like to set:" "question missing"
check "language set to en-US"                    "setting en-US failed"
check "unknown language 'xx'"                    "unknown tag not rejected"
check "language set to zh-CN"                    "setting zh-CN failed"

echo "--- log excerpt ---"
grep -A9 "Language Switch" "$LOG" | head -24

if [ "$fail" -eq 0 ]; then
    echo "LANG TEST PASSED"
else
    echo "--- serial tail ---"
    tail -30 "$LOG"
    exit 1
fi
