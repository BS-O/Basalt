---
layout: page
title: Basalt 插件开发指南（BSPL v2）
doc_theme: true
page_lang: zh
---

# Basalt 插件开发指南（BSPL v2）

> **写给谁**：想给 BasaltCore 写插件的人，以及要改插件加载器的内核贡献者。
> **前提**：你只需要 C 和一个能跑 `make` 的 WSL2 环境；不需要理解整颗内核。
> **状态**：BSPL v2 已实现并通过 `make check`——示例插件 `hello` 在启动时真正执行、调用内核服务、申请并释放一帧内存。

---

## 1. 一句话模型

**插件 = 一个被 Limine 当作 module 装进内存的平铺二进制（`.bpl`），开头 32 字节是头，后面是位置无关的代码，内核启动时调用它的入口函数并交给它一张内核服务表。**

没有动态链接器、没有 ELF 解析、没有符号表：内核只做三件事——校验头、把模块映射改成可执行、`call` 入口偏移。

```
            .bpl 文件
┌──────────────────────────────┐
│ bspl_header (32 B)           │  magic / api / init / name / version
├──────────────────────────────┤  全部是「模块内偏移」，不是地址
│ payload（位置无关代码+数据）  │  offset 32 起
├──────────────────────────────┤
│ "hello\0"                    │  name 指向这里
│ "0.2.0\0"                    │  version 指向这里
└──────────────────────────────┘
```

---

## 2. 30 秒跑通

```bash
# 在 WSL2 Debian 里
cd /mnt/d/Basalt
make && make iso        # 内核 + 示例插件 → build/basalt.iso
make run                # QEMU 窗口；启动日志里能看到 hello 插件
make check              # 无头冒烟，断言插件真的跑完了 init
```

`build/serial.log` 中应出现（已实测）：

```
plugins  : 1 plugin(s) detected: hello 0.2.0(api 2)
plugins  : init hello 0.2.0 (api 2)
hello    : plugin running, kernel BasaltCore 0.2.0
hello    : bspl api v2 (88-byte table), 260544 KiB usable
hello    : frame at 0xffff800000079000, rw check ok
hello    : init done, 260544 KiB free
plugins  : 1/1 initialized ok
```

进 shell 后敲 `plugins`：

```
1 plugin(s) installed:
  [0] hello 0.2.0  api 2  ok
```

---

## 3. 文件头：`struct bspl_header`

定义在 `kernel/plugins/bplugin.h`，**这是插件作者唯一需要 include 的内核头**。小端，32 字节：

| 偏移 | 大小 | 字段 | 含义 |
|---|---|---|---|
| 0 | 4 | `magic` | `0x4253504C`，即 ASCII `BSPL` |
| 4 | 4 | `api` | ABI 版本：`2` = 可执行代码；`1` = 旧版仅头（`init` 必须为 0） |
| 8 | 8 | `init` | 入口函数的**模块内偏移**；0 = 无入口 |
| 16 | 8 | `name` | 名字字符串的**模块内偏移** |
| 24 | 8 | `version` | 版本字符串的**模块内偏移** |

约束：

- 所有偏移都相对模块起点，**禁止写绝对地址**——Limine 把 module 放在哪，内核就在哪调用；
- `name` 必须 1..47 字节且 NUL 结尾，`version` 1..31 字节且 NUL 结尾，且完整落在模块内；
- `init` 若非 0，必须在 `[32, size)` 范围内；
- `api` 只接受 1 和 2；更高版本会被拒绝并打印原因（留给未来协商）。

> 历史坑：v1 曾把 `name` 当绝对地址解引用，打印插件名直接三重故障。现在所有偏移都先过边界检查。

---

## 4. 内核服务表：`struct bspl_api`

入口签名：

```c
typedef int (*bspl_init_fn)(const struct bspl_api *api);
```

返回 `0` 表示成功，非 0 表示失败（内核记录状态并继续启动，不会重启）。

