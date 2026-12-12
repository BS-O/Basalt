/*
 * Basalt shell (M3) - "bsh", an early-Linux-flavoured framebuffer shell.
 * Commands: help, ver, clear, echo, meminfo, plugins, panic, halt
 * Pure C at the ABI boundary; console/pmm/plugins are reached via sh_ wrappers.
 *
 * M2 added command history (Up/Down), Tab completion for command names,
 * colour output on the framebuffer (serial stays plain text for CI), and a
 * `panic` self-test that triggers #BP to exercise the IDT/panic path.
 *
 * M3 turns the input line into a small readline-style editor: Left/Right,
 * Home/End, Delete, insert/backspace anywhere, Ctrl+A/B/D/E/F/K/L/U/W and
 * Ctrl+C. The keyboard is still polled; no IRQ or IDT changes were needed.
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
uint64_t sh_fb_columns(void);
uint64_t sh_pmm_total(void);
uint64_t sh_pmm_used(void);
uint64_t sh_plugins_count(void);
uint64_t sh_plugins_skipped(void);
const char *sh_plugin_name(uint64_t i);
const char *sh_plugin_version(uint64_t i);
int sh_plugin_state(uint64_t i);
uint32_t sh_plugin_api(uint64_t i);

#define CMD_MAX 128
#define HIST_MAX 16
#define PROMPT_STR "basalt# "
#define PROMPT_LEN (sizeof(PROMPT_STR) - 1)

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
    sh_kprintf("Line editing: Left/Right/Home/End/Delete, Ctrl+A/B/D/E/F/K/L/U/W, Ctrl+C cancels.\n");
    sh_kprintf("History: Up/Down. Completion: Tab.\n");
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

/* ---- prompt and line editor ------------------------------------------- */

struct line {
    char buf[CMD_MAX];
    size_t len;   /* bytes in buf */
    size_t pos;   /* cursor index, 0..len */
    size_t shown; /* widest content currently painted after the prompt */
};

static void prompt(void)
{
    col(C_PROMPT);
    sh_write(PROMPT_STR);
    reset_color();
}

/* Keep prompt + line on one physical row. fb_newline() wraps as soon as the
 * next glyph would cross the right edge, so reserve one spare column. */
static size_t line_capacity(void)
{
    size_t cap = CMD_MAX - 1;
    uint64_t cols = sh_fb_columns();
    if (cols != 0) {
        if (cols <= PROMPT_LEN + 1)
            return 0;
        uint64_t avail = cols - PROMPT_LEN - 1;
        if (avail < cap)
            cap = (size_t)avail;
    }
    return cap;
}

static void line_reset(struct line *l)
{
    l->buf[0] = 0;
    l->len = 0;
    l->pos = 0;
    l->shown = 0;
}

/* Full repaint. \r returns to column 0; padding erases a longer old line,
 * then backspaces put the cursor back at l->pos. */
static void line_redraw(struct line *l)
{
    sh_write("\r");
    prompt();
    sh_write(l->buf);

    size_t end = l->len > l->shown ? l->len : l->shown;
    for (size_t i = l->len; i < end; i++)
        sh_putc(' ');
    for (size_t i = end; i > l->pos; i--)
        sh_putc('\b');
    l->shown = end;
}

static void line_set(struct line *l, const char *s)
{
    size_t n = 0;
    while (s[n] && n < CMD_MAX - 1) {
        l->buf[n] = s[n];
        n++;
    }
    l->buf[n] = 0;
    l->len = n;
    l->pos = n;
    line_redraw(l);
}

static void line_insert(struct line *l, char c)
{
    if (l->len >= line_capacity())
        return;

    if (l->pos == l->len) {
        l->buf[l->len++] = c;
        l->buf[l->len] = 0;
        l->pos = l->len;
        sh_putc(c);
        if (l->len > l->shown)
            l->shown = l->len;
        return;
    }

    for (size_t i = l->len; i > l->pos; i--)
        l->buf[i] = l->buf[i - 1];
    l->buf[l->pos] = c;
    l->len++;
    l->buf[l->len] = 0;

    size_t suffix = l->len - l->pos;
    sh_write(&l->buf[l->pos]);
    for (size_t i = 0; i + 1 < suffix; i++)
        sh_putc('\b');
    l->pos++;
    if (l->len > l->shown)
        l->shown = l->len;
}

