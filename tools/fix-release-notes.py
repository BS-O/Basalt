#!/usr/bin/env python3
"""Recreate the M4 / M5 / M5.1 GitHub release bodies with correct UTF-8.

Why this exists
---------------
The original releases were created from Windows PowerShell 5.1 with
Invoke-RestMethod. PowerShell 5.1 encodes a string body as ISO-8859-1 unless
you pass bytes, so every non-ASCII character in the release notes reached
GitHub as '?' (mojibake). This script builds the JSON with Python (UTF-8 by
default) and posts raw bytes, then verifies by reading the body back.

Usage:  python tools/fix-release-notes.py
Env:    GITHUB_TOKEN
"""
import json
import os
import sys
import urllib.request

REPO = "BS-O/Basalt"
API = "https://api.github.com"
TOKEN = os.environ.get("GITHUB_TOKEN") or ""

NOTES = {}

NOTES["M4"] = """## BasaltCore v0.4.0 — M4

**插件系统完善 + 插件市场系统**

### 新增
- **插件市场索引**：`tools/marketplace.py` 扫描 `build/*.bpl`，解析 BSPL v2 头部，生成 `build/marketplace.c`（三个 `const char *const` 数组 + count）与 `build/marketplace.json`
- **`market` 命令**：列出市场条目及本机安装状态
- **shell 命令表重构**：用 `struct cmd_entry` 表替代硬编码 strcmp 链（行为不变，后续加命令只需一行）
- **插件市场仓库**：`BS-O/basalt-plugins-market`，GitHub Pages 已启用

### 变更
- `limine.conf` 菜单项更新为 (M4)
- 站点首页重写为 M4 内容（插件市场网格 + M4 boot log）

### 修复
- Makefile：重复的 `build/plugins` 规则告警
- `tools/marketplace.py`：BSPL 头部为 32 字节且**没有 size 字段**；旧代码在 offset 28 读了一个假的 uint32（实为 `ver_off` 的低 4 字节）

> 注意：M4 提交首轮 CI 失败（build kernel），根因即上述两个问题；已在 M5 修复，之后的 CI 全绿。
"""

NOTES["M5"] = """## BasaltCore v0.5.0 — M5

**TUI 模式（提示符切换）+ 磁盘镜像**

> ⚠️ 历史说明：本版本把 `tui` 实现为"提示符换成 `tui# `"，**并不是真正的文本界面**。真 TUI 在 **M5.1** 落地（`kernel/tui/`）。此说明于 M5.1 之后补写。

### 新增
- `tui` / `exit` 命令：提示符在 `basalt# ` 与 `tui# ` 之间切换
- `make img`：产出可写磁盘镜像 `build/basalt.img`（ISO + `limine bios-install`），可挂为 IDE/SATA 盘或 dd 到 USB
- `make check-tui`：M5 自动化测试

### 变更
- `make iso` 不再执行 `bios-install` —— El Torito 引导记录已由 xorriso 提供，`-cdrom` 启动无影响；MBR 引导记录改由 `make img` 负责
- 版本 `0.5.0` / `M5`

### 修复
- Makefile：删除重复的 `build/plugins` 规则
- `tools/marketplace.py`：不再读取不存在的 size 字段

### 验证
`make check` / `check-shell` / `check-line` / `check-isa` 通过。

**ISO SHA256**: `d0f2aa9886484cf21670fcf78c37d01c0fdf2c8d0fb1fac142ef9026bd2ed39f`
"""

NOTES["M5.1"] = """## BasaltCore v0.5.1 — M5.1

**真·全屏 TUI**

`tui` 之前只是把提示符换成 `tui# `，**不是文本界面**。M5.1 把它做成了真正的全屏 TUI。

### 新增
- **全屏 TUI 引擎**（`kernel/tui/`）：影子缓冲 + 逐格增量重绘；状态栏、内存面板（实时 PMM 帧统计与用量条）、插件面板；Esc / F10 / `exit` 退出
- `fb_rows` / `fb_cell` / `fb_fill` / `fb_goto` / `fb_cursor`：framebuffer 的 TUI 原语（纯增量，`fb_putc` 的滚动行为不变）
- `kbd_poll()`：非阻塞读键，供 TUI 事件循环使用；`kbd_getchar()` 改为其包装；新增 F10（scancode 0x44）
- `make check-tui` 重写：串口断言（进出正常、退出后 shell 可用）+ 截图像素断言（状态栏色带、面板字形、提示行）

### 修复
- `tools/check-all.sh`：`if make ... | tail` 判断的是 **tail 的退出码**，失败会被静默忽略。改为 `$?` 捕获并列出失败目标名
- `tools/m3-shell-test.sh`：`BOOT_WAIT` 可覆盖——连续跑多个 QEMU 客户机时 SeaBIOS 变慢，固定 30 秒会偶发失败

### 移除
- `tui# ` 提示符模式与 `exit` 命令（从未是真正的 UI）

### 验证
`check-isa` / `check` / `check-shell` / `check-line` / `check-tui` 五项全绿。

**ISO SHA256**: `8f1cfca395f0a50378a53285a3b25c16d45e9d2f24c7625be6dd1468322e7004`
"""


def request(method, path, payload=None):
    url = API + path
    data = None
    headers = {
        "Authorization": "Bearer " + TOKEN,
        "User-Agent": "basalt-release-fix",
        "Accept": "application/vnd.github+json",
    }
    if payload is not None:
        # ensure_ascii=False keeps the Chinese as real UTF-8; encoding to bytes
        # is what PowerShell 5.1 fails to do.
        data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        headers["Content-Type"] = "application/json; charset=utf-8"
    req = urllib.request.Request(url, data=data, headers=headers, method=method)
    with urllib.request.urlopen(req, timeout=60) as resp:
        return json.loads(resp.read().decode("utf-8"))


def main():
    if not TOKEN:
        print("ERROR: GITHUB_TOKEN not set", file=sys.stderr)
        return 1

    releases = request("GET", "/repos/%s/releases?per_page=30" % REPO)
    by_tag = {r["tag_name"]: r for r in releases}

    failed = 0
    for tag, body in NOTES.items():
        rel = by_tag.get(tag)
        if not rel:
            print("SKIP %s: release not found" % tag)
            continue
        try:
            updated = request("PATCH", "/repos/%s/releases/%d" % (REPO, rel["id"]), {"body": body})
        except Exception as exc:  # noqa: BLE001 - report and keep going
            print("FAIL %s: %s" % (tag, exc))
            failed += 1
            continue

        # verify by reading the body back
        check = request("GET", "/repos/%s/releases/%d" % (REPO, rel["id"]))
        got = check.get("body") or ""
        ok = (got == body)
        # look for replacement characters / stray question marks that indicate
        # the old mojibake
        mojibake = ("??? " in got) or ("????" in got)

        print("%s: patched, body_len=%d, exact_match=%s, mojibake=%s"
              % (tag, len(got), ok, mojibake))
        if not ok:
            failed += 1
            # show the first differing region for debugging
            for i, (a, b) in enumerate(zip(body, got)):
                if a != b:
                    print("   first diff at %d: expected %r got %r" % (i, a, b))
                    break

    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
