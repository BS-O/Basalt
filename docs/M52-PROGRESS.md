# M5.2 进度记录（未完成，交接用）

> 记录时间：2026-12-14 · 状态：**ATA 驱动卡在 IDENTIFY 读取，安装器未开始**

## 已完成

| 项 | 状态 | 位置 |
|---|---|---|
| 用户决策 | ✅ | 安装器方案 B（真写 QEMU 虚拟盘）；目标盘 = RAM 盘 + QEMU 虚拟盘 |
| M5.1 收尾 | ✅ 已提交推送 | `0515c3f` / tag `M5.1` / release 带 ISO |
| Release 乱码修复 | ✅ M4/M5/M5.1 三个 release 正文已用 Python UTF-8 重写 | `tools/fix-release-notes.py` |
| ATA PIO 驱动骨架 | ⚠️ 能识别设备，但 IDENTIFY 数据读不全 | `arch/x86/block/ata.{h,c}` |
| `ata` shell 命令 | ✅ 可列出磁盘、诊断 | `kernel/shell/shell.c` |
| kprintf `%04x` 零填充 | ✅ | `kernel/lib/kprintf.cpp` |

## 卡点：IDENTIFY 读不全

**现象**：
```
ata: 1 drive(s) found
  [0] ch0drv0  model=' '  serial=''  0 sectors
      re-IDENTIFY failed: identify: DRQ lost mid-read
  read LBA0 failed: LBA beyond disk end
```

**已排除**：
- 求值顺序（`inb() | (inb() << 8)` 已拆成两条语句）—— 不是它
- QEMU 磁盘配置（`-hda`、`if=ide`、`-device ide-hd` 三种都一样）—— 不是它
- 磁盘镜像本身（16 MiB raw，MBR 签名 0x55AA 已写）

**当前判断**：
- word 0/1 能读到（`0x2040`/`0x1000`），说明 IDENTIFY 命令发出去了、设备也响应了
- 但读到第 32 个字之后 DRQ 就掉了
- 怀疑点按可能性排序：
  1. **`delay_400ns` 用 alt-status 端口读 4 次在 QEMU 上不够**，PIO 逐字传输太快/太慢导致 FIFO 状态错乱
  2. **读端口循环里缺 `inb(io + 7)` 状态校验**（标准做法是每读一个字前确认 BSY=0 且 DRQ=1，我只每 32 字查一次）
  3. QEMU 的 IDE 在 `-M pc` 下走的是不同的控制器（ich9 vs piix3），可能行为有差异

**下一步建议**（给接手的 agent）：
1. 先把 `identify()` 改成**严格逐字校验**版本：每读一个字前 `wait_drq`，读完 `delay_400ns`。虽然慢（256 次 polling），但能确定是时序问题还是别的
2. 若仍失败，抓 QEMU 的 `-d trace:ide_*` 日志看设备侧真实状态
3. 实在不行退回**方案 A（模拟落盘）**——安装器交互流程完全一样，只是最后不真写盘，工作量可以立刻收口

## 未开始

- TUI 控件层（焦点管理、列表、进度条、多视图）
- 蓝底白字安装向导（5 屏）
- `CONFIG_INSTALLER=y` 双 ISO 构建
- 端到端验证（QEMU 挂双盘 → 安装 → 从虚拟盘启动）

## 恢复工作的命令

```bash
wsl.exe -d Debian -- bash -c 'cd /mnt/d/Basalt && make iso && bash tools/ata-test.sh'
# 期望：model='QEMU HARDDISK'、sectors≈32768、read LBA0 ok
```