| 字段 | 类型 | 说明 |
|---|---|---|
| `api_version` | `uint32_t` | 当前为 2 |
| `size` | `uint32_t` | 整个表的字节数（当前 88）。新内核只会在**尾部追加**字段并增大它 |
| `kernel_name` | `const char *` | `"BasaltCore"` |
| `kernel_version` | `const char *` | 例如 `"0.2.0"` |
| `kprintf` | `void (*)(const char *, ...)` | 与内核启动日志同一个格式化器：`%s %c %d %u %x %lx %%` |
| `putc` | `void (*)(char)` | 单字符输出（framebuffer + COM1） |
| `fb_clear` | `void (*)(void)` | 清屏；无 framebuffer 时安全返回 |
| `alloc_frame` | `void *(*)(void)` | 申请一个 4 KiB 物理帧，返回其 **HHDM 虚拟地址**；耗尽返回 0 |
| `free_frame` | `void (*)(void *)` | 归还 `alloc_frame` 返回的地址 |
| `usable_kib` | `uint64_t (*)(void)` | PMM 在保留内核/module/位图之后的**空闲**内存（KiB） |
| `total_frames` | `uint64_t (*)(void)` | 被位图管理的帧总数 |
| `halt` | `void (*)(void)` | 永久挂起 CPU（`cli; hlt`），仅用于终止性场景 |

约定：

- 表本身只读，生命周期等于内核运行期；
- 用字段前先看 `api_version` / `size`：旧内核的表更短；
- 单帧分配，**不要假设两次分配相邻**；连续多帧要等 VMM；
- 插件跑在 ring 0、内核栈上，拥有完整权限——见 §11。

---

## 5. 写一个插件

最小的 C 插件（实际文件见 `plugins/hello/hello.c`）：

```c
#include "plugins/bplugin.h"

__attribute__((section(".text.bspl_entry"), used))
int bspl_entry(const struct bspl_api *api)
{
    api->kprintf("demo     : running on %s %s\n",
                 api->kernel_name, api->kernel_version);

    void *frame = api->alloc_frame();
    if (!frame) return -1;

    volatile unsigned char *p = frame;
    p[0] = 0x5a;                    /* 验证 HHDM 映射可写 */
    int ok = (p[0] == 0x5a);
    api->free_frame(frame);
    return ok ? 0 : -2;
}
```

### 5.1 三条硬性约束

1. **位置无关**：用 `-fPIC` 编译，只用 RIP 相对寻址和通过 `api` 指针的间接调用；
2. **不引用任何外部符号**：没有 libc、没有内核符号、没有 `printf`；需要什么就通过 `api` 拿；
3. **不依赖 `.bss` / 绝对地址**：平铺二进制没有加载器来清零和重定位；全局只读常量放 `.rodata` 是安全的，可写全局会落在文件里（随模块一起装进来）但初值必须显式初始化。

### 5.2 链接脚本

`plugins/hello/plugin.ld` 把 payload 链接到地址 0，并把入口固定在最前面：

```
ENTRY(bspl_entry)
SECTIONS {
    . = 0;
    .text : { KEEP(*(.text.bspl_entry)) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    /DISCARD/ : { *(.eh_frame) *(.eh_frame_hdr) *(.comment) *(.note*) *(.rela.*) *(.rel.*) }
}
```

于是「入口在 payload 内偏移 0」恒成立，打包脚本只需把 `init` 写成 `32`（文件里 header 占 32 字节）。

### 5.3 必需的编译/链接参数

```
-freestanding -fno-builtin -fPIC -fno-stack-protector
-fno-asynchronous-unwind-tables -mno-red-zone
-mno-mmx -mno-sse -mno-80387 -mgeneral-regs-only
-Ikernel -O2 -std=gnu11
ld -nostdlib -T plugin.ld
objcopy -O binary
```

