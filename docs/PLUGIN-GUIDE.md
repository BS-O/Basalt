---
layout: page
title: Basalt 插件开发手册（BSPL v2）
doc_theme: true
page_lang: zh
---

# Basalt 插件开发手册（BSPL v2）

> **读者**：想给 BasaltCore 写插件的人，以及维护插件加载器的内核贡献者。
> **基线**：BasaltCore 0.3.0（M3）、BSPL API v2、88 字节服务表。文中数值取自 256 MiB QEMU 实例，实际会随内存与构建变化。
> **验证**：手册里的两个完整示例 `demo`、`membar` 都已按文中编译/打包步骤构建，并与 `hello` 一起实际装入 ISO 启动，日志为 `3/3 initialized ok`。

---

## 1. 一分钟理解插件

**插件 = 一个被 Limine 当作 module 装进内存的平铺二进制（`.bpl`）。开头 32 字节是头，后面是位置无关的代码；内核在启动时校验头、把模块页改为可执行，然后调用入口并交给它一张内核服务表。**

没有 ELF 解析、没有动态链接器、没有符号表、没有重定位、没有卸载。内核只做四件事：

```
limine.conf  module_path
        │
        ▼
Limine 把 .bpl 放进 HHDM（高半区直接映射）
        │
        ▼
plugins_init()  扫描所有 module，校验 32 字节头
        │
        ▼
plugins_boot()  exec_map_range(base, size)  → 清 NX、置 RW、重载 CR3
        │
        ▼
call base + init(api)  → 返回 0 成功，非 0 记录失败
```

和常规内核模块对比：

| | Linux `.ko` / 常规 ELF 模块 | Basalt `.bpl` |
|---|---|---|
| 容器格式 | ELF + 重定位 + 符号表 | 32 字节头 + 平铺机器码 |
| 加载器 | 内核模块加载器、符号解析 | 头校验 + 页权限修改 |
| 依赖 | 内核导出符号、`insmod` | 只有 `struct bspl_api` |
| 卸载 | 支持 | **不支持** |
| 隔离 | 内核态，但有无符号/版本校验 | 内核态，无沙箱、无可信签名 |

定位很明确：**可信的内核扩展**，不是“下载即装”的应用。原因见 §15。

---

## 2. 60 秒跑通

在 WSL2 Debian 中：

```bash
cd /mnt/d/Basalt
make && make iso
make check          # 无头启动 + 断言 hello 插件真的跑完 init
make run            # 打开 QEMU 窗口，进入 bsh
```

`make check` 通过时会打印：

```
CHECK PASSED: M2 boot log on COM1
```

串口日志（`build/serial.log`）中与插件相关的部分：

```
plugins  : 1 plugin(s) detected: hello 0.2.0(api 2)
plugins  : init hello 0.2.0 (api 2)
hello    : plugin running, kernel BasaltCore 0.3.0
hello    : bspl api v2 (88-byte table), 260424 KiB usable
hello    : frame at 0xffff80000007b000, rw check ok
hello    : init done, 260424 KiB free
plugins  : 1/1 initialized ok
```

启动完成后进入 `bsh`，敲 `plugins`：

```
1 plugin(s) installed:
  [0] hello 0.2.0  api 2  ok
```

到这里你已经看到插件系统的完整闭环：**发现 → 校验 → 映射 → 调用 → 状态展示**。

---

## 3. 开发环境与仓库布局

### 3.1 环境

沿用内核的 WSL2 Debian（ADR-005）：

```bash
sudo apt install build-essential xorriso qemu-system-x86 python3
```

不需要交叉编译器：插件和内核同为 x86-64 裸机代码，用宿主 GCC 即可。插件不能链接宿主 libc，编译参数见 §9。

### 3.2 相关文件

| 路径 | 作用 |
|---|---|
| `kernel/plugins/bplugin.h` | **公开 ABI**：头结构、服务表、入口类型、常量。插件唯一需要 include 的内核头 |
| `kernel/plugins/plugins.c` | 扫描 Limine module、校验、登记、构建服务表、调用入口 |
| `kernel/plugins/plugins.h` | 注册表接口与生命周期状态 |
| `kernel/plugins/plugins_bridge.cpp` | `putc` / `fb_clear` / `halt` 的 C++ → C 薄桥 |
| `arch/x86/cpu/execmap.c` | 遍历页表，把模块范围改成可执行/可写 |
| `plugins/hello/hello.c` | 官方示例插件 |
| `plugins/hello/plugin.ld` | 插件链接脚本：链接到 0、入口置首 |
| `tools/bplugin.py` | `.bpl` 打包器：头 + payload + 字符串 |
| `limine.conf` | `module_path` 挂载点 |
| `Makefile` | 编译、链接、`objcopy`、打包、复制进 ISO 的完整链路 |

---

## 4. 从零写第一个插件

下面这个 `demo` 与仓库里的 `hello` 等价，但更短，适合当模板。完整文件已实际构建并加载验证。

### 4.1 建目录

```bash
mkdir -p plugins/demo
cp plugins/hello/plugin.ld plugins/demo/plugin.ld
```

### 4.2 写源码

`plugins/demo/demo.c`：

