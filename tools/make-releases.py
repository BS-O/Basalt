#!/usr/bin/env python3
"""Create the M5.2 and M5.3 GitHub releases, with ISO assets attached.

Uses urllib with the token from the environment so the request bodies are
written as UTF-8 bytes. Windows PowerShell 5.1 encodes string bodies as
ISO-8859-1, which is how the earlier releases ended up as mojibake.
"""
import json
import os
import subprocess
import sys
import urllib.error
import urllib.request

REPO = "BS-O/Basalt"
TOKEN = os.environ.get("GITHUB_TOKEN") or subprocess.run(
    ["powershell", "-NoProfile", "-Command",
     "[Environment]::GetEnvironmentVariable('GITHUB_TOKEN','Machine')"],
    capture_output=True, text=True).stdout.strip()

if not TOKEN:
    sys.exit("GITHUB_TOKEN not available")

API = "https://api.github.com"


def call(method, path, body=None, raw=False, content_type="application/json"):
    url = path if path.startswith("http") else API + path
    data = None
    if body is not None:
        data = body if raw else json.dumps(body).encode("utf-8")
    req = urllib.request.Request(url, data=data, method=method)
    req.add_header("Authorization", "Bearer " + TOKEN)
    req.add_header("User-Agent", "basalt-release")
    req.add_header("Accept", "application/vnd.github+json")
    if data is not None:
        req.add_header("Content-Type", content_type)
    with urllib.request.urlopen(req, timeout=120) as r:
        payload = r.read()
        return r.status, (json.loads(payload) if payload else None)


