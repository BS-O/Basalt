# third_party — 开源组件接入点

本目录存放所有引入的开源组件。引入规则（依据任务书 v2 与 ADR）：

1. **任何引入必须先经用户明确同意**（候选清单 → 协商 → 拍板 → 登记）；
2. 记录每个组件的名称、用途、许可证（许可证全文随组件同目录保留）、引入决策的 ADR 编号与占比；
3. 运行时的外部工具（QEMU、编译器、xorriso）不计入，**vendored 进仓库的文件才计入**。

## 当前登记表

| 组件 | 版本 | 用途 | 许可证 | 体积 | 决策 |
|---|---|---|---|---|---|
| Limine（`limine.h` 协议头 + BIOS/UEFI 引导二进制） | 12.10.0 | 引导协议 ABI、BIOS/UEFI 引导 | BSD-2-Clause（`limine/LICENSE`） | 约 5.9 MB | ADR-002 / ADR-011 |
| Terminus Font（8×16 ASCII 字模） | 5.0 | framebuffer 字形绘制 | SIL OFL 1.1（`terminus/OFL.TXT`） | 约 40 KiB | ADR-004 |
| GB2312 点阵字库（`basalt_font/cjk16.h`） | 生成物 | TUI 中文显示，7442 字形 | 见下节 | 1.09 MB | ADR-011 相关 |

## 体积占比（如实统计）

`tools/repo_size.py` 按 `git ls-files` 统计当前追踪内容的字节数：

```
tracked files : 180
total bytes   : 7,797,206
third_party   : 7,067,584  (90.6%)
```

**本仓库并非"开源占比低于 25%"**：vendored 的 Limine 引导二进制（含 3 MB 的 UEFI CD 镜像与四个架构的 EFI 可执行文件）占了绝大部分字节。此前登记表写"<1%"是不准确的，已更正。

若按**自研代码行数**而非字节数衡量，`kernel/` `arch/` `lib/` `boot/` 下的 C/C++/asm 约 7,200 行，是仓库的主体；但这不改变字节层面的结论。

## GB2312 字库的来源与授权

`third_party/basalt_font/cjk16.h` **不是**从第三方字库文件复制而来，而是由 `tools/genfont_cjk.py` 在构建时从本机系统字体（SimSun 等）渲染出的 16×16 点阵。

- 仓库中**不包含**任何字体文件；
- 若要在别处重新生成，需要本机装有相应中文字体，该字体的许可证将约束生成的位图；
- 因此这份数据在此登记为"生成物"，其再分发条件取决于生成时所用的字体。

## Limine 本体是否入库

**入库**。早期的"Limine 本体不进仓库、构建时下载"的做法已不适用：`limine-bios.sys`、`limine-bios-cd.bin`、`limine-uefi-cd.bin` 与各架构 `BOOT*.EFI` 都在 `third_party/limine/` 下，使离线构建与可引导安装器的嵌入成为可能。