```c
#include "plugins/bplugin.h"

__attribute__((section(".text.bspl_entry"), used))
int bspl_entry(const struct bspl_api *api)
{
    if (api == 0 || api->api_version < 2)
        return -1;

    api->kprintf("demo     : hello from a plugin, kernel %s %s\n",
                 api->kernel_name, api->kernel_version);

    void *frame = api->alloc_frame();
    if (frame == 0)
        return -2;

    volatile unsigned char *p = (volatile unsigned char *)frame;
    p[0] = 0x5a;
    p[4095] = 0xa5;
    int ok = (p[0] == 0x5a && p[4095] == 0xa5);
    api->free_frame(frame);

    api->kprintf("demo     : frame %lx rw %s\n",
                 (unsigned long long)(uintptr_t)frame, ok ? "ok" : "FAILED");
    return ok ? 0 : -3;
}
```

要点：

- 入口必须叫 `bspl_entry`（链接脚本用 `ENTRY` 指定），并放进 `.text.bspl_entry`；
- `__attribute__((used))` 防止 `-O2` 把它当死代码删掉；
- 返回 `0` 表示成功；负数会被内核原样打印在日志里。

### 4.3 手动构建（不依赖 Makefile，先确认工具链）

在仓库根目录执行：

```bash
gcc -ffreestanding -fno-builtin -fPIC -fno-stack-protector \
    -fno-asynchronous-unwind-tables -mno-red-zone \
    -mno-mmx -mno-sse -mno-80387 -mgeneral-regs-only \
    -march=x86-64 -mtune=generic -Ikernel -O2 -g -std=gnu11 \
    -c plugins/demo/demo.c -o build/plugin-demo.o

ld -nostdlib -T plugins/demo/plugin.ld \
    -o build/plugin-demo.elf build/plugin-demo.o

objcopy -O binary build/plugin-demo.elf build/plugin-demo.bin

python3 tools/bplugin.py demo 0.1.0 build/plugin-demo.bpl build/plugin-demo.bin
```

### 4.4 检查产物

```bash
# 不应有任何重定位项（只允许 PC 相对寻址）
objdump -r build/plugin-demo.elf

# 入口应在 payload 偏移 0
objdump -d build/plugin-demo.elf | head -20

# 头 32 字节：magic 'BSPL'、api=2、init=0x20、name/version 偏移
od -A x -t x1z -N 48 build/plugin-demo.bpl
```

期望头部长这样（`4c 50 53 42` 即小端 `BSPL`；具体偏移随 payload 大小变化）：

```
000000 4c 50 53 42 02 00 00 00 20 00 00 00 00 00 00 00  >LPSB.... .......<
000010 3c 01 00 00 00 00 00 00 41 01 00 00 00 00 00 00  ><.......A.......<
```

- `init = 0x20`：header 占 32 字节，payload 从 32 开始；
- `name = 0x13c`、`version = 0x141`：相对模块起点的字符串偏移，由打包器计算。

### 4.5 挂进镜像

**第一步：把插件接入 Makefile。** 当前 Makefile 的插件规则以 `hello` 为单一示例；新增插件时复制同一套规则：

```make
DEMO_SRC := plugins/demo/demo.c
DEMO_OBJ := build/plugin-demo.o
DEMO_ELF := build/plugin-demo.elf
DEMO_BIN := build/plugin-demo.bin
DEMO_BPL := build/plugin-demo.bpl

$(DEMO_OBJ): $(DEMO_SRC) kernel/plugins/bplugin.h | $(BUILD)
	$(CC) $(PLUGIN_CFLAGS) -c $< -o $@

$(DEMO_ELF): $(DEMO_OBJ) plugins/demo/plugin.ld
	$(LD) -nostdlib -T plugins/demo/plugin.ld -o $@ $(DEMO_OBJ)

$(DEMO_BIN): $(DEMO_ELF)
	objcopy -O binary $< $@

$(DEMO_BPL): $(DEMO_BIN) tools/bplugin.py
	python3 tools/bplugin.py demo 0.1.0 $@ $(DEMO_BIN)
```

然后把 `$(DEMO_BPL)` 加进 ISO 依赖，并在 ISO 规则里复制文件：

```make
$(ISO): $(KERNEL) $(LIMINE) limine.conf $(PLUGIN) $(DEMO_BPL)
	# ... 原有命令不变 ...
	cp $(DEMO_BPL) $(ISOROOT)/boot/plugins/demo.bpl
```

**第二步：在 `limine.conf` 里挂载。** 一个 `module_path` 对应一个模块，可以重复：

```ini
/BasaltCore (M2)
    protocol: limine
    path: boot():/boot/basalt.elf
    module_path: boot():/boot/plugins/hello.bpl
    module_path: boot():/boot/plugins/demo.bpl
    resolution: 1024x768x32
```

> 注意：每个 module 都会被当作候选插件扫描。不要把非 BSPL 文件塞进 `module_path`，否则启动日志会出现 `bad magic`。

### 4.6 构建并验证

```bash
make iso
make check
grep -E "plugins|demo" build/serial.log
```

期望看到：

```
plugins  : 2 plugin(s) detected: hello 0.2.0(api 2) demo 0.1.0(api 2)
plugins  : init hello 0.2.0 (api 2)
...
plugins  : init demo 0.1.0 (api 2)
demo     : hello from a plugin, kernel BasaltCore 0.3.0
demo     : frame ffff80000007b000 rw ok
plugins  : 2/2 initialized ok
```

