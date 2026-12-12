/*
 * Basalt shell (M2) - "bsh", an early-Linux-flavoured framebuffer shell.
 * Commands: help, ver, clear, echo, meminfo, plugins, panic, halt
 * Pure C at the ABI boundary; console/pmm/plugins are reached via sh_ wrappers.
 *
 * M2 additions: command history (Up/Down), Tab completion for command names,
 * colour output on the framebuffer (serial stays plain text for CI), and a
 * `panic` self-test that triggers #BP to exercise the new IDT/panic path.
 */
#include "shell.h"
#include "io/kbd.h"
#include "version.h"
#include <stdint.h>
#include <stddef.h>

/* C-ABI bridges into C++/C subsystems */
void sh_putc(char c);
void sh_write(const char *s);
void sh_clear(void);
void sh_kprintf(const char *fmt, ...);
void sh_halt(void);
void sh_set_fg(uint32_t rgb);
uint64_t sh_pmm_total(void);
uint64_t sh_pmm_used(void);
uint64_t sh_plugins_count(void);
uint64_t sh_plugins_skipped(void);
const char *sh_plugin_name(uint64_t i);
const char *sh_plugin_version(uint64_t i);
int sh_plugin_state(uint64_t i);
uint32_t sh_plugin_api(uint64_t i);

#define CMD_MAX 128
#define HIST_MAX 8

#define C_PROMPT 0x007cc4ffu
#define C_OK     0x0034d399u
#define C_ERR    0x00ff8078u
#define C_WARN   0x00fbbf24u
#define C_DIM    0x008a93a8u
#define C_TEXT   0x00ffffffu

static void col(uint32_t rgb) { sh_set_fg(rgb); }
static void reset_color(void) { sh_set_fg(C_TEXT); }

static unsigned long s_strlen(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }
static int s_streq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int s_starts(const char *a, const char *p) { while (*p) { if (*a != *p) return 0; a++; p++; } return 1; }
static void s_strcpy(char *d, const char *s) { while ((*d++ = *s++) != 0) {} }

static void sh_banner(void)
{
    col(C_PROMPT);
    sh_kprintf("\nBasaltCore shell (bsh) v%s\n", BASALT_VERSION);
    reset_color();
    if (sh_plugins_count() > 0) {
        sh_kprintf("%u plugin(s) installed:", (unsigned)sh_plugins_count());
        for (uint64_t i = 0; i < sh_plugins_count(); i++)
            sh_kprintf(" %s", sh_plugin_name(i));
        sh_kprintf("\n");
    } else {
        sh_kprintf("No plugins installed.\n");
        col(C_DIM);
        sh_kprintf("Hint: search 'basalt plugin' on GitHub (github.com/BS-O/Basalt) to find Basalt plugins.\n");
        reset_color();
    }
    sh_kprintf("Type 'help' for commands.\n\n");
}

static void sh_help(void)
{
    col(C_PROMPT);
    sh_kprintf("Commands:\n");
    reset_color();
    sh_kprintf("  help     - list commands\n");
    sh_kprintf("  ver      - kernel version\n");
    sh_kprintf("  clear    - clear screen\n");
    sh_kprintf("  echo ... - print arguments\n");
    sh_kprintf("  meminfo  - memory statistics\n");
    sh_kprintf("  plugins  - list installed plugins\n");
    sh_kprintf("  panic    - trigger a test exception (IDT self-test)\n");
    sh_kprintf("  halt     - halt the machine\n");
    col(C_DIM);
    sh_kprintf("Line editing: Up/Down = history, Tab = complete command.\n");
    reset_color();
}

static void sh_ver(void)
{
    sh_kprintf("BasaltCore %s (%s) - x86-64 kernel, Limine Boot Protocol\n",
               BASALT_VERSION, BASALT_MILESTONE);
    sh_kprintf("Copyright (c) 2026 Basalt Project. C++17/C/asm, from bare metal.\n");
}

static void sh_meminfo(void)
{
    uint64_t total = sh_pmm_total();
    uint64_t used = sh_pmm_used();
    col(C_PROMPT);
    sh_kprintf("Memory:\n");
    reset_color();
    sh_kprintf("  frames total : %u (%u KiB)\n", (unsigned)total, (unsigned)(total * 4));
    sh_kprintf("  frames used  : %u (%u KiB)\n", (unsigned)used, (unsigned)(used * 4));
    sh_kprintf("  frames free  : %u (%u KiB)\n", (unsigned)(total - used), (unsigned)((total - used) * 4));
}

static void sh_plugins(void)
{
    uint64_t n = sh_plugins_count();
    uint64_t skipped = sh_plugins_skipped();
    if (n == 0) {
        sh_kprintf("No plugins installed.\n");
        col(C_DIM);
        sh_kprintf("Hint: search 'basalt plugin' on GitHub (github.com/BS-O/Basalt) to find Basalt plugins.\n");
        reset_color();
        if (skipped) {
            col(C_WARN);
            sh_kprintf("(%u module(s) were rejected; see the boot log for reasons)\n", (unsigned)skipped);
            reset_color();
        }
        return;
    }
    col(C_PROMPT);
    sh_kprintf("%u plugin(s) installed:\n", (unsigned)n);
    reset_color();
    for (uint64_t i = 0; i < n; i++) {
        int st = sh_plugin_state(i);
        sh_kprintf("  [%u] %s %s  api %u  ", (unsigned)i,
                   sh_plugin_name(i), sh_plugin_version(i),
                   (unsigned)sh_plugin_api(i));
        col(st == 1 ? C_OK : (st < 0 ? C_ERR : C_DIM));
        sh_kprintf("%s\n", st == 1 ? "ok" : (st < 0 ? "init failed" : "not initialized"));
        reset_color();
    }
    if (skipped) {
        col(C_WARN);
        sh_kprintf("(%u module(s) rejected during scan; see the boot log)\n", (unsigned)skipped);
        reset_color();
    }
}