RELEASES = [
    {
        "tag": "M5.2",
        "name": "v0.5.2 (M5.2) - ATA 驱动与安装器向导",
        "body": """\
## M5.2 — 磁盘能读了，安装器有界面了

### ATA PIO 驱动

能识别硬盘（型号 `QEMU HARDDISK`、序列号、容量），能读扇区，也能写并回读校验。

让 IDENTIFY 跑通花了四次修正，每一次都是真的根因：

| 问题 | 现象 | 修法 |
|---|---|---|
| 数据端口按 8 位读 | IDENTIFY 返回寄存器回声，后续全 0 | 改用 `inw()` 一次读 16 位 |
| 命令后读 alt-status | DRQ 刚置位就消失（trace 抓到 `0x58 → 0x50`） | 只轮询主状态口 |
| 等待条件要求 BSY 先清 | 状态 `0xd0`（BSY+DRQ 并存）永远不满足 | 只看 DRQ |
| 0x1F6 写成 `0xA0` | `error=0x4 ABRT`，设备拒绝 READ | 改为 `0xE0`（LBA 模式） |

### 安装器

五屏向导，蓝底白字：欢迎 → 选盘（↑↓）→ 确认（显示容量与载荷大小）→ 写入（进度条）→ 完成。
Esc 全程可中止。

用 `make INSTALLER=1 iso-install` 单独构建，live 镜像不受影响。

### 这个版本的边界

安装器把内核镜像原样写进磁盘并回读校验，**但那个磁盘还不能启动** —— 缺 Limine 引导记录与分区布局。完成屏上如实写明了这一点，磁盘可引导是 M5.3 的工作。

### 资产

- `basalt-install.iso` —— 安装器镜像

### 验证

```
make check-ata        → M5.2 ATA TEST PASSED
make check-installer  → M5.2 INSTALLER TEST PASSED
```
""",
        "assets": ["build/installer/basalt-install.iso"],
    },
    {
        "tag": "M5.3",
        "name": "v0.5.3 (M5.3) - 中文界面、五个 TUI 应用、可启动的磁盘",
        "body": """\
## M5.3 — 中文 TUI，五个应用，装出来的盘能自己启动

### 中文

GB2312 一二级字库，**7442 个字形**，构建时从系统字体渲染成 16×16 点阵（字库文件本身不再分发）。
UTF-8 解码层，汉字占两个 8 像素宽的格子，与 8×16 的 ASCII 同行高。

三个必须解决的问题：

- **只显示左半** —— flush 把双宽字形的右半格当成空格重画了
- **底部笔画缺失** / **上移后顶部缺失** —— 16px 字形比 16px 格子高，上下不能两全；改成 **14px** 渲染，上下各留一像素
- **切回英文残留中文** —— 影子缓冲里的字形指针没清

按 **F2** 在中英之间切换。

### 五个 TUI 应用

| 键 | 应用 | 内容 |
|---|---|---|
| F1 | 总览 | 内存 / 插件双面板 |
| F3 | 系统监视 | 内存条 + 使用率 + 插件表 |
| F4 | 文件管理器 | VFS 列表、大小、类型 |
| F5 | 文本查看 | 滚动阅读，支持中文 |
| F6 | 计算器 | 四则运算（定点数，内核无 FPU） |
| F7 | 设置 | 语言切换 |

底层是一层 canvas 接口，应用不直接碰 framebuffer。

### `lang` 命令

```
----Language Switch----
Current language    : zh-CN
Available languages : zh-CN , en-US
----Excuse me----
Please enter the language you would like to set: _
```

大小写不敏感，也接受 `zh` / `en` 简写。shell 与 TUI 共用同一个语言状态。

### 磁盘可引导

安装器现在做的是**真正的安装**：在目标盘上格式化 FAT16、写入 Limine 引导阶段、拷贝内核。
**装出来的盘拔掉光盘能自己启动**，进到 shell。

从「写入看起来正确」到「盘真的能启动」，中间有八个问题，每个都在修复处写了注释：

1. stage 2 固定在 LBA 8，而 Limine 拒绝起始扇区小于 63 的分区 → 分区放 2048
2. `mkfs.fat --offset` 不设 BPB 的 hidden sectors → 手动补写，否则 stage 2 算错簇地址，永远读不到卷
3. stage 3 必须叫 `limine-bios.sys`（长名）
4. `limine.conf` 用 `key: value` 小写加冒号；GRUB 风格的 `KEY=VALUE` 会解析成「没有有效条目」
5. superfloppy 布局会让 stage 2 覆盖 FAT、bios-install 覆盖引导扇区，把卷毁掉
6. **分区项的 CHS 字段必须是 `0xFF`**（"用 LBA" 哨兵）。`0xFE` 看起来一样随意，但某些 BIOS 会据此算出无效柱面，stage 1 就永远找不到分区 —— 两个字节，花的时间最多
7. Limine 的引导区会覆盖 LBA 0，分区表和 BPB 必须在其后重新写一遍
8. **安装的必须是内核的 ELF 文件**，不是运行中的内存镜像 —— 后者从引导桩（`0xfa` = `cli`）开始，Limine 加载不了。症状是磁盘读写全对，却一点输出都没有

第 8 条的副作用是安装器一度把自己装进了目标盘，所以安装器 ISO 现在同时携带两个 module，安装时挑「不是自己」的那个。

### 资产

- `basalt.iso` —— 直接启动的完整镜像
- `basalt-install.iso` —— 安装器镜像

### 验证

```
bash tools/e2e-install.sh   → E2E PASSED
bash tools/check-all.sh     → ALL CHECKS PASSED（六项）
```

E2E 是完整的：启动安装器 → 选盘确认 → 写入 → 拔掉光盘 → 从磁盘启动 → 进 shell。
""",
        "assets": ["build/basalt.iso", "build/installer/basalt-install.iso"],
    },
]


def upload(release, path):
    name = os.path.basename(path)
    size = os.path.getsize(path)
    with open(path, "rb") as f:
        data = f.read()
    url = release["upload_url"].split("{")[0] + "?name=" + name
    status, resp = call("POST", url, data, raw=True,
                        content_type="application/octet-stream")
    print(f"  uploaded {name} ({size} bytes) -> {status}")
    return resp


for rel in RELEASES:
    print(f"== {rel['tag']} ==")
    body = {"tag_name": rel["tag"], "name": rel["name"],
            "body": rel["body"], "draft": False, "prerelease": False}
    try:
        status, created = call("POST", f"/repos/{REPO}/releases", body)
        print(f"  created: {created['html_url']}")
    except urllib.error.HTTPError as e:
        detail = e.read().decode("utf-8", "replace")
        if e.code == 422 and "already_exists" in detail:
            print("  release exists, updating")
            _, existing = call("GET", f"/repos/{REPO}/releases/tags/{rel['tag']}")
            status, created = call("PATCH",
                                   f"/repos/{REPO}/releases/{existing['id']}", body)
            print(f"  updated: {created['html_url']}")
        else:
            print(f"  FAILED {e.code}: {detail[:300]}")
            continue

    for asset in rel["assets"]:
        try:
            upload(created, asset)
        except urllib.error.HTTPError as e:
            print(f"  asset upload failed {e.code}: "
                  f"{e.read().decode('utf-8', 'replace')[:200]}")
