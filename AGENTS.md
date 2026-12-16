# AGENTS.md — Basalt / BasaltCore

> **本文件是 AI 编码工具（opencode / Pi / trae / zcode / Codex 等）的自动入口。**
> 完整背景、30 条踩坑实录、路线图请读 **[docs/AGENT-HANDBOOK.md](docs/AGENT-HANDBOOK.md)**（也是网站页面 /AGENT-HANDBOOK/）。

## 这是什么

**BasaltCore** —— 自研 x86-64 内核（教学/研究），Limine 引导，C++17 子集 + C + GNU as。
当前里程碑 **M5.3**（v0.5.3）：动态位图 PMM、IDT + panic 转储、bsh shell v3（历史/Tab/颜色/行编辑/Ctrl 快捷键）、**真·全屏 TUI** + **中文字库（GB2312 7442 字形）** + **五个 TUI 应用**（top/fm/view/calc/settings，F1/F3~F7 切换）+ **`lang` 全局语言命令** + **磁盘可引导安装器**（内核内写 FAT16 + Limine）、ATA PIO 驱动、BSPL v2 插件机制、插件市场索引。
它是未来 **basalt 插件生态** 的内核核心。

> ⚠️ 历史提示：M5 的 `tui` 只是提示符换成 `tui# `，**不是文本界面**；M5.1 才把它做成真的 TUI（`kernel/tui/`）。读旧报告时注意这个区别。

## 30 秒上手（一切在 WSL Debian 里）

```bash
wsl.exe -d Debian -- bash -c 'cd /mnt/d/Basalt && make && make iso && make check'
# 通过标志：CHECK PASSED: boot log on COM1
wsl.exe -d Debian -- bash -c 'cd /mnt/d/Basalt && bash tools/check-all.sh'   # 全量回归（6 项）
wsl.exe -d Debian -- bash -c 'cd /mnt/d/Basalt && make run'                  # QEMU 窗口，键盘敲 bsh
wsl.exe -d Debian -- bash -c 'cd /mnt/d/Basalt && make img'                  # 磁盘镜像 build/basalt.img
```

## 检查矩阵

| 目标 | 覆盖 | 通过标志 |
|---|---|---|
| `make check` | 启动日志到 shell 横幅 | `CHECK PASSED: boot log on COM1` |
| `make check-isa` | 无 BMI2 等超基线指令 | `baseline x86-64 (no BMI2)` |
| `make check-shell` | Tab 补全、历史、panic 转储 | `M2 SHELL TEST PASSED` |
| `make check-line` | 行编辑、Ctrl 快捷键 | `M3 SHELL TEST PASSED` |
| `make check-tui` | 全屏 TUI：面板、状态栏、干净退出 | `M5.1 TUI TEST PASSED` |
| `make check-lang` | 全局语言命令 + TUI 交接 | `LANG TEST PASSED` |
| `bash tools/check-all.sh` | **以上全部** | `ALL CHECKS PASSED` |

## 十大坑（先读这个，能省你半天）

1. WSL 必须指定发行版：`wsl.exe -d Debian`（默认是 docker-desktop，无 bash）；
2. 复杂命令写成 `tools/*.sh` 脚本执行——PowerShell 双引号会先吞 `$()`，WSL 的 `/tmp` 会跨调用清空；
3. Windows PowerShell 5.1 把无 BOM 的 .ps1 按 ANSI 读——脚本里的中文正则会静默失效，正则只用 ASCII；
4. github.com 现在**可直连**（2026-12 起本地 SOCKS5 1080 代理已停用，`git -c http.proxy= push` 或直接 `git push` 即可）；jihulab.com 直连；若直连失败再试 `socks5h://127.0.0.1:1080`；
5. 内核必须高半区链接（`0xffffffff80000000`）+ `-mcmodel=kernel`；Limine 禁止不同权限段共享 4K 页；ISO 必须带 `limine-bios.sys`；
6. BSPL 插件头里的 name/version 是**模块内偏移**不是绝对地址（解引用前 `base + off`）；
7. IDT 已装但 **IRQ 仍关闭**——键盘继续 `pause` 轮询；异常会 panic 转储，不再静默三重故障；
8. 无本地 Jekyll（ruby 安装会挂起）——站点验证靠 Pages 构建后 HTTP 正则断言；
9. **token 永不落盘**：推送走 Windows 凭据管理器或一次性 URL 参数；对话里出现过的 token 一律视为已泄露，用后吊销；
10. 四类改动必须先问用户：引入开源组件、危险操作（真实磁盘/引导区/宿主机）、超出当前里程碑范围、arm64 实现。

## 协作契约

方案选项（附利弊与推荐）→ 用户拍板 → 实现 → **自动断言 + 截图验证** → 决策写入 `docs/adr/`。诚实报告失败与未验证项。

## 地图

| 内容 | 位置 |
|---|---|
| 完整交接手册（背景/挫折/路线图） | [docs/AGENT-HANDBOOK.md](docs/AGENT-HANDBOOK.md) |
| 逐文件详解（中/英） | docs/PROJECT-GUIDE.md · docs/PROJECT-GUIDE-EN.md |
| 插件开发手册（BSPL v2：ABI/打包/挂载/调试） | docs/PLUGIN-GUIDE.md |
| 架构设计 | docs/ARCHITECTURE.md |
| 任务书（Limine 修订版） | docs/TASK-SPEC.md |
| 决策记录 | docs/adr/ADR-001~008 |
| 开源配额登记 | third_party/README.md |
| 网站 | https://basalt.bsct.top/ （源码 = 本仓库 docs/） |
| 站点镜像仓（极狐，仅网站） | jihulab.com/BS-O/basalt ↔ 本地 D:\Basalt-site |
| **完整镜像（gitcode）** | gitcode.com/blocksoft/Basalt — 含全部代码 + tag，`git push gitcode main --tags` |
| **文档镜像（gitcode）** | gitcode.com/blocksoft/basalt-docs — 仅 docs/ 内容，国内可读 |
| EdgeOne 包 + 单文件版 | 本地 D:\Basalt-edgeone（不入 git） |
| 旧代码存档 | legacy/（不构建不入 git） |

> **gitcode 没有 Pages**（官方文档明确"Pages 暂未开发完毕"）。gitcode 上的两个仓只用于**代码/文档浏览镜像**，公开网站只有 GitHub Pages 一个。推送 gitcode 用 SSH：`ssh -i ~/.ssh/id_ed25519 git@gitcode.com`。