插件的执行顺序与 `module_path` 顺序一致。`plugins` 命令会显示每个插件的名字、版本、API 与状态。（上面的数量是示例；实际取决于你挂载了几个插件。）

---

## 5. 官方示例 `hello` 做了什么

`plugins/hello/hello.c` 是最小但完整的回归测试：

1. 打印内核名/版本，确认服务表指针有效；
2. 打印 `api_version` 与 `size`，确认 ABI 版本；
3. 调 `usable_kib()` 读空闲内存；
4. `alloc_frame()` 申请一页，在首字节写 `0x5a`、末字节写 `0xa5`，验证 HHDM 映射可写；
5. `free_frame()` 归还，再次打印空闲内存；
6. 任何一步失败返回非 0，内核记录 `init failed`，但不会阻止后续插件。

它是 CI 的“活体断言”：只要 `make check` 能看到 `hello : init done`，就说明 module 装载、头解析、页权限、PMM 分配、服务表传递这一整条链路没有断。

---

## 6. 第二个完整示例：`membar`

这个例子演示**版本协商**和**逐字符输出**，会画一条内存占用条。源码已按文中步骤验证加载。

```c
#include "plugins/bplugin.h"
#include <stddef.h>

#define BAR 32

__attribute__((section(".text.bspl_entry"), used))
int bspl_entry(const struct bspl_api *api)
{
    if (api == 0 || api->api_version < 2)
        return -1;
    if (api->size < offsetof(struct bspl_api, total_frames) +
                       sizeof(api->total_frames))
        return -2;

    uint64_t total = api->total_frames();
    uint64_t free_frames = api->usable_kib() / 4;
    uint64_t used = (total > free_frames) ? total - free_frames : 0;
    unsigned pct = total ? (unsigned)(used * 100 / total) : 0;
    unsigned fill = total ? (unsigned)(used * BAR / total) : 0;

    api->kprintf("membar   : %lu/%lu frames used (%u%%)\n",
                 (unsigned long long)used,
                 (unsigned long long)total, pct);
    api->kprintf("membar   : [");
    for (unsigned i = 0; i < BAR; i++)
        api->putc(i < fill ? '#' : '.');
    api->kprintf("]\n");
    return 0;
}
```

构建方式与 `demo` 完全相同，只改名字与版本：

```bash
python3 tools/bplugin.py membar 0.1.0 build/plugin-membar.bpl build/plugin-membar.bin
```

实际启动日志（与 `hello`、`demo` 三个插件共存时）：

```
plugins  : 3 plugin(s) detected: hello 0.2.0(api 2) demo 0.1.0(api 2) membar 0.1.0(api 2)
...
membar   : 275/65402 frames used (0%)
membar   : [................................]
plugins  : 3/3 initialized ok
```

`used` 不是 0，因为 PMM 在启动时已经保留了内核镜像、Limine module、位图自身和 0 页。

---

## 7. `.bpl` 文件格式

### 7.1 字节布局

```
偏移        内容
0x00         struct bspl_header（32 字节，小端）
0x20         payload（可选，位置无关代码 + 只读数据）
...          name 字符串（NUL 结尾）
...          version 字符串（NUL 结尾）
...          0 填充到 64 字节边界
```

`tools/bplugin.py` 的行为：

1. 写 32 字节头；
2. 有 payload 时 `init = 0x20`，否则 `init = 0`；
3. payload 之后追加 `name\0`、`version\0`；
4. 回填两个字符串的模块内偏移；
5. 把字符串区补零到 64 字节边界。

### 7.2 头结构

```c
struct bspl_header {
    uint32_t magic;     /* off 0  : 0x4253504C = 'BSPL' */
    uint32_t api;       /* off 4  : 1 或 2 */
    uint64_t init;      /* off 8  : 入口的模块内偏移，0 = 无入口 */
    uint64_t name;      /* off 16 : 名字字符串的模块内偏移 */
    uint64_t version;   /* off 24 : 版本字符串的模块内偏移 */
};
```

| 字段 | 约束 |
|---|---|
| `magic` | 必须为 `0x4253504C` |
| `api` | 只接受 `1`、`2`；更高版本拒绝（留给未来协商） |
| `init` | `0` 或 `[32, size)`；`api=1` 时必须为 0 |
| `name` | 1..47 字节、NUL 结尾、完整落在模块内 |
| `version` | 1..31 字节、NUL 结尾、完整落在模块内 |

**所有偏移都是模块内偏移，不是地址。** 这是 BSPL 与 ELF 最大的区别：Limine 把模块放在哪，代码就在哪执行，不需要重定位。

> 历史坑：v1 曾把 `name` 当绝对地址解引用，打印插件名直接三重故障。现在所有偏移先过边界检查。

字符串建议用 ASCII（`bplugin.py` 按 ASCII 编码），名字推荐 `[a-z0-9_-]`，版本推荐语义化版本 `1.2.3`。

---

## 8. 内核服务表：`struct bspl_api`

入口签名：

```c
typedef int (*bspl_init_fn)(const struct bspl_api *api);
```

当前表长 **88 字节**：