内核不允许 SSE、不使用红区，插件必须跟着守规矩，否则可能在中断/上下文边界处破坏状态（M2 的 IRQ 仍关闭，但不要养坏习惯）。

---

## 6. 打包：`tools/bplugin.py`

```bash
# 纯头插件（v1 兼容，init=0）
python3 tools/bplugin.py <name> <version> <out.bpl>

# 带可执行 payload 的 v2 插件
python3 tools/bplugin.py <name> <version> <out.bpl> <payload.bin>
```

脚本做四件事：写 32 字节头；`init = 32`（有 payload 时）；在 payload 之后追加 name/version；计算并回填两个字符串偏移。字符串区补齐到 64 字节边界。

Makefile 中示例插件的完整链路：

```
plugins/hello/hello.c
  → build/plugin-hello.o        (gcc, PIC)
  → build/plugin-hello.elf      (ld -T plugins/hello/plugin.ld)
  → build/plugin-hello.bin      (objcopy -O binary)
  → build/plugin-hello.bpl      (bplugin.py hello 0.2.0 ...)
```

---

## 7. 挂载与发现

```ini
# limine.conf
/BasaltCore (M2)
    protocol: limine
    path: boot():/boot/basalt.elf
    module_path: boot():/boot/plugins/hello.bpl
```

- 每个 `module_path` 装载一个文件；内核把**所有** module 依次当作候选插件扫描；
- ISO 里插件放在 `/boot/plugins/`（`make iso` 复制 `$(PLUGIN)` 到 `hello.bpl`）；
- 上限 `BSPL_MAX_PLUGINS = 16`；超出的会被拒绝并打印 `registry full`；
- 同名插件只接受第一个，后续打印 `duplicate plugin name`。

---

## 8. 加载流程与失败处理

```
plugins_init()
  for each Limine module:
      size >= 32? magic == 'BSPL'? api ∈ {1,2}?
      name/version 偏移在模块内且 NUL 结尾?
      名字未重复? 名额未满? init 偏移有效?
      → 登记（状态 REGISTERED）
      → 任一失败：打印 "plugins : skip <path> (<原因>)"
plugins_boot()
  for each plugin:
      init == 0            → 视为 OK（无可失败之处）
      否则 exec_map_range() 把模块映射改为可执行/可写
      调用 entry(&api)
      r == 0               → INIT_OK
      r != 0               → INIT_FAILED，打印返回值
```

拒绝原因一览（都出现在 `build/serial.log`）：

| 日志 | 含义 |
|---|---|
| `too small for a BSPL header` | 文件小于 32 字节 |
| `bad magic` | 不是 `BSPL` |
| `unsupported api` | `api` 不是 1 或 2 |
| `api 1 blob with init` | v1 头却带了入口（v1 不支持执行） |
| `name offset out of range` / `version offset out of range` | 偏移越界、为空或没有 NUL 结尾 |
| `duplicate plugin name` | 与已登记的插件重名 |
| `registry full` | 已有 16 个插件 |
| `init offset out of range` | 入口偏移不在模块内 |
| `module not fully mapped, init skipped` | 页表里模块范围没有完全映射，无法安全改权限 |

关键实现细节：Limine 在某些构建里把 HHDM 映射为 **NX**，所以加载器不假设「模块天然可执行」，而是用 `arch/x86/cpu/execmap.c` 遍历当前 CR3 的页表，清 NX、置 RW，再重载 CR3。4 KiB / 2 MiB / 1 GiB 三种叶级都处理。

---

## 9. `plugins` 命令

```
1 plugin(s) installed:
  [0] hello 0.2.0  api 2  ok
```

状态列：`ok` = init 成功或无 init；`init failed` = 入口返回非 0；`not initialized` = 尚未调用。末尾若发生过拒绝，会补一行 `(N module(s) rejected during scan; see the boot log)`。

0 插件时仍给出生态提示：

```
No plugins installed.
Hint: search 'basalt plugin' on GitHub (github.com/BS-O/Basalt) to find Basalt plugins.
```