static const char *const command_names[] = {
    "help", "ver", "clear", "echo", "meminfo", "plugins", "panic", "halt", 0
};

static void exec_cmd(char *cmd)
{
    while (*cmd == ' ') cmd++;
    size_t n = s_strlen(cmd);
    while (n && cmd[n - 1] == ' ') cmd[--n] = 0;
    if (n == 0) return;

    if (s_streq(cmd, "help")) { sh_help(); return; }
    if (s_streq(cmd, "ver")) { sh_ver(); return; }
    if (s_streq(cmd, "clear")) { sh_clear(); return; }
    if (s_streq(cmd, "meminfo")) { sh_meminfo(); return; }
    if (s_streq(cmd, "plugins")) { sh_plugins(); return; }
    if (s_streq(cmd, "panic")) {
        col(C_WARN);
        sh_kprintf("panic: triggering breakpoint exception (#BP)...\n");
        reset_color();
        __asm__ volatile("int $3");
        return;
    }
    if (s_streq(cmd, "halt")) { sh_kprintf("Halting...\n"); sh_halt(); }
    if (s_starts(cmd, "echo ")) { sh_kprintf("%s\n", cmd + 5); return; }
    col(C_ERR);
    sh_kprintf("bsh: %s: command not found (try 'help')\n", cmd);
    reset_color();
}

/* ---- prompt, redraw, history, completion ------------------------------ */

static void prompt(void)
{
    col(C_PROMPT);
    sh_write("basalt# ");
    reset_color();
}

static void redraw(const char *s, size_t n, size_t old_len)
{
    sh_write("\r");
    prompt();
    sh_write(s);
    for (size_t i = n; i < old_len; i++) sh_putc(' ');
    for (size_t i = old_len; i > n; i--) sh_putc('\b');
}

static void tab_complete(char *line, size_t *n)
{
    for (size_t i = 0; i < *n; i++)
        if (line[i] == ' ') return; /* only complete the command word */

    const char *match = 0;
    int count = 0;
    for (int i = 0; command_names[i]; i++) {
        if (s_starts(command_names[i], line)) { match = command_names[i]; count++; }
    }

    if (count == 1) {
        size_t cl = s_strlen(match);
        for (size_t i = *n; i < cl && i < CMD_MAX - 2; i++) {
            line[i] = match[i];
            sh_putc(match[i]);
        }
        if (cl < CMD_MAX - 1) {
            line[cl] = ' ';
            sh_putc(' ');
            cl++;
        }
        line[cl] = 0;
        *n = cl;
    } else if (count > 1) {
        sh_putc('\n');
        for (int i = 0; command_names[i]; i++) {
            if (s_starts(command_names[i], line)) {
                sh_write("  ");
                col(C_PROMPT);
                sh_write(command_names[i]);
                reset_color();
                sh_putc('\n');
            }
        }
        prompt();
        sh_write(line);
    }
}

static char history[HIST_MAX][CMD_MAX];
static int hist_count;
static int hist_pos;

static void history_add(const char *cmd)
{
    if (hist_count > 0 && s_streq(history[hist_count - 1], cmd)) return;
    if (hist_count == HIST_MAX) {
        for (int i = 1; i < HIST_MAX; i++) s_strcpy(history[i - 1], history[i]);
        hist_count--;
    }
    s_strcpy(history[hist_count++], cmd);
}

void shell_run(void)
{
    kbd_init();
    sh_banner();

    static char cmd[CMD_MAX];
    for (;;) {
        prompt();
        size_t n = 0;
        size_t rendered = 0;
        cmd[0] = 0;
        hist_pos = hist_count;

        for (;;) {
            int k = kbd_getchar();

            if (k == '\n') { sh_putc('\n'); break; }

            if (k == '\b') {
                if (n) {
                    n--;
                    sh_putc('\b');
                    sh_putc(' ');
                    sh_putc('\b');
                    rendered = n;
                    cmd[n] = 0;
                }
                continue;
            }

            if (k == KBD_KEY_UP) {
                if (hist_pos > 0) {
                    hist_pos--;
                    size_t hl = s_strlen(history[hist_pos]);
                    s_strcpy(cmd, history[hist_pos]);
                    n = hl;
                    redraw(cmd, n, rendered);
                    rendered = n;
                }
                continue;
            }
            if (k == KBD_KEY_DOWN) {
                if (hist_pos < hist_count - 1) {
                    hist_pos++;
                    size_t hl = s_strlen(history[hist_pos]);
                    s_strcpy(cmd, history[hist_pos]);
                    n = hl;
                    redraw(cmd, n, rendered);
                    rendered = n;
                } else if (hist_pos < hist_count) {
                    hist_pos = hist_count;
                    n = 0;
                    cmd[0] = 0;
                    redraw(cmd, 0, rendered);
                    rendered = 0;
                }
                continue;
            }

            if (k == '\t') {
                tab_complete(cmd, &n);
                rendered = n;
                continue;
            }

            if (k >= 32 && k < 127 && n < CMD_MAX - 1) {
                cmd[n++] = (char)k;
                cmd[n] = 0;
                sh_putc((char)k);
                rendered = n;
                hist_pos = hist_count;
            }
        }

        cmd[n] = 0;
        if (n) history_add(cmd);
        exec_cmd(cmd);
    }
}