```c
struct bspl_api {
    uint32_t api_version;   /* 0  : == 2 */
    uint32_t size;          /* 4  : sizeof(struct bspl_api) */
    const char *kernel_name;    /* 8  */
    const char *kernel_version; /* 16 */
    void (*kprintf)(const char *fmt, ...); /* 24 */
    void (*putc)(char c);                  /* 32 */
    void (*fb_clear)(void);                /* 40 */
    void *(*alloc_frame)(void);            /* 48 */
    void (*free_frame)(void *frame);       /* 56 */
    uint64_t (*usable_kib)(void);          /* 64 */
    uint64_t (*total_frames)(void);        /* 72 */
    void (*halt)(void);                    /* 80 */
};
```

### 8.1 字段语义

| 字段 | 说明 |
|---|---|
| `api_version` | 当前 `2` |
| `size` | 表字节数。新内核只在**尾部追加**字段并增大它，不重排 |
| `kernel_name` | `"BasaltCore"` |
| `kernel_version` | 例如 `"0.3.0"` |
| `kprintf` | 内核日志格式化器，输出到 framebuffer + COM1；格式子集见 §8.2 |
| `putc` | 单字符输出；`'\n'` 在串口侧展开为 CRLF |
| `fb_clear` | 清 framebuffer；无 framebuffer 时安全返回，不影响串口 |
| `alloc_frame` | 分配一个 4 KiB 物理帧，返回 **HHDM 虚拟地址**；耗尽返回 0 |
| `free_frame` | 归还 `alloc_frame` 返回的地址；传 0 是空操作，其他非法值会破坏位图 |
| `usable_kib` | PMM 在保留内核/module/位图之后的**空闲** KiB |
| `total_frames` | 位图管理的帧总数（含保留帧） |
| `halt` | `cli; hlt` 永久停机，仅用于终止性场景 |

约定：

- 表在插件运行期间一直有效，指针可以缓存；但当前 ABI **没有回调/事件机制**，`init` 返回后插件不会再被调用；
- 表按 contract 只读，不要写它；
- 用字段前先查 `api_version` / `size`，见 §8.4；
- 单帧分配，**不要假设两次分配相邻**；连续多帧要等 VMM。

### 8.2 `kprintf` 支持的格式

只支持这个子集：

| 格式 | 含义 |
|---|---|
| `%c` | 单个字符 |
| `%s` | NUL 结尾字符串；NULL 打印 `(null)` |
| `%d` | 有符号十进制 |
| `%u` | 无符号十进制 |
| `%x` | 小写十六进制 |
| `%%` | 字面 `%` |

可选的单个 `l` 会被吃掉，例如 `%ld`、`%lu`、`%lx`。**不支持** `%llu`、`%p`、`%zu`、宽度、精度、补零、`+`、`#`、浮点。所有整数参数按 64 位读取，建议显式转换：

```c
api->kprintf("count=%lu addr=%lx\n",
             (unsigned long long)count,
             (unsigned long long)(uintptr_t)ptr);
```

### 8.3 调用约定与运行环境

- x86-64 System V C ABI，`api` 在 `RDI`，返回值在 `EAX`；
- 运行在 **ring 0、内核启动栈**上（整颗内核的启动栈只有 16 KiB，插件与内核共用）；
- M2 **不启用硬件中断**（IF=0）；不要 `sti`，否则会打破键盘轮询与内核假设；
- 不允许 SSE/MMX/x87：编译参数已带 `-mno-sse -mno-mmx -mno-80387 -mgeneral-regs-only`；
- 不允许红区：`-mno-red-zone`；
- 不链接 libc/libgcc，不引用任何内核符号；
- 不允许绝对重定位：只用 RIP 相对寻址和通过 `api` 的间接调用；
- 入口应尽快返回：它阻塞启动流程，死循环会让系统永远到不了 shell。

### 8.4 版本协商

新内核只会在表尾追加字段。需要较新字段时：

```c
if (api == 0 || api->api_version < 2)
    return -1;                                  /* 需要 v2 服务 */

if (api->size < offsetof(struct bspl_api, total_frames) +
                   sizeof(api->total_frames))
    return -2;                                  /* 老内核没有这个字段 */
```

不要用“结构体总大小”硬编码判断；用 `offsetof + sizeof` 表达你真正需要的最后一个字段。

---

## 9. 编译、链接与打包

### 9.1 每个参数为什么存在

| 参数 | 原因 |
|---|---|
| `-ffreestanding` | 不假设有宿主 C 运行时 |
| `-fno-builtin` | 防止 GCC 把循环变成对 `memcpy`/`memset` 的调用 |
| `-fPIC` | 只生成位置无关代码，禁止绝对地址 |
| `-fno-stack-protector` | 没有 `__stack_chk_fail` 可链接 |
| `-fno-asynchronous-unwind-tables` | 不需要 `.eh_frame`，平铺二进制里也没人去解析 |
| `-mno-red-zone` | 中断/异常随时可能使用红区下方空间（即使当前 IF=0，也别养坏习惯） |
| `-mno-mmx -mno-sse -mno-80387` | 内核不保存 FPU/SIMD 状态 |
| `-mgeneral-regs-only` | 禁止编译器使用向量寄存器传参 |
| `-march=x86-64 -mtune=generic` | 固定 ISA 基线，避免发行版 GCC 默认生成 BMI2（`shrx` 曾在 QEMU 默认 CPU 上触发 `#UD`） |
| `-Ikernel` | 让 `#include "plugins/bplugin.h"` 生效 |
| `-O2 -g` | 优化 + 保留调试信息（`.bpl` 本身不带调试信息，调试看 ELF） |
| `-std=gnu11` | 与内核 C 侧一致 |

