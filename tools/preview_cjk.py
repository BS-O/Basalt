#!/usr/bin/env python3
"""Render a preview PNG of the generated CJK bitmap header.

Reads third_party/basalt_font/cjk16.h and draws sample glyphs so the output
can be eyeballed without booting the kernel.
"""
import re
import sys

from PIL import Image

HEADER = "third_party/basalt_font/cjk16.h"


def parse(path):
    text = open(path, encoding="utf-8").read()
    # cjk_codes array body
    codes_part = text.split("cjk_codes[CJK_GLYPH_COUNT] = {", 1)[1].split("};", 1)[0]
    codes = [int(x, 16) for x in re.findall(r"0x([0-9a-f]{4})", codes_part)]
    # cjk_bitmaps: each glyph is { 0x.., ... 16 values }
    bm_part = text.split("cjk_bitmaps[CJK_GLYPH_COUNT][16] = {", 1)[1]
    bitmaps = []
    for m in re.finditer(r"\{\s*((?:0x[0-9a-f]{1,4},\s*){15}0x[0-9a-f]{1,4})\s*\}", bm_part):
        bitmaps.append([int(x, 16) for x in re.findall(r"0x([0-9a-f]+)", m.group(1))])
    return codes, bitmaps


def main():
    codes, bitmaps = parse(HEADER)
    print(f"parsed {len(codes)} codes / {len(bitmaps)} bitmaps")
    assert len(codes) == len(bitmaps), "code/bitmap count mismatch"

    sample = ["中", "文", "显", "示", "基", "玄", "武", "岩", "文", "件", "管", "理",
              "系", "统", "监", "视", "设", "置", "计", "算", "器", "插", "件", "内", "核"]
    index = {c: i for i, c in enumerate(codes)}

    cols = 9
    rows_n = (len(sample) + cols - 1) // cols
    scale = 3
    W, H = cols * 16 * scale, rows_n * 16 * scale
    img = Image.new("RGB", (W, H), (0, 0, 0xAA))
    px = img.load()

    missing = []
    for n, ch in enumerate(sample):
        code = int.from_bytes(ch.encode("gb2312"), "big")
        i = index.get(code)
        if i is None:
            missing.append(ch)
            continue
        cx, cy = (n % cols) * 16, (n // cols) * 16
        for y in range(16):
            bits = bitmaps[i][y]
            for x in range(16):
                if bits & (0x8000 >> x):
                    for dy in range(scale):
                        for dx in range(scale):
                            px[(cx + x) * scale + dx, (cy + y) * scale + dy] = (255, 255, 255)

    img.save("build/cjk-preview.png")
    print("wrote build/cjk-preview.png")
    print("sample:", "".join(sample))
    if missing:
        print("MISSING:", missing)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
