#!/usr/bin/env bash
# M5.3 end-to-end: boot the installer ISO, install to a blank disk, then boot
# that disk with no CD attached.
set -uo pipefail
cd "$(dirname "$0")/.."

ISO=build/installer/basalt-install.iso
DISK=build/installed.img
LOG=build/e2e-install.log

[ -f "$ISO" ] || { echo "FAIL: $ISO missing (run: make iso-install)"; exit 1; }

rm -f "$DISK" "$LOG"
dd if=/dev/zero of="$DISK" bs=1M count=64 status=none

echo "== phase 1: install =="
{
    # The wizard draws on the framebuffer and only echoes to the serial log via
    # the traces I added, so wait for each screen's marker instead of guessing a
    # fixed delay. A fixed sleep is what made this flaky: the first Enter often
    # landed before the wizard was up and was silently dropped, leaving a blank
    # disk and a "boot failed" that had nothing to do with the kernel.
    wait_for() {
        local needle="$1"
        local i=0
        while [ "$i" -lt 120 ]; do
            grep -q -- "$needle" "$LOG" 2>/dev/null && return 0
            sleep 1
            i=$((i + 1))
        done
        echo "  (timeout waiting for: $needle)"
        return 1
    }

    # QEMU needs a moment to start and Limine to hand over.
    sleep "${BOOT_WAIT:-45}"

    # Poll-and-press instead of press-once-and-hope. A keypress that lands
    # before the wizard is polling its keyboard controller is silently dropped,
    # and nothing retries it; sending the same key repeatedly until the next
    # screen's marker appears makes the sequence independent of that timing.
    press_until() {
        local key="$1"
        local needle="$2"
        local tries=0
        while [ "$tries" -lt 90 ]; do
            # -F: the markers contain literal brackets ("[wizard] ..."), which a
            # basic regex would read as a character class and never match.
            if grep -qF -- "$needle" "$LOG" 2>/dev/null; then
                return 0
            fi
            echo "sendkey $key"
            sleep 2
            tries=$((tries + 1))
        done
        echo "  (timeout waiting for: $needle)"
        return 1
    }

    press_until ret "[wizard] target screen"
    press_until ret "[wizard] confirm screen"
    press_until y   "[wizard] done"
    sleep 2
    echo "screendump build/e2e-done.ppm"; sleep 2
    echo quit
} | timeout 220 qemu-system-x86_64 -M pc -m 256M \
    -cdrom "$ISO" -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

grep -q "installer finished" "$LOG" && echo "installer returned"
tail -4 "$LOG"

echo "== phase 2: boot the installed disk (no CD) =="
BOOTLOG=build/e2e-boot.log
rm -f "$BOOTLOG"
timeout "${E2E_BOOT_WAIT:-90}" qemu-system-x86_64 -M pc -m 256M \
    -drive file="$DISK",format=raw,if=ide -boot order=c \
    -display none -serial "file:$BOOTLOG" -no-reboot >/dev/null 2>&1 || true

echo "serial bytes: $(wc -c < "$BOOTLOG" 2>/dev/null || echo 0)"
head -16 "$BOOTLOG" 2>/dev/null

if grep -q "BasaltCore shell" "$BOOTLOG" 2>/dev/null; then
    echo "E2E PASSED: installer wrote a disk that boots on its own"
else
    echo "E2E FAILED: installed disk did not reach the shell"
    echo "--- disk structure ---"
    python3 tools/check_disk.py "$DISK" 2>/dev/null | head -14
fi