链接与打包：

```bash
ld -nostdlib -T plugins/demo/plugin.ld -o build/plugin-demo.elf build/plugin-demo.o
objcopy -O binary build/plugin-demo.elf build/plugin-demo.bin
python3 tools/bplugin.py demo 0.1.0 build/plugin-demo.bpl build/plugin-demo.bin
```

### 9.2 链接脚本

```ld
ENTRY(bspl_entry)
SECTIONS
{
    . = 0;
    .text : {
        KEEP(*(.text.bspl_entry))
        *(.text .text.*)
    }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.*) }
    /DISCARD/ : {
        *(.eh_frame) *(.eh_frame_hdr) *(.comment) *(.note*)
        *(.rela.*) *(.rel.*)
    }
}
```

- 链接地址为 0：payload 的第一条指令就在偏移 0；
- `KEEP(*(.text.bspl_entry))` 保证入口排在 payload 最前，因此 `.bpl` 里 `init = 32` 恒定；
- `.rodata` 可以放只读常量；
- `.data` 中**显式初始化**的全局变量会随文件装进内存，可以用；
- `.bss`（未初始化或显式初始化为 0 的全局）是 `NOBITS`，`objcopy -O binary` 不会写进文件，**不要依赖**；
- 丢弃 `.eh_frame`、`.comment`、`.note*`、`.rela.*`，保持 blob 干净且无重定位。

### 9.3 为什么不能有重定位

内核不做重定位，只把文件原样映射后 `call base + init`。任何 `R_X86_64_64`/`R_X86_64_32` 都会让代码里留下“按链接地址 0 算出来的绝对地址”，运行时必然指错。检查：

```bash
objdump -r build/plugin-demo.elf     # 应为空
readelf -r build/plugin-demo.elf     # 应无 .rela.text/.rela.data
```

### 9.4 没有编译器运行时

插件不能链接 `libgcc`，所以避免需要运行时辅助的构造：

- 128 位除法、软件浮点、`__builtin_memcpy` 的大对象拷贝可能生成外部调用；
- 不要用可变长数组（VLA）和大型栈对象；
- 需要内存拷贝就自己写循环，编译器通常能内联。

---

## 10. 挂载、发现与加载流程

### 10.1 挂载点

```ini
module_path: boot():/boot/plugins/demo.bpl
```

- 每个 `module_path` 装载一个文件，重复多行即可挂多个插件；
- ISO 内路径由 `make iso` 决定：当前放在 `/boot/plugins/`；
- 上限 `BSPL_MAX_PLUGINS = 16`，超出的报 `registry full`；
- 同名插件只接受第一个，后续报 `duplicate plugin name`；
- 插件按 Limine module 顺序初始化，也就是 `limine.conf` 中的顺序。

### 10.2 扫描与校验顺序

`plugins_init()` 对每个 module 依次检查：

```
size >= 32 ?
magic == 'BSPL' ?
api ∈ {1, 2} ?
api == 1 时 init == 0 ?
name 偏移在模块内、1..47 字节、NUL 结尾 ?
version 偏移在模块内、1..31 字节、NUL 结尾 ?
名字未重复 ?
注册表未满 ?
init == 0 或 [32, size) ?
```

任一步失败：打印 `plugins : skip <path> (<原因>)`，继续扫描下一个 module，不阻止启动。

### 10.3 初始化

`plugins_boot()`：

1. `init == 0`：直接标记 `INIT_OK`（header-only 插件没有可失败之处）；
2. `exec_map_range(base, size)`：遍历当前 CR3 的页表，把模块覆盖的页清 NX、置 RW，然后重载 CR3 刷新 TLB；4 KiB / 2 MiB / 1 GiB 三种叶级都处理；
3. 打印 `plugins : init <name> <version> (api N)`；
4. `call base + init(&api)`；
5. 返回 0 → `INIT_OK`；非 0 → 打印 `plugins : <name> - init returned <r>`，状态 `INIT_FAILED`。

`exec_map_range` 失败（模块范围没有完全映射）时打印：

```
plugins  : <name> - module not fully mapped, init skipped
```

### 10.4 失败日志对照

| 日志 | 含义 |
|---|---|
| `too small for a BSPL header` | 文件小于 32 字节 |
| `bad magic` | 不是 `BSPL`，或文件被截断 |
| `unsupported api` | `api` 不是 1 或 2 |
| `api 1 blob with init` | v1 头却带了入口（v1 不支持执行） |
| `name offset out of range` | 名字偏移越界、为空或没有 NUL 结尾 |
| `version offset out of range` | 版本偏移越界、为空或没有 NUL 结尾 |
| `duplicate plugin name` | 与已登记的插件重名 |
| `registry full` | 已有 16 个插件 |
| `init offset out of range` | 入口偏移不在 `[32, size)` |
| `module not fully mapped, init skipped` | 页表未完全映射，无法安全改权限 |
| `init returned <n>` | 入口返回非 0 |

状态值（`plugins` 命令展示）：

- `0` `not initialized`：已登记，尚未调用；
- `1` `ok`：init 成功，或没有 init；
- `-1` `init failed`：入口返回非 0，或映射失败。

