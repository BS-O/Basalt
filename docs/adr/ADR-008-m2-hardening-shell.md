# ADR-008：M2 —— IDT/panic、动态 PMM 与 shell 体验合并

- 状态：已接受（2026-12-11，用户拍板把原建议的 M2「内核稳固化」与 M3「shell 体验」合并为一个 M2；并选择：只装 IDT、键盘仍轮询；panic 完整转储；颜色只上 framebuffer）
- 背景：M1 时代任何内核错误都是三重故障直接重启，没有可读的 panic；PMM 是 256 MiB 静态位图且不保留内核镜像/module；shell 无历史、无补全、无颜色。用户要求把这些一次性做成 M2。
- 决策：
  1. **IDT 只覆盖 32 个架构异常**，不重映射 PIC、不启用 IRQ；键盘保持 M1 的 `pause` 轮询。理由是本次目标是「出错能说话」与 shell 体验，而非中断子系统；不引入 IF 可避免 CI/QEMU 行为波动。IDT 门使用运行时读出的当前 CS 选择子，不复用硬编码 GDT 布局。
  2. **panic 完整转储**：向量名、错误码、通用寄存器、RIP/CS/RFLAGS/RSP/SS、CR2（#PF）/CR3、被中断栈顶 8 个字；随后 `cli; hlt`。加 `panicking` 守卫防止 panic 内再故障导致循环。新增 shell `panic` 命令执行 `int $3` 作为端到端自测。
  3. **PMM 改为动态位图**：按 memmap 的 max_paddr 计算大小，在可用内存中选一块不与保留区重叠的区域放置；随后把 0 页、内核镜像（`limine_executable_address_request` + 链接器 `__kernel_start/__kernel_end`）、所有 Limine module、位图自身标记为已用。`pmm_init()` 返回保留后的空闲 KiB。
  4. **shell 体验**：kbd 解析 0xE0 前缀（Up/Down/Left/Right/Home/End/Delete）；shell 增加 8 条历史（Up/Down 重绘）、命令名 Tab 补全（唯一补全 + 空格，多匹配列候选）、以及 fb 前景色。`fb_putc` 补上正确的 `\b` 光标左移（此前会把退格画成 `?`）。
  5. **颜色只作用于 framebuffer**：console 增加 `set_fg()`，串口 sink 忽略颜色，保持纯文本，确保 `make check` 的 grep 与 CI 日志不受 ESC 序列污染。
  6. **测试**：`make check` 保持无头启动断言；新增 `make check-shell`（`tools/m2-shell-test.sh`），通过 QEMU monitor sendkey 验证 Tab 补全、Up 历史、`panic` 的 #BP 转储与停机。
  7. 内核版本号升至 **0.2.0**。
  8. **ISA 基线固定为 `x86-64`**：Ubuntu CI 上的 GCC 默认目标更高，曾把 `0x80u >> col` 编译成 BMI2 的 `shrx`，在 QEMU 默认 CPU 上触发 #UD。`Makefile` 现显式传 `-march=x86-64 -mtune=generic`，并新增 `make check-isa` 断言 ELF 中不出现 BMI2 指令。
- 后果：
  - 现在任何异常都会留下可读转储；但键盘仍无中断，「按任意键」依然靠轮询。
  - 动态位图支持大内存，但 `<4 GiB` 之外的帧仍可能因位图/保留区处理不完善而需要 VMM 阶段的进一步验证。
  - 没有自己的 GDT/TSS；IDT 借用 Limine 的 CS 可用但不算完整加固，留待后续。
  - shell 历史/补全/颜色都是纯 C 实现，未引入任何新依赖，符合开源配额约束。
