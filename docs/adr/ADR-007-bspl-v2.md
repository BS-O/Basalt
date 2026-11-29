# ADR-007：BSPL v2 —— 可执行插件与内核服务表

- 状态：已接受（2026-11-29，用户拍板「BSPL v2 + 服务表 + 示例 + 文档」，服务表取「最大权限」）
- 背景：M1 的 BSPL v1 只做「扫描 + 登记」，`init` 恒为 0（无 PIC/重定位处理），插件实际上不能执行任何代码；手册 §7.3 把「插件真 init + 内核服务表」列为生态起点。用户批准在 M1 范围内补上这一层，并新增专用文档。
- 决策：
  1. **保留 32 字节头布局**，`api` 由 1 升到 2；v1 头（`init` 必须为 0）继续接受，`api > 2` 明确拒绝。
  2. **偏移语义不变**：`init/name/version` 全部为模块内偏移；新增完整的边界与 NUL 终止校验，`name ≤ 47`、`version ≤ 31`、`init ∈ [32, size)`。
  3. **可执行映射由内核显式建立**：新增 `arch/x86/cpu/execmap.c`，遍历当前 CR3 的 4 KiB/2 MiB/1 GiB 页表项，对模块范围清 NX、置 RW 后重载 CR3，不假设 Limine 的 HHDM 可执行。
  4. **新增只读内核服务表 `struct bspl_api`**（C ABI，按「最大权限」给全）：版本/表长、内核名与版本、`kprintf/putc/fb_clear`、`alloc_frame/free_frame`、`usable_kib/total_frames`、`halt`。未来只在表尾追加字段并增大 `size`，不重排。
  5. **注册表加固**：上限 16、拒绝重名、拒绝原因逐条打印到启动日志；新增 `plugin_version/plugin_api/plugin_state/plugins_skipped` 查询，`plugins` 命令展示版本、api 与状态。
  6. **示例插件真实运行**：`plugins/hello/hello.c` 用 PIC 编译、链接到 0、`objcopy` 成平铺二进制，再由 `tools/bplugin.py` 加头；启动时打印环境、申请一帧、做读写检查并释放。
  7. **构建链固定**：`make iso` 负责编译/链接/打包/复制插件；`make check` 新增对 `hello    : init done` 的断言，CI 因此覆盖 v2 全链路。
- 后果：
  - 插件成为可信的内核扩展，能真正执行代码并调用内核服务；代价是插件 bug 可直接破坏内核（ring 0、无沙箱、M1 无 IDT），安全模型已写入 `docs/PLUGIN-GUIDE.md` §11。
  - 平铺二进制没有加载器：插件必须位置无关、不得残留绝对重定位、不依赖 `.bss` 清零；这些约束由链接脚本与文档固定下来。
  - v1 blob 与旧工具调用方式保持兼容；`bplugin.py` 第 5 个参数（payload）为可选。
  - 后续工作（插件模板仓、索引页、VFS 装载、插件间 ABI）仍按里程碑逐项走「方案 → 拍板 → 实现 → 验证」。