---

## 11. 内存模型

### 11.1 HHDM 是什么

Limine 把所有物理内存映射到高半区的一个固定偏移（HHDM，Higher Half Direct Map）：

```
虚拟地址 = HHDM 偏移 + 物理地址
```

当前启动日志会打印偏移，例如 `hhdm +0xffff800000000000`。

`api->alloc_frame()` 返回的是**已经加上 HHDM 的虚拟地址**，你可以直接解引用；`api->free_frame()` 接收同一个虚拟地址，内部减回物理地址。

### 11.2 分配规则

- 单位固定 4 KiB；
- 返回地址 4 KiB 对齐；
- **不保证清零**：帧内容是上一任使用者的残留，使用前自己初始化；
- 两次分配**不保证相邻**；
- 耗尽返回 `0`，必须检查；
- `free_frame(0)` 是空操作；释放非 `alloc_frame` 返回的地址会破坏 PMM 位图；
- 分配后不释放会永久泄漏（没有卸载、没有进程退出清理）。

```c
void *frame = api->alloc_frame();
if (frame == 0) {
    api->kprintf("demo     : out of memory\n");
    return -1;
}

volatile unsigned char *p = (volatile unsigned char *)frame;
for (unsigned i = 0; i < 4096; i++)
    p[i] = 0;              /* 自己清零 */

api->free_frame(frame);
```

### 11.3 `usable_kib` 与 `total_frames`

- `total_frames`：位图管理的帧总数（256 MiB 实例约 65400 帧）；
- `usable_kib`：`(total_frames - used_frames) * 4`，即启动期保留内核、module、位图、0 页之后的空闲量；
- 两者都会随插件分配/释放变化，适合做健康检查或内存条展示，不适合做精确预算。

---

## 12. 调试手册

### 12.1 第一现场：串口日志

```bash
make check
less build/serial.log
```

插件相关的日志全部带 `plugins` / 你的插件名前缀。先确认三件事：

1. `plugin(s) detected` 里有你的插件名吗？没有 → 挂载/打包问题；
2. `init <name>` 出现了吗？没有 → 被跳过（往上找 `skip`）或 `init == 0`；
3. 最后是 `initialized ok` 还是 `init returned`？后者看返回值。

### 12.2 崩溃：读 panic 转储

M2 已安装 32 个异常门。插件触发异常会打印完整转储并停机，例如：

```
*** PANIC: exception 14 #PF (error 0x2)
    RIP=ffffffff80000480  CS=28  RFLAGS=...
    RSP=...  SS=30
    CR2=...  CR3=...
    RAX=... RBX=... ...
    stack at RSP:
      +0x0: ...
```

| 字段 | 用途 |
|---|---|
| `exception N` | 向量号；`6 #UD` 常见于 SSE/BMI2，`14 #PF` 常见于坏指针 |
| `error` | 异常错误码；`#PF` 的 bit0=P（保护/不存在）、bit1=W（写）、bit2=U（用户） |
| `RIP` | 出错指令的绝对地址 |
| `CR2` | 仅 `#PF` 打印，触发缺页的地址 |
| `CR3` | 当前页表物理地址 |
| `RSP` / `stack at RSP` | 调用栈顶部 8 个 64 位值，用于人工回溯 |

### 12.3 把 panic 地址映射回插件源码

插件链接在 0，运行时被加载到任意 module 地址。先让插件在 init 里打印入口地址：

```c
api->kprintf("demo     : entry=%lx\n",
             (unsigned long long)(uintptr_t)&bspl_entry);
```

因为入口固定在 payload 偏移 0，`.bpl` 中偏移 32，所以：

```
module_base = entry_runtime - 32
ELF 偏移  = RIP - entry_runtime
```

然后：

```bash
addr2line -f -e build/plugin-demo.elf <ELF 偏移>
```

注意：`build/plugin-demo.elf` 是链接产物，不是 `.bpl`；`.bpl` 已被 `objcopy` 剥掉符号。

### 12.4 静态检查

```bash
# 重定位必须为空
objdump -r build/plugin-demo.elf

# 入口是否在 0
nm -n build/plugin-demo.elf | head

# 是否偷偷用了 .bss
size -A build/plugin-demo.elf

# 反汇编入口
objdump -d --start-address=0 --stop-address=0x80 build/plugin-demo.elf
```

### 12.5 QEMU monitor

`make run` 默认没有 monitor。需要时手动加：

```bash
qemu-system-x86_64 -M pc -m 256M -cdrom build/basalt.iso \
    -display none -serial file:build/serial.log -monitor stdio -no-reboot
```

常用命令：

```
info registers
x/16i $pc
info mem
```

### 12.6 症状对照表

