#!/usr/bin/env bash
# M5.1 full-screen TUI test.
#
# Verifies the TUI is a real full-screen UI, not a prompt skin:
#   1. `tui` takes over the screen (screendump shows panel frames + status bar)
#   2. the panels carry live data (memory numbers, plugin rows)
#   3. Esc returns to bsh and the shell still works (ver)
#
# The screendump is inspected by sampling the PPM: the TUI paints a dark panel
# background and light frame characters, so a mostly-black frame with a bright
# status-bar row is a positive signal.
set -u
cd "$(dirname "$0")/.."

LOG=build/m51-tui-test.log
SHOT=build/m51-tui.ppm
rm -f "$LOG" "$SHOT"

{
    sleep "${BOOT_WAIT:-32}"
    echo "sendkey t"; sleep 0.4
    echo "sendkey u"; sleep 0.4
    echo "sendkey i"; sleep 0.4
    echo "sendkey ret"; sleep 5
    echo "screendump $SHOT"; sleep 3
    echo "sendkey esc"; sleep 2
    echo "sendkey v"; echo "sendkey e"; echo "sendkey r"; echo "sendkey ret"; sleep 2
    echo quit
} | timeout 90 qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial "file:$LOG" -monitor stdio -no-reboot >/dev/null 2>&1 || true

fail=0

# ---- serial-side assertions -------------------------------------------
grep -q "left the TUI, back in bsh" "$LOG" || { echo "FAIL: TUI did not exit cleanly"; fail=1; }
grep -q "x86-64 kernel, Limine Boot Protocol" "$LOG" || { echo "FAIL: shell broken after TUI"; fail=1; }
grep -q "BasaltCore is ready" "$LOG" || { echo "FAIL: boot log missing"; fail=1; }

# ---- screenshot-side assertions ---------------------------------------
if [ ! -f "$SHOT" ]; then
    echo "FAIL: no screendump produced"
    fail=1
else
    python3 - "$SHOT" <<'PY' || fail=1
import sys

path = sys.argv[1]
data = open(path, "rb").read()
assert data.startswith(b"P6"), "not a P6 PPM"

i = 2
vals = []
while len(vals) < 3:
    while data[i:i+1].isspace():
        i += 1
    if data[i:i+1] == b"#":
        while data[i:i+1] != b"\n":
            i += 1
        continue
    start = i
    while not data[i:i+1].isspace():
        i += 1
    vals.append(int(data[start:i]))
i += 1
w, h, _ = vals
pix = data[i:i + w * h * 3]

def px(x, y):
    o = (y * w + x) * 3
    return pix[o], pix[o + 1], pix[o + 2]

ok = True

# The TUI status bar is a full row of frame colour across the top; the shell
# (before/after the TUI) has no such band. Sample the top two rows.
bright = sum(1 for x in range(0, w, 8) if sum(px(x, 0)) > 60)
if bright < w // 16:
    print(f"FAIL: no status bar band on row 0 ({bright} bright samples)")
    ok = False

# A text UI means glyphs: count bright pixels in the upper-left panel area
# (where "Memory / total / used / free" live).
glyph_px = 0
for y in range(20, 200, 2):
    for x in range(20, 400, 2):
        if sum(px(x, y)) > 200:
            glyph_px += 1
if glyph_px < 100:
    print(f"FAIL: no panel text visible (only {glyph_px} bright pixels)")
    ok = False

# The bottom hint line ("Esc/F10 exit ...") is drawn in C_DIM (#8a93a8) on the
# last text cell row. rows = h/16, so the hint lives at pixel y in
# ((h/16 - 1)*16, h). Probe the middle of that band rather than a fixed offset.
hint_y = (h // 16 - 1) * 16 + 8
hint_px = sum(1 for x in range(0, w, 2) if sum(px(x, hint_y)) > 60)
if hint_px < 4:
    print(f"FAIL: command-line hint row empty ({hint_px} lit pixels at y={hint_y})")
    ok = False

print(f"screenshot checks: status-bar={bright}, panel-glyphs={glyph_px}, hint={hint_px}")
sys.exit(0 if ok else 1)
PY
fi

if [ "$fail" -eq 0 ]; then
    echo "M5.1 TUI TEST PASSED: full-screen panels, status bar, clean exit"
else
    echo "--- serial tail ---"
    tail -n 40 "$LOG"
    exit 1
fi