---

## 10. 验证与调试

```bash
make check                                   # 断言 hello 真的跑完 init
grep -n "plugins\|hello" build/serial.log
```

崩溃排查：

1. 日志停在 `plugins : init X` 之后 → 插件入口内出错；M2 已装 IDT，异常会打印 panic 转储（向量/寄存器/CR2/CR3），先看转储再定位；
2. `make check` 失败时先看 `build/serial.log` 最后一行；
3. 怀疑页表问题：确认 blob 是否真的被 Limine 映射（`module_request.response` 非空），以及 `exec_map_range()` 返回值；
4. 怀疑重定位：用 `objdump -r build/plugin-hello.elf` 检查是否残留重定位项——应为空。手写/链接为绝对地址的程序会在 `call` 时跳到错误位置。

原则：**插件二进制里不出现任何 R_X86_64_64 / R_X86_64_32 之类的重定位**，只允许 PC 相对。

---

## 11. 安全模型（请认真读）

- 插件在 **ring 0、内核栈** 上运行，能读写任意内存、直接操作硬件；没有沙箱、没有 MMU 隔离、没有系统调用边界。
- M2 已装 IDT：插件触发异常会得到完整 panic 转储并停机，但不会恢复执行——内核仍然没有用户态隔离。
- 因此当前定位是「**可信的内核扩展**」，不是「下载即装的第三方应用」。真正隔离要等用户态 + syscall（远期）。
- 内核侧能做的只有：装载前校验头、限制数量、拒绝重复名、把 mount 交给构建期打包。不要把不可信二进制塞进 ISO。

---

## 12. 版本与兼容策略

| 情况 | 行为 |
|---|---|
| v1 插件（`api=1`, `init=0`） | 照常登记，视为初始化成功 |
| v2 插件（`api=2`） | 登记并调用入口 |
| `api > 2` | 拒绝，打印 `unsupported api` |
| 新内核新增服务字段 | 只在表尾追加，`size` 变大；旧插件看到旧 `size` 仍可用 |
| 新内核改变既有字段顺序/语义 | 不允许；只能 bump `api` |

写插件时的建议：

```c
if (api->api_version < 2) return -1;          /* 需要 v2 服务 */
if (api->size < offsetof(struct bspl_api, halt) + sizeof(api->halt))
    return -1;                                 /* 老内核没有这个字段 */
```

---

## 13. 已知限制 / 下一步

- 无卸载、无热插拔、无文件系统装载（等 VFS/FAT）；
- 单帧分配；无连续内存、无 VMM 窗口 API；
- 无插件间调用、无符号解析、无权限校验；
- 无签名/校验和；插件来源完全依赖镜像构建者；
- 建议方向：插件模板仓（GitHub template）+ 索引页、`basalt plugin` 构建期打包命令、插件 ID 与依赖声明。

---

## 14. 文件索引

| 路径 | 作用 |
|---|---|
| `kernel/plugins/bplugin.h` | **公开 ABI**：头结构、服务表、入口类型、常量 |
| `kernel/plugins/plugins.h` | 注册表接口：`plugins_init/boot`、查询函数 |
| `kernel/plugins/plugins.c` | 扫描、校验、登记、构建服务表、调用入口 |
| `kernel/plugins/plugins_bridge.cpp` | console/halt 的 C++ → C 薄桥 |
| `arch/x86/cpu/execmap.c/.h` | 遍历页表把模块范围改为可执行 |
| `plugins/hello/hello.c` | 示例插件源码 |
| `plugins/hello/plugin.ld` | 插件链接脚本（链接到 0、入口置首） |
| `tools/bplugin.py` | `.bpl` 打包器（头 + payload + 字符串） |
| `Makefile` | 插件编译/链接/打包/复制进 ISO 的规则 |
| `limine.conf` | `module_path` 挂载点 |
| `docs/adr/ADR-007-bspl-v2.md` | 本次决策记录 |