| 症状 | 可能原因 | 处理 |
|---|---|---|
| 日志里没有你的插件 | `module_path` 没加、ISO 没复制文件、`make iso` 没重建 | 检查 `limine.conf`、ISO 内 `/boot/plugins/`、重新 `make iso` |
| `bad magic` | 文件不是 `.bpl`，或复制错文件 | 用 `od` 看前 4 字节是否为 `BSPL` |
| `unsupported api` | 头里 api > 2 | 用当前 `bplugin.py` 重新打包 |
| `name/version offset out of range` | 手写头或截断了文件 | 不要手改偏移，重新打包 |
| `duplicate plugin name` | 两个插件同名 | 改名；只保留一个 |
| `registry full` | 超过 16 个 | 删减 module |
| `init returned -N` | 你的代码主动返回失败 | 查插件日志与返回值约定 |
| 一加载就 `#UD` | 用了 SSE/BMI2 等当前 CPU 不支持的指令 | 检查编译参数；`make check-isa`；反汇编 |
| `#PF`，CR2 是你写的地址 | 空指针、越界、释放后使用 | 对照 `addr2line` |
| 启动卡在 `init <name>` 后 | 插件死循环或等待硬件 | 插件必须尽快返回 |
| 插件名出现但 `not initialized` | 扫描后被跳过 | 往上找 `skip` 原因 |

---

## 13. 测试与 CI

### 13.1 本地目标

| 命令 | 断言 |
|---|---|
| `make check` | 启动到 shell；`plugins` 出现；`hello : init done` 出现 |
| `make check-shell` | Tab 补全、历史、`panic` 转储 |
| `make check-line` | 行编辑（Left/Right/Home/End/Delete、行中插入/退格/Delete、Ctrl 快捷键）、历史、`panic` 转储 |
| `make check-isa` | 内核与示例插件不含 BMI2/post-baseline 指令 |
| `make run` | 人工交互 |

`make check` 的超时由 `CHECK_TIMEOUT` 控制（默认 25 秒，CI 会调大）。

### 13.2 给你的插件加断言

最直接的方式是在 Makefile 的 `check` 目标里追加 grep：

```make
check: $(ISO)
	@rm -f $(BUILD)/serial.log
	@timeout $(CHECK_TIMEOUT) $(QEMU) -M pc -m 256M -cdrom $(ISO) -display none \
	    -serial file:$(BUILD)/serial.log -no-reboot || true
	@grep -q "BasaltCore is ready" $(BUILD)/serial.log \
	    && grep -q "plugins" $(BUILD)/serial.log \
	    && grep -q "hello    : init done" $(BUILD)/serial.log \
	    && grep -q "demo     : frame" $(BUILD)/serial.log \
	    && echo "CHECK PASSED: M2 boot log on COM1" \
	    || { echo "CHECK FAILED (see $(BUILD)/serial.log)"; exit 1; }
```

原则：断言**行为**（分配成功、返回值、日志），不要只断言“插件被检测到”。

### 13.3 CI

`.github/workflows/ci.yml` 当前步骤：

1. `make` 构建内核与插件；
2. `make check-isa` 防止 post-baseline 指令；
3. `make iso`；
4. `make check`（`CHECK_TIMEOUT` 调大以适配 TCG）；
5. `make check-shell`；
6. 失败时上传串口日志与内核 ELF。

CI 的 QEMU 与本地版本可能不同；**任何依赖宿主 GCC 默认 ISA 的行为都可能在 CI 翻车**，所以固定 `-march=x86-64` 是硬要求。

---

## 14. 版本与兼容策略

| 情况 | 行为 |
|---|---|
| `api=1`、`init=0` | 登记，视为初始化成功（header-only 旧插件） |
| `api=2`、`init=0` | 登记，视为成功（无入口的 v2 头也合法） |
| `api=2`、`init!=0` | 登记并调用入口 |
| `api>2` | 拒绝，打印 `unsupported api` |
| 新内核新增服务字段 | 只在表尾追加，`size` 变大；旧插件看到旧 `size` 仍可用 |
| 改变既有字段顺序/语义 | 不允许；必须 bump `api` |

写插件时的兼容检查：

```c
if (api->api_version < 2)
    return -1;

if (api->size < offsetof(struct bspl_api, total_frames) +
                   sizeof(api->total_frames))
    return -2;
```

`api_version` 是**内核 ABI 版本**；插件自己的 `version`（`.bpl` 头里的字符串）是**插件版本**，两者独立。日志里的 `hello 0.2.0(api 2)` 中，`0.2.0` 是插件版本，`2` 是 ABI 版本。

---

## 15. 安全模型（请认真读）

- 插件在 **ring 0、内核栈**上运行，能读写任意内存、直接操作硬件；
- 没有沙箱、没有 MMU 隔离、没有系统调用边界、没有签名校验；
- M2 的 IDT 能让崩溃变成可读的 panic 转储，但**不会恢复执行**；
- 没有卸载：插件申请的内存、改过的硬件状态会一直存在；
- 因此当前定位是「**可信的内核扩展**」，不是「下载即装的第三方应用」。只把你自己构建、审查过的 `.bpl` 放进 ISO。

内核侧能做的只有：装载前校验头、限制数量与名字长度、拒绝重复名、把挂载交给构建期打包。真正的隔离要等用户态 + syscall（远期）。

---

## 16. 已知限制与下一步

- 无卸载、无热插拔、无文件系统装载（等 VFS/FAT）；
- 单帧分配；无连续内存、无 VMM 窗口 API；
- 无插件间调用、无符号解析、无权限校验；
- 无事件/定时器/回调：`init` 返回后插件不再执行；
- 无签名/校验和；插件来源完全依赖镜像构建者；
- 建议方向：插件模板仓（GitHub template）+ 索引页、`basalt plugin` 构建期打包命令、插件 ID 与依赖声明。

---