static void line_backspace(struct line *l)
{
    if (l->pos == 0)
        return;

    l->pos--;
    for (size_t i = l->pos; i < l->len - 1; i++)
        l->buf[i] = l->buf[i + 1];
    l->len--;
    l->buf[l->len] = 0;

    sh_putc('\b');
    sh_write(&l->buf[l->pos]);
    sh_putc(' ');
    size_t back = (l->len - l->pos) + 1;
    for (size_t i = 0; i < back; i++)
        sh_putc('\b');
}

static void line_delete(struct line *l)
{
    if (l->pos >= l->len)
        return;

    for (size_t i = l->pos; i < l->len - 1; i++)
        l->buf[i] = l->buf[i + 1];
    l->len--;
    l->buf[l->len] = 0;

    sh_write(&l->buf[l->pos]);
    sh_putc(' ');
    size_t back = (l->len - l->pos) + 1;
    for (size_t i = 0; i < back; i++)
        sh_putc('\b');
}

static void line_left(struct line *l)
{
    if (l->pos > 0) {
        l->pos--;
        sh_putc('\b');
    }
}

static void line_right(struct line *l)
{
    if (l->pos < l->len) {
        sh_putc(l->buf[l->pos]);
        l->pos++;
    }
}

static void line_home(struct line *l)
{
    while (l->pos > 0) {
        l->pos--;
        sh_putc('\b');
    }
}

static void line_end(struct line *l)
{
    while (l->pos < l->len) {
        sh_putc(l->buf[l->pos]);
        l->pos++;
    }
}

static void line_clear(struct line *l)
{
    l->len = 0;
    l->pos = 0;
    l->buf[0] = 0;
    line_redraw(l);
}

static void line_kill_end(struct line *l)
{
    if (l->pos < l->len) {
        l->len = l->pos;
        l->buf[l->len] = 0;
        line_redraw(l);
    }
}

static void line_erase_word(struct line *l)
{
    size_t start = l->pos;
    while (start > 0 && l->buf[start - 1] == ' ')
        start--;
    while (start > 0 && l->buf[start - 1] != ' ')
        start--;
    if (start == l->pos)
        return;

    size_t delta = l->pos - start;
    size_t new_len = l->len - delta;
    for (size_t i = start; i < new_len; i++)
        l->buf[i] = l->buf[i + delta];
    l->len = new_len;
    l->pos = start;
    l->buf[l->len] = 0;
    line_redraw(l);
}

static void line_clear_screen(struct line *l)
{
    sh_putc('\n'); /* keep the serial log readable */
    sh_clear();
    prompt();
    sh_write(l->buf);
    for (size_t i = l->len; i > l->pos; i--)
        sh_putc('\b');
    l->shown = l->len;
}

static void line_cancel(struct line *l)
{
    sh_write("^C\n");
    line_reset(l);
    prompt();
}

/* ---- command history -------------------------------------------------- */

static char history[HIST_MAX][CMD_MAX];
static int hist_count;
static int hist_pos;
static char hist_draft[CMD_MAX];
static int hist_draft_valid;

static void history_add(const char *cmd)
{
    if (hist_count > 0 && s_streq(history[hist_count - 1], cmd))
        return;
    if (hist_count == HIST_MAX) {
        for (int i = 1; i < HIST_MAX; i++)
            s_strcpy(history[i - 1], history[i]);
        hist_count--;
    }
    s_strcpy(history[hist_count++], cmd);
}

static void history_up(struct line *l)
{
    if (hist_count == 0)
        return;

    if (hist_pos == hist_count) {
        size_t n = 0;
        while (n < l->len) {
            hist_draft[n] = l->buf[n];
            n++;
        }
        hist_draft[n] = 0;
        hist_draft_valid = 1;
    }
    if (hist_pos > 0) {
        hist_pos--;
        line_set(l, history[hist_pos]);
    }
}

