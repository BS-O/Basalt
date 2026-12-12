# ADR-010：M3 —— 行编辑与键盘体验

- 状态：已接受（2026-12-12，用户拍板 M3 = 行编辑与键盘体验；键盘继续轮询，不改 IDT/PIC；插件生态顺延为 M4）
- 背景：M2.1 修好了 framebuffer 的背景擦除，Backspace 与历史重绘不再留残影，但 shell 仍只能删行尾、不能移动光标。键盘驱动虽然已经解析 0xE0 方向键，shell 只用了 Up/Down；Home/End/Delete/Left/Right 都未接入，Ctrl 也未解码。用户要求把 M3 做成真正的键盘/行编辑体验。
- 决策：
  1. **键盘层**：增加 Ctrl 按下/释放状态，把 Ctrl+字母翻译成 ASCII 控制码（Ctrl+A=1、Ctrl+C=3、Ctrl+D=4、Ctrl+E=5、Ctrl+K=11、Ctrl+L=12、Ctrl+U=21、Ctrl+W=23 等）；修正 Caps Lock 在按键释放时被清零的问题，并让 Shift 与 Caps Lock 按常规键盘语义互相抵消。**仍不启用 IRQ**。
  2. **行编辑器**：shell 内维护 `buf/len/pos/shown` 四个状态；插入、退格、Delete 都在光标处操作，只重绘受影响的尾部；Home/End 用退格/重打移动，历史与补全用整行重绘（`\r` + 提示符 + 行 + 空格 + 退格）。
  3. **单行约束**：编辑容量由 framebuffer 列数推导（1024×768 下为 119 字节），确保提示符与命令行不跨行；这样不需要 ANSI 光标寻址，串口日志也保持纯文本。
  4. **按键映射**：Left/Right/Home/End/Delete；Backspace/Delete 可在行中操作；Ctrl+A/B/D/E/F/K/L/U/W 分别对应行首/左移/删除/行尾/右移/删到行尾/清屏/清行/删词；Ctrl+C 取消当前行。Tab 仍只补命令名，历史扩到 16 条并支持“临时草稿”恢复。
  5. **测试**：新增 `tools/m3-shell-test.sh` 与 `make check-line`，通过 QEMU monitor 输入并断言多个命令输出，覆盖行中插入/退格、Home/End/Delete、Right、Ctrl+A/E/U/K/W/L/C、历史与 panic 路径。
  6. **版本**：升为 **0.3.0 / M3**；插件生态（模板仓、索引、安装体验）改为 M4 主线。
- 后果：
  - 行编辑限定在屏幕一行内；超长命令仍会被拒绝，不引入多行编辑或 ANSI 序列。
  - 没有 Ctrl+Left/Right 按词移动、没有多行命令、没有可配置键位；这些留待有 VMM/VFS 或更完整终端层之后再考虑。
  - 历史/补全的整行重绘会把 `\r` 与重绘文本写进串口日志，但日志仍是纯 ASCII、无颜色 ESC，CI 的 grep 不受影响。
  - 键盘仍是 ring 0 轮询；异常仍由 IDT/panic 接管，插件 ABI 未变。
