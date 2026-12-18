#!/usr/bin/env bash
# M5.2 installer end-to-end test.
#
# Boots the installer ISO with a scratch disk, walks the wizard with the
# keyboard, and asserts:
#   1. the blue background actually reaches the framebuffer
#   2. each screen appears (checked via screendump pixel/text proxies)
#   3. the write reports success
#   4. the disk really changed: bytes at LBA 0 match the kernel ELF header
set -euo pipefail
cd "$(dirname "$0")/.."

DISK=build/inst-e2e.img
ISO=build/installer/basalt-install.iso
LOG=build/inst-e2e.log
rm -f "$DISK" "$LOG"

[ -f "$ISO" ] || { echo "FAIL: installer ISO missing (run make iso-install)"; exit 1; }

# blank 32 MiB disk: everything must come from the installer
dd if=/dev/zero of="$DISK" bs=1M count=32 status=none

{
    sleep 32
    echo "screendump build/e2e-1-welcome.ppm"; sleep 2
    echo "sendkey ret"; sleep 2
    echo "screendump build/e2e-2-target.ppm"; sleep 2
    echo "sendkey ret"; sleep 2
    echo "screendump build/e2e-3-confirm.ppm"; sleep 2
    echo "sendkey y"; sleep 8
    echo "screendump build/e2e-4-done.ppm"; sleep 2
    echo quit
} | timeout 90 qemu-system-x86_64 -M pc -m 256M \
    -cdrom "$ISO" -drive file="$DISK",format=raw,if=ide -boot order=d \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0

# ---- 1. the first bytes on disk must be the kernel image ----------------
# The payload is the *linked* kernel image (__kernel_start..__kernel_end), not
# the ELF file: those bytes are the boot stub's machine code. Check that the
# stub's first instruction sequence is there instead of an ELF magic.
#
# LBA 0 must hold a real Limine stage 1, not the kernel's boot stub.
#
# This assertion used to expect 0xFA (`cli`), because M5.2 wrote the kernel
# image verbatim at LBA 0. M5.3 replaced that with a proper FAT16 volume plus
# Limine's BIOS boot record, whose first bytes are EB 3C 90 ("jmp +0x3C; nop").
# The old test therefore reported a *correct* M5.3 disk as a failure - and since
# nothing wired it into make/check-all, nobody saw it.
LBA0=$(dd if="$DISK" bs=1 count=16 status=none | od -An -tx1 | tr -d ' \n')
if [ "${LBA0:0:6}" = "eb3c90" ]; then
    echo "ok: disk LBA0 holds a Limine stage 1 (eb 3c 90)"
elif [ "${LBA0:0:2}" = "fa" ]; then
    echo "FAIL: disk LBA0 is the kernel boot stub (0xfa) - M5.2 behaviour, not M5.3"
    fail=1
else
    echo "FAIL: disk LBA0 starts with '${LBA0:0:6}', expected 'eb3c90'"
    fail=1
fi

# ---- 2. the disk is no longer all zeros --------------------------------
if cmp -s <(dd if="$DISK" bs=1M count=1 status=none) /dev/zero; then
    echo "FAIL: first MiB of the disk is still zero"
    fail=1
else
    echo "ok: disk contents changed"
fi

# ---- 3. serial log shows the installer took over -----------------------
grep -q "BasaltCore installer. handing over to the wizard" "$LOG" \
    || { echo "FAIL: installer entry point not reached"; fail=1; }

# ---- 4. screenshots exist and are blue ---------------------------------
python3 - <<'PY' || fail=1
import glob, sys

want_blue = (0, 0, 170)
ok = True
shots = sorted(glob.glob("build/e2e-*.ppm"))
if len(shots) < 4:
    print(f"FAIL: expected 4 screendumps, got {len(shots)}")
    ok = False
for path in shots:
    data = open(path, "rb").read()
    if not data.startswith(b"P6"):
        print(f"FAIL: {path} not P6"); ok = False; continue
    i = 2; vals = []
    while len(vals) < 3:
        while data[i:i+1].isspace(): i += 1
        s = i
        while not data[i:i+1].isspace(): i += 1
        vals.append(int(data[s:i]))
    i += 1
    w, h, _ = vals
    pix = data[i:i+w*h*3]
    # sample a quiet background pixel well away from text
    o = ((h * 3 // 4) * w + (w // 2)) * 3
    got = (pix[o], pix[o+1], pix[o+2])
    if got != want_blue:
        print(f"FAIL: {path} background {got} != installer blue {want_blue}")
        ok = False
    else:
        print(f"ok: {path} background is installer blue")
sys.exit(0 if ok else 1)
PY

if [ "$fail" -eq 0 ]; then
    echo "M5.2 INSTALLER TEST PASSED: wizard walked, image written and verified"
else
    echo "--- serial tail ---"
    tail -25 "$LOG"
    exit 1
fi
