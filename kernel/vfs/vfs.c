/*
 * Basalt - in-memory virtual filesystem (M5.3).
 *
 * A flat list of read-only text entries. Some are static (release information)
 * and some are generated on first use by reading live kernel state, which is
 * what makes /proc/meminfo behave like its Unix namesake rather than pretending.
 */
#include "vfs.h"
#include <stdint.h>

extern uint64_t sh_pmm_total(void);
extern uint64_t sh_pmm_used(void);
extern uint64_t sh_plugins_count(void);
extern const char *sh_plugin_name(uint64_t i);
extern const char *sh_plugin_version(uint64_t i);

static struct vfs_entry entries[VFS_MAX_ENTRIES];
static int entry_count;

/* Scratch space for the generated pseudo-files. */
static char meminfo_buf[512];
static char plugins_buf[1024];

static void add(const char *name, const char *content, int is_dir)
{
    if (entry_count >= VFS_MAX_ENTRIES)
        return;
    struct vfs_entry *e = &entries[entry_count++];
    int i = 0;
    while (name[i] && i < VFS_MAX_NAME - 1) {
        e->name[i] = name[i];
        i++;
    }
    e->name[i] = 0;
    e->content = content;
    e->is_dir = is_dir;
    e->size = 0;
    if (content) {
        while (content[e->size])
            e->size++;
    }
}

/* Append helpers for the generated files. */
static int app(char *buf, int pos, int cap, const char *s)
{
    while (*s && pos < cap - 1)
        buf[pos++] = *s++;
    buf[pos] = 0;
    return pos;
}

static int app_ulong(char *buf, int pos, int cap, unsigned long v)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n && pos < cap - 1)
        buf[pos++] = t[--n];
    buf[pos] = 0;
    return pos;
}

static void build_meminfo(void)
{
    int p = 0;
    uint64_t total = sh_pmm_total();
    uint64_t used = sh_pmm_used();
    uint64_t kib = total * 4;

    p = app(meminfo_buf, p, sizeof(meminfo_buf), "MemTotal:     ");
    p = app_ulong(meminfo_buf, p, sizeof(meminfo_buf), (unsigned long)kib);
    p = app(meminfo_buf, p, sizeof(meminfo_buf), " KiB\nMemFree:      ");
    p = app_ulong(meminfo_buf, p, sizeof(meminfo_buf), (unsigned long)((total - used) * 4));
    p = app(meminfo_buf, p, sizeof(meminfo_buf), " KiB\nFrameSize:    4 KiB\nFramesTotal:  ");
    p = app_ulong(meminfo_buf, p, sizeof(meminfo_buf), (unsigned long)total);
    p = app(meminfo_buf, p, sizeof(meminfo_buf), "\nFramesUsed:   ");
    p = app_ulong(meminfo_buf, p, sizeof(meminfo_buf), (unsigned long)used);
    p = app(meminfo_buf, p, sizeof(meminfo_buf), "\nBitmapBytes:  ");
    p = app_ulong(meminfo_buf, p, sizeof(meminfo_buf), (unsigned long)(total / 8));
    p = app(meminfo_buf, p, sizeof(meminfo_buf), "\n");
}

static void build_plugins(void)
{
    int p = 0;
    uint64_t n = sh_plugins_count();
    p = app(plugins_buf, p, sizeof(plugins_buf), "Plugins loaded: ");
    p = app_ulong(plugins_buf, p, sizeof(plugins_buf), (unsigned long)n);
    p = app(plugins_buf, p, sizeof(plugins_buf), "\n\n");
    for (uint64_t i = 0; i < n; i++) {
        p = app(plugins_buf, p, sizeof(plugins_buf), "  - ");
        p = app(plugins_buf, p, sizeof(plugins_buf), sh_plugin_name(i));
        p = app(plugins_buf, p, sizeof(plugins_buf), " ");
        p = app(plugins_buf, p, sizeof(plugins_buf), sh_plugin_version(i));
        p = app(plugins_buf, p, sizeof(plugins_buf), "\n");
    }
    if (n == 0)
        p = app(plugins_buf, p, sizeof(plugins_buf), "  (none)\n");
}

void vfs_init(void)
{
    entry_count = 0;

    build_meminfo();
    build_plugins();

    add("/", 0, 1);
    add("/etc", 0, 1);
    add("/proc", 0, 1);
    add("/etc/version", "BasaltCore (self-built x86-64 kernel)\n"
                       "Boot protocol : Limine v12.10.0, base revision 3\n"
                       "License       : see third_party/README.md\n"
                       "Source        : github.com/BS-O/Basalt\n", 0);
    add("/etc/motd", "Welcome to BasaltCore.\n"
                     "Type 'help' in bsh for commands,\n"
                     "or F1..F5 inside the TUI to switch apps.\n", 0);
    add("/etc/readme", "BasaltCore is the kernel core of the Basalt project.\n"
                       "Plugins extend it at runtime (BSPL format).\n", 0);
    /* Chinese entries exist so the viewer's UTF-8 path is exercised by real
     * content rather than only by UI labels. */
    add("/etc/motd-zh", "欢迎使用 BasaltCore。\n"
                        "玄武岩——地壳之下最坚实的那层石头。\n"
                        "\n"
                        "在 bsh 里输入 help 查看命令，\n"
                        "输入 tui 进入全屏界面。\n"
                        "界面中按 F1 总览、F3 系统监视、F4 文件管理器，\n"
                        "F5 文本查看、F6 计算器、F7 设置。\n"
                        "按 F2 可在中文与英文之间切换。\n", 0);
    add("/proc/meminfo", meminfo_buf, 0);
    add("/proc/plugins", plugins_buf, 0);
    add("/proc/cmdline", "bochs_drm.modeset=0 console=ttyS0\n", 0);

    /* re-measure the generated entries now that their buffers are filled */
    for (int i = 0; i < entry_count; i++) {
        if (entries[i].content) {
            uint32_t n = 0;
            while (entries[i].content[n])
                n++;
            entries[i].size = n;
        }
    }
}

int vfs_count(void) { return entry_count; }

const struct vfs_entry *vfs_get(int i)
{
    if (i < 0 || i >= entry_count)
        return 0;
    return &entries[i];
}

int vfs_find(const char *name)
{
    for (int i = 0; i < entry_count; i++) {
        const char *a = entries[i].name;
        const char *b = name;
        while (*a && *a == *b) { a++; b++; }
        if (*a == 0 && *b == 0)
            return i;
    }
    return -1;
}

uint32_t vfs_total_bytes(void)
{
    uint32_t t = 0;
    for (int i = 0; i < entry_count; i++)
        t += entries[i].size;
    return t;
}