## 17. 常见问题（FAQ）

**Q：能用 `printf`/`malloc`/`memcpy` 吗？**
不能。没有 libc，也没有链接内核符号；用 `api->kprintf`、`api->alloc_frame`，拷贝自己写循环。

**Q：能用全局变量吗？**
只能用在 `.data` 里**显式初始化**的全局。未初始化/初始化为 0 的全局会进 `.bss`，而 `objcopy -O binary` 不会把 `.bss` 写进 `.bpl`，运行时那块内存不在模块范围内。最稳妥：不用可写全局。

**Q：能用 C++ 吗？**
理论上可以：`extern "C"` 入口、无异常、无 RTTI、无静态构造、无 libstdc++。但当前构建系统只示范 C，C++ 插件属于未验证路径。**建议先用 C**。

**Q：能用浮点/SIMD 吗？**
不能。内核不保存 FPU/SIMD 状态，编译参数也禁止。

**Q：能在插件里开中断吗？**
不能。M2 明确保持 IRQ 关闭，键盘是轮询；`sti` 会打破内核假设。

**Q：能写常驻后台服务吗？**
不能。当前 ABI 只在启动时调用一次 `init`，没有回调/线程/定时器。

**Q：为什么插件名重复只保留第一个？**
注册表按名字去重，先到先得；后续的打印 `duplicate plugin name`。这是为了避免 shell/日志里出现无法区分的两个插件。

**Q：最多几个插件？**
16 个（`BSPL_MAX_PLUGINS`）。

**Q：能卸载/热更新吗？**
不能。改了插件必须重新 `make iso` 并重启 QEMU。

**Q：为什么改了源码但行为没变？**
确认 `make iso` 重新打包了 `.bpl`；`build/plugin-*.bpl` 和 ISO 内文件的时间戳；必要时 `make clean`。

**Q：插件能读键盘/文件吗？**
当前没有对应服务，只有 §8 的表。需要新能力时，按“表尾追加 + 提升 `size`”的方式扩展 ABI。

**Q：`.bpl` 为什么不是 `.elf`？**
为了极简：没有 ELF 解析器、重定位和符号表，内核只校验 32 字节头就能调用。代价是没有标准工具链的加载能力。

**Q：插件崩溃会怎样？**
异常进入 panic，打印向量/寄存器/CR2/CR3/栈顶后 `cli; hlt`，系统停机；不会只杀插件。

---

## 18. 速查卡

### 18.1 命令

```bash
make && make iso                 # 内核 + hello + ISO
make check                       # 无头启动断言
make check-shell                 # shell 交互断言
make check-isa                   # 内核/插件 ISA 基线检查
make run                         # QEMU 窗口
python3 tools/bplugin.py NAME VER OUT.bpl [PAYLOAD.bin]
objdump -r build/plugin-NAME.elf # 必须为空
addr2line -f -e build/plugin-NAME.elf OFFSET
```

### 18.2 关键日志

```
plugins  : N plugin(s) detected: ...
plugins  : init NAME VER (api 2)
plugins  : N/N initialized ok
plugins  : skip PATH (原因)
plugins  : NAME - init returned R
```

### 18.3 生命周期

```
Limine module → 头校验 → 登记 → 改页权限 → call init(api) → 记录状态 → 启动 shell
```

### 18.4 文件索引

| 路径 | 作用 |
|---|---|
| `kernel/plugins/bplugin.h` | 公开 ABI |
| `kernel/plugins/plugins.c` | 扫描、校验、服务表、调用 |
| `kernel/plugins/plugins_bridge.cpp` | console/halt 桥 |
| `arch/x86/cpu/execmap.c` | 页表权限修改 |
| `plugins/hello/` | 官方示例 |
| `tools/bplugin.py` | `.bpl` 打包器 |
| `limine.conf` | `module_path` |
| `Makefile` | 构建链路 |
| `docs/adr/ADR-007-bspl-v2.md` | 设计决策 |

---

## 19. 术语表

| 术语 | 含义 |
|---|---|
| **BSPL** | Basalt Plugin format，本项目自定义的插件容器格式 |
| **`.bpl`** | BSPL 插件文件：32 字节头 + 平铺 payload + 字符串 |
| **HHDM** | Higher Half Direct Map，物理内存的高半区直接映射 |
| **PMM** | Physical Memory Manager，按 4 KiB 帧管理的位图分配器 |
| **module** | Limine 装载的额外文件；在这里就是 `.bpl` |
| **flat binary** | 没有 ELF 头/节表/符号表的连续机器码 |
| **PIC** | Position Independent Code，位置无关代码 |
| **NX** | No-eXecute 页属性；加载器会为插件清掉 |
| **ring 0** | x86 最高特权级，内核态 |
| **init** | 插件入口 `bspl_entry`，返回 0 表示成功 |

---

**相关文档**：[ADR-007 BSPL v2](https://github.com/BS-O/Basalt/blob/main/docs/adr/ADR-007-bspl-v2.md) · [架构设计](https://github.com/BS-O/Basalt/blob/main/docs/ARCHITECTURE.md) · [项目详细指南](https://github.com/BS-O/Basalt/blob/main/docs/PROJECT-GUIDE.md) · [插件 ABI 头文件](https://github.com/BS-O/Basalt/blob/main/kernel/plugins/bplugin.h)