static void history_down(struct line *l)
{
    if (hist_pos < hist_count - 1) {
        hist_pos++;
        line_set(l, history[hist_pos]);
    } else if (hist_pos < hist_count) {
        hist_pos = hist_count;
        line_set(l, hist_draft_valid ? hist_draft : "");
    }
}

/* ---- Tab completion --------------------------------------------------- */

static void tab_complete(struct line *l)
{
    for (size_t i = 0; i < l->len; i++)
        if (l->buf[i] == ' ')
            return; /* command word only */

    char prefix[CMD_MAX];
    size_t plen = l->pos;
    for (size_t i = 0; i < plen; i++)
        prefix[i] = l->buf[i];
    prefix[plen] = 0;

    const char *match = 0;
    int count = 0;
    for (int i = 0; command_names[i]; i++) {
        if (s_starts(command_names[i], prefix)) {
            match = command_names[i];
            count++;
        }
    }

    if (count == 1) {
        size_t ml = s_strlen(match);
        size_t cap = line_capacity();
        if (ml > cap)
            return;
        char completed[CMD_MAX];
        for (size_t i = 0; i < ml; i++)
            completed[i] = match[i];
        if (ml < cap)
            completed[ml++] = ' ';
        completed[ml] = 0;
        line_set(l, completed);
    } else if (count > 1) {
        sh_putc('\n');
        for (int i = 0; command_names[i]; i++) {
            if (s_starts(command_names[i], prefix)) {
                sh_write("  ");
                col(C_PROMPT);
                sh_write(command_names[i]);
                reset_color();
                sh_putc('\n');
            }
        }
        line_redraw(l);
    }
}

/* ---- REPL ------------------------------------------------------------- */

void shell_run(void)
{
    kbd_init();
    sh_banner();

    static struct line line;
    for (;;) {
        prompt();
        line_reset(&line);
        hist_pos = hist_count;
        hist_draft_valid = 0;

        for (;;) {
            int k = kbd_getchar();

            if (k == '\n' || k == '\r') {
                sh_putc('\n');
                break;
            }
            if (k == '\b') { line_backspace(&line); continue; }
            if (k == '\t') { tab_complete(&line); continue; }

            if (k == KBD_KEY_UP) { history_up(&line); continue; }
            if (k == KBD_KEY_DOWN) { history_down(&line); continue; }
            if (k == KBD_KEY_LEFT) { line_left(&line); continue; }
            if (k == KBD_KEY_RIGHT) { line_right(&line); continue; }
            if (k == KBD_KEY_HOME) { line_home(&line); continue; }
            if (k == KBD_KEY_END) { line_end(&line); continue; }
            if (k == KBD_KEY_DEL) { line_delete(&line); continue; }

            if (k == 1) { line_home(&line); continue; }       /* Ctrl+A */
            if (k == 2) { line_left(&line); continue; }       /* Ctrl+B */
            if (k == 3) {                                     /* Ctrl+C */
                line_cancel(&line);
                hist_pos = hist_count;
                hist_draft_valid = 0;
                continue;
            }
            if (k == 4) { line_delete(&line); continue; }     /* Ctrl+D */
            if (k == 5) { line_end(&line); continue; }        /* Ctrl+E */
            if (k == 6) { line_right(&line); continue; }      /* Ctrl+F */
            if (k == 11) { line_kill_end(&line); continue; }  /* Ctrl+K */
            if (k == 12) { line_clear_screen(&line); continue; } /* Ctrl+L */
            if (k == 21) { line_clear(&line); continue; }     /* Ctrl+U */
            if (k == 23) { line_erase_word(&line); continue; } /* Ctrl+W */

            if (k >= 32 && k < 127) {
                line_insert(&line, (char)k);
            }
        }

        line.buf[line.len] = 0;
        if (line.len)
            history_add(line.buf);
        exec_cmd(line.buf);
    }
}
