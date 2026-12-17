# BasaltCore

[![ci](https://github.com/BS-O/Basalt/actions/workflows/ci.yml/badge.svg)](https://github.com/BS-O/Basalt/actions/workflows/ci.yml)

**玄武岩——地壳之下最坚实的那层石头。**

BasaltCore 是 **Basalt 系统的核心内核**：一个从裸机开始构建的自研 x86-64 内核（教学/研究项目）。它只是整个 Basalt 生态的地基——插件体系（BSPL v2）已经可用，内核本体保持小而坚实。

| | |
|---|---|
| 当前里程碑 | **M5.3**（v0.5.3）：中文字库与 TUI 中文化、五个 TUI 应用、`lang` 全局语言命令、**磁盘可引导安装器** |
| 引导 | Limine Boot Protocol（v12.10.0） |
| 语言 | C++17 子集（子系统层）+ C（硬件层）+ GNU as（入口桩 + 异常桩） |
| 运行 | WSL2 + QEMU。`ata w` 和安装器会写磁盘，指错目标会毁数据 |

## 快速开始

```bash
cd /mnt/d/Basalt     # WSL2 Debian
make && make iso     # 内核 ELF → 含示例插件的可引导 ISO
make run             # QEMU 窗口：启动日志 → bsh shell（键盘直接输入）
make check           # headless 冒烟：断言 COM1 出现启动日志
make check-shell     # 交互冒烟：Tab 补全 / Up 历史 / panic 转储
make check-line      # M3 行编辑：方向键/Home/End/Delete/Ctrl 快捷键
```

启动后你会看到初代 Linux 风格的启动横幅与逐行日志，随后进入 **bsh** shell：

```
KBasaltCore 0.3.0 (x86-64) - Limine Boot Protocol, base revision 3
Copyright (c) 2026 Basalt Project. booting...

fb0      : 1024x768 x 32 bpp, pitch 4096 - framebuffer console up
ttyS0    : COM1 16550, 115200 8N1 - debug/CI console
idt0     : 32 exception gates installed (IRQs still disabled)
mem      : 260544 KiB free, 65407 frames, dynamic bitmap 8176 B (hhdm +0xffff800000000000)
i8042    : PS/2 keyboard ok (polled)
plugins  : 1 plugin(s) detected: hello 0.2.0(api 2)
plugins  : init hello 0.2.0 (api 2)
hello    : plugin running, kernel BasaltCore 0.3.0
hello    : init done, 260544 KiB free
plugins  : 1/1 initialized ok

BasaltCore is ready. starting shell...

BasaltCore shell (bsh) v0.3.0
1 plugin(s) installed: hello
Type 'help' for commands.

basalt# plugins
1 plugin(s) installed:
  [0] hello 0.2.0  api 2  ok
```

shell 命令：`help` `ver` `clear` `echo` `meminfo` `plugins` `panic` `halt`。行编辑：Left/Right/Home/End/Delete、行中插入与退格、Ctrl+A/B/D/E/F/K/L/U/W、Ctrl+C 取消；Up/Down 历史（16 条）、Tab 补全命令名；framebuffer 彩色输出（串口保持纯文本）。

## 行编辑与键盘（M3）

- 光标可在命令中间移动，Backspace/Delete 在光标处生效，插入字符会把后半行右移；
- Home/End、Left/Right、Delete 直接来自 PS/2 的 0xE0 扩展键；Ctrl+A/E/B/F 提供同类操作；
- Ctrl+U 清空整行，Ctrl+K 删到行尾，Ctrl+W 删除前一个词，Ctrl+L 清屏并重绘，Ctrl+C 放弃当前行；
- 编辑容量按 framebuffer 列数计算（1024×768 下 119 字节），保证命令行不跨行；
- 键盘**仍是轮询**，没有启用 IRQ/PIC；异常仍由 IDT/panic 接管。

## 内核稳固化（M2）

- **IDT + panic**：32 个异常门；任何异常打印向量、通用寄存器、CR2/CR3、栈顶并停机，不再静默三重故障。`panic` 命令可用 `int $3` 自测。
- **动态 PMM**：位图大小由内存图决定，并在可用内存中选址；内核镜像、Limine module、位图自身和 0 页都被保留，不再可能被分配出去。
- 键盘仍为轮询（本次明确不启用 IRQ）；颜色只作用于 framebuffer，串口日志保持纯文本以便 CI grep。

## 插件体系（BSPL v2）

- **启动时**与 **shell 启动时**都会报告已安装的插件数量与名字；
- 没有任何插件时，会提示：*“search 'basalt plugin' on GitHub (github.com/BS-O/Basalt)”*；
- 插件是经 Limine `module_path` 装载的 `BSPL` 格式平铺二进制；v2 支持真正的可执行入口，内核在调用前把模块映射改为可执行，并传入只读内核服务表（kprintf / 帧分配 / 内存统计 / halt 等）；
- 示例 `hello 0.2.0` 由 `plugins/hello/` 构建，`tools/bplugin.py` 打包；
- 完整手册：**[docs/PLUGIN-GUIDE.md](https://github.com/BS-O/Basalt/blob/main/docs/PLUGIN-GUIDE.md)**（ABI、编译链接、打包、挂载、调试、CI）与 ADR-007；
- 未来计划：插件仓库索引、插件间调用 ABI、`basalt plugin install` 生态。

## 文档

- [AGENTS.md](https://github.com/BS-O/Basalt/blob/main/AGENTS.md) —— AI 编码工具入口（opencode/Pi/trae/zcode 等自动读取）
- [docs/AGENT-HANDBOOK.md](https://github.com/BS-O/Basalt/blob/main/docs/AGENT-HANDBOOK.md) —— 交接手册：完整背景、踩坑实录、路线图（后续开发者的主通道）
- [docs/PROJECT-GUIDE.md](https://github.com/BS-O/Basalt/blob/main/docs/PROJECT-GUIDE.md) —— 每个文件的用途与用法
- [docs/ARCHITECTURE.md](https://github.com/BS-O/Basalt/blob/main/docs/ARCHITECTURE.md) —— 分层架构与引导链路
- [docs/TASK-SPEC.md](https://github.com/BS-O/Basalt/blob/main/docs/TASK-SPEC.md) —— 任务书 v2（Limine 修订版）
- [docs/adr/](https://github.com/BS-O/Basalt/tree/main/docs/adr/) —— 决策记录 ADR-001~010
- 网站：<https://basalt.bsct.top/>（GitHub Pages）

## 许可与配额

内核代码 100% 自研；第三方仅 vendored 的 `limine.h`（BSD-2）与 Terminus 字模（OFL 1.1），合计 <2%，配额登记见 [third_party/README.md](https://github.com/BS-O/Basalt/blob/main/third_party/README.md)。
