/*
 * Basalt - full-screen text UI engine (M5).
 *
 * Design notes
 * ------------
 * - Shadow buffer: one struct cell per screen cell holds what is currently on
 *   the framebuffer. Every frame the model is rebuilt into a staging buffer,
 *   then only differing cells are pushed through fb_cell(). This keeps
 *   redraws cheap and flicker-free on a 1024x768 (128x48 cell) screen.
 * - Non-blocking event loop: kbd_poll() returns 0 when idle, so the clock and
 *   memory meters animate without any timer interrupt (IRQs stay off).
 * - Everything here is plain C at the ABI boundary, consistent with the shell:
 *   the C++ side is reached through the sh_* / hw_* wrappers in tui_cxx.cpp.
 */
#include "tui.h"
#include "io/kbd.h"
#include <stdint.h>
#include <stddef.h>

/* ---- C-ABI bridges provided by tui_cxx.cpp ---------------------------- */
void  hw_putc_raw(char c);                /* not used by the TUI, but keeps a path for panics */
void  hw_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);
void  hw_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg);
uint64_t hw_cols(void);
uint64_t hw_rows(void);
int   hw_fb_ok(void);
void  hw_cursor(uint64_t *col, uint64_t *row);
void  hw_goto(uint64_t col, uint64_t row);
void  hw_clear(void);

uint64_t sh_pmm_total(void);
uint64_t sh_pmm_used(void);
uint64_t sh_plugins_count(void);
const char *sh_plugin_name(uint64_t i);
const char *tui_version_string(void);
const char *tui_milestone_string(void);
const char *tui_plugin_version(uint64_t i);
int tui_plugin_state(uint64_t i);

/* ---- palette (matches the site's dark theme) -------------------------- */
#define C_BG      0x000a0a0du
#define C_PANEL   0x00131316u
#define C_FRAME   0x00303844u
#define C_TEXT    0x00e9e9ecu
#define C_DIM     0x009096a0u
#define C_ACCENT  0x006cb6ffu
#define C_OK      0x0034d399u
#define C_WARN    0x00fbbf24u
#define C_BARBG   0x00222a33u

/* 8x16 glyphs: a border built from + - | looks steady in the bundled font. */
#define B_H  '-'
#define B_V  '|'
#define B_TL '+'
#define B_TR '+'
#define B_BL '+'
#define B_BR '+'

#define CELL_MAX_COLS 256
#define CELL_MAX_ROWS 96

struct cell {
    char c;
    uint32_t fg;
    uint32_t bg;
};

static struct cell shadow[CELL_MAX_ROWS * CELL_MAX_COLS];
static struct cell frame[CELL_MAX_ROWS * CELL_MAX_COLS];

static uint64_t cols, rows;

/* Panel geometry, recomputed each frame from the screen size. */
struct panel {
    uint64_t x, y, w, h;
    const char *title;
};

/* ---- tiny helpers ----------------------------------------------------- */

static void buf_cell(struct cell *b, uint64_t c, uint64_t r, char ch, uint32_t fg, uint32_t bg)
{
    if (c >= cols || r >= rows) return;
    b[r * CELL_MAX_COLS + c].c = ch;
    b[r * CELL_MAX_COLS + c].fg = fg;
    b[r * CELL_MAX_COLS + c].bg = bg;
}

static void buf_text(struct cell *b, uint64_t c, uint64_t r, const char *s, uint32_t fg, uint32_t bg)
{
    while (*s && c < cols) {
        buf_cell(b, c, r, *s, fg, bg);
        c++;
        s++;
    }
}

static void buf_fill(struct cell *b, uint64_t c, uint64_t r, uint64_t w, uint64_t h, uint32_t bg)
{
    for (uint64_t y = r; y < r + h && y < rows; y++)
        for (uint64_t x = c; x < c + w && x < cols; x++)
            buf_cell(b, x, y, ' ', C_TEXT, bg);
}

static void buf_panel(struct cell *b, struct panel p)
{
    if (p.w < 4 || p.h < 3) return;
    buf_fill(b, p.x, p.y, p.w, p.h, C_PANEL);

    buf_cell(b, p.x, p.y, B_TL, C_FRAME, C_PANEL);
    buf_cell(b, p.x + p.w - 1, p.y, B_TR, C_FRAME, C_PANEL);
    buf_cell(b, p.x, p.y + p.h - 1, B_BL, C_FRAME, C_PANEL);
    buf_cell(b, p.x + p.w - 1, p.y + p.h - 1, B_BR, C_FRAME, C_PANEL);
    for (uint64_t x = p.x + 1; x + 1 < p.x + p.w; x++) {
        buf_cell(b, x, p.y, B_H, C_FRAME, C_PANEL);
        buf_cell(b, x, p.y + p.h - 1, B_H, C_FRAME, C_PANEL);
    }
    for (uint64_t y = p.y + 1; y + 1 < p.y + p.h; y++) {
        buf_cell(b, p.x, y, B_V, C_FRAME, C_PANEL);
        buf_cell(b, p.x + p.w - 1, y, B_V, C_FRAME, C_PANEL);
    }
    /* [ title ] on the top edge */
    buf_text(b, p.x + 2, p.y, p.title, C_ACCENT, C_PANEL);
}

static void buf_ulong(struct cell *b, uint64_t c, uint64_t r, unsigned long v, uint32_t fg, uint32_t bg)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    for (int i = 0; i < n; i++)
        buf_cell(b, c + (uint64_t)i, r, t[n - 1 - i], fg, bg);
}

/* Zero-padded decimal, for clock fields. */
static void buf_pad2(struct cell *b, uint64_t c, uint64_t r, unsigned long v, uint32_t fg, uint32_t bg)
{
    buf_cell(b, c, r, (char)('0' + (v / 10) % 10), fg, bg);
    buf_cell(b, c + 1, r, (char)('0' + v % 10), fg, bg);
}

/* ---- frame composition ------------------------------------------------ */

struct tui_state {
    uint64_t ticks;          /* loop iterations, used for the idle clock */
    char line[96];           /* command line buffer */
    uint64_t line_len;
    const char *status;      /* transient message shown in the footer */
};

static void compose(struct cell *b, const struct tui_state *st)
{
    buf_fill(b, 0, 0, cols, rows, C_BG);

    /* ---- status bar ---- */
    buf_fill(b, 0, 0, cols, 1, C_FRAME);
    buf_text(b, 1, 0, "BasaltCore ", C_TEXT, C_FRAME);
    buf_text(b, 12, 0, tui_version_string(), C_TEXT, C_FRAME);
    buf_text(b, 1 + 12 + 6, 0, tui_milestone_string(), C_ACCENT, C_FRAME);

    /* "uptime" as a fake clock driven by loop ticks (no PIT programming yet) */
    const uint64_t t = st->ticks / 400;
    const char *label = "clock ";
    buf_text(b, cols > 30 ? cols - 20 : 1, 0, label, C_DIM, C_FRAME);
    unsigned long hh = (unsigned long)((t / 3600) % 100), mm = (unsigned long)((t / 60) % 60),
                  ss = (unsigned long)(t % 60);
    uint64_t cx = (cols > 30 ? cols - 20 : 1) + 6;
    buf_pad2(b, cx, 0, hh, C_DIM, C_FRAME);
    buf_cell(b, cx + 2, 0, ':', C_DIM, C_FRAME);
    buf_pad2(b, cx + 3, 0, mm, C_DIM, C_FRAME);
    buf_cell(b, cx + 5, 0, ':', C_DIM, C_FRAME);
    buf_pad2(b, cx + 6, 0, ss, C_DIM, C_FRAME);

    /* ---- work area ---- */
    if (rows < 8 || cols < 40) {
        buf_text(b, 1, 2, "screen too small for the TUI", C_WARN, C_BG);
        return;
    }

    uint64_t body_y = 1;
    uint64_t body_h = rows - 3;           /* leave status bar + command line */
    uint64_t half = cols / 2;

    struct panel mem = { 0, body_y, half, body_h, " Memory " };
    struct panel plg = { half, body_y, cols - half, body_h, " Plugins " };
    buf_panel(b, mem);
    buf_panel(b, plg);

    /* memory numbers. Frames are 4 KiB; totals arrive as a frame count. */
    uint64_t total = sh_pmm_total();
    uint64_t used = sh_pmm_used();
    uint64_t total_mib = total * 4 / 1024;
    uint64_t used_mib = used * 4 / 1024;
    uint64_t free_mib = (total >= used) ? (total_mib - used_mib) : 0;
    /* Percent with one decimal so a 0.6% usage is not rounded to a bare 0. */
    unsigned long used_permille = total ? (unsigned long)((used * 1000) / total) : 0;

    uint64_t ix = mem.x + 2;
    uint64_t iy = mem.y + 2;
    buf_text(b, ix, iy, "total  ", C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy, (unsigned long)total_mib, C_TEXT, C_PANEL);
    buf_text(b, ix + 7 + 5, iy, "MiB", C_DIM, C_PANEL);

    buf_text(b, ix, iy + 2, "used   ", C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy + 2, (unsigned long)used_mib, C_TEXT, C_PANEL);
    buf_text(b, ix + 7 + 5, iy + 2, "MiB", C_DIM, C_PANEL);

    buf_text(b, ix, iy + 3, "free   ", C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy + 3, (unsigned long)free_mib, C_TEXT, C_PANEL);
    buf_text(b, ix + 7 + 5, iy + 3, "MiB", C_DIM, C_PANEL);

    /* usage bar: 0.0% .. 100.0% across the panel width */
    buf_text(b, ix, iy + 5, "usage  ", C_DIM, C_PANEL);
    {
        uint64_t bar_w = (mem.w > 30) ? (mem.w - 22) : 8;
        uint64_t filled = (uint64_t)((used * bar_w) / (total ? total : 1));
        buf_cell(b, ix + 7, iy + 5, '[', C_DIM, C_PANEL);
        for (uint64_t i = 0; i < bar_w; i++)
            buf_cell(b, ix + 8 + i, iy + 5, i < filled ? '#' : '-',
                     i < filled ? (used_permille > 800 ? C_WARN : C_OK) : C_BARBG, C_PANEL);
        buf_cell(b, ix + 8 + bar_w, iy + 5, ']', C_DIM, C_PANEL);

        /* one-decimal percentage: "0.6%" */
        uint64_t tc = ix + 9 + bar_w;
        buf_ulong(b, tc, iy + 5, (unsigned long)(used_permille / 10), C_TEXT, C_PANEL);
        unsigned long whole_digits = 1;
        { unsigned long t = used_permille / 10; while (t >= 10) { t /= 10; whole_digits++; } }
        buf_cell(b, tc + whole_digits, iy + 5, '.', C_DIM, C_PANEL);
        buf_cell(b, tc + whole_digits + 1, iy + 5,
                 (char)('0' + (used_permille % 10)), C_TEXT, C_PANEL);
        buf_cell(b, tc + whole_digits + 2, iy + 5, '%', C_DIM, C_PANEL);
    }

    buf_text(b, ix, iy + 7, "frames ", C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy + 7, (unsigned long)used, C_TEXT, C_PANEL);
    {
        /* put the slash and total after the digits of `used` */
        unsigned long digits = 1;
        { unsigned long t = (unsigned long)used; while (t >= 10) { t /= 10; digits++; } }
        buf_cell(b, ix + 7 + digits + 1, iy + 7, '/', C_DIM, C_PANEL);
        buf_ulong(b, ix + 7 + digits + 2, iy + 7, (unsigned long)total, C_DIM, C_PANEL);
    }

    /* plugin list */
    uint64_t n = sh_plugins_count();
    uint64_t px = plg.x + 2, py = plg.y + 2;
    if (n == 0) {
        buf_text(b, px, py, "no plugins installed", C_DIM, C_PANEL);
        buf_text(b, px, py + 2, "search 'basalt plugin'", C_DIM, C_PANEL);
        buf_text(b, px, py + 3, "on GitHub to find some", C_DIM, C_PANEL);
    } else {
        buf_text(b, px, py, "name", C_DIM, C_PANEL);
        buf_text(b, px + 14, py, "version", C_DIM, C_PANEL);
        buf_text(b, px + 24, py, "state", C_DIM, C_PANEL);
        for (uint64_t i = 0; i < n && py + 2 + i < plg.y + plg.h - 1; i++) {
            buf_text(b, px, py + 2 + i, sh_plugin_name(i), C_TEXT, C_PANEL);
            buf_text(b, px + 14, py + 2 + i, tui_plugin_version(i), C_DIM, C_PANEL);
            /* state: 1 = init ok, 0 = registered only, -1 = init failed */
            {
                int ps = tui_plugin_state(i);
                const char *txt = (ps > 0) ? "ok" : (ps < 0 ? "fail" : "reg");
                uint32_t col = (ps > 0) ? C_OK : (ps < 0 ? C_WARN : C_DIM);
                buf_text(b, px + 24, py + 2 + i, txt, col, C_PANEL);
            }
        }
    }

    /* ---- command line ---- */
    uint64_t cy = rows - 2;
    buf_fill(b, 0, cy, cols, 2, C_PANEL);
    buf_text(b, 1, cy, ">", C_ACCENT, C_PANEL);
    for (uint64_t i = 0; i < st->line_len && 3 + i < cols; i++)
        buf_cell(b, 3 + i, cy, st->line[i], C_TEXT, C_PANEL);

    const char *hint = st->status ? st->status
                                  : "Esc/F10 exit | Enter run | Tab focus | type a shell command";
    buf_text(b, 1, cy + 1, hint, st->status ? C_WARN : C_DIM, C_PANEL);
}

/* Push only the cells that differ from what is already on screen. */
static void flush(void)
{
    for (uint64_t r = 0; r < rows; r++) {
        for (uint64_t c = 0; c < cols; c++) {
            struct cell *n = &frame[r * CELL_MAX_COLS + c];
            struct cell *o = &shadow[r * CELL_MAX_COLS + c];
            if (n->c != o->c || n->fg != o->fg || n->bg != o->bg) {
                hw_cell(c, r, n->c, n->fg, n->bg);
                *o = *n;
            }
        }
    }
}

/* ---- event loop ------------------------------------------------------- */

int tui_run(void)
{
    if (!hw_fb_ok())
        return -1; /* caller reports "no framebuffer" and stays in bsh */

    cols = hw_cols();
    rows = hw_rows();
    if (cols > CELL_MAX_COLS) cols = CELL_MAX_COLS;
    if (rows > CELL_MAX_ROWS) rows = CELL_MAX_ROWS;
    if (cols < 40 || rows < 10) {
        /* Too small to be useful: leave the screen alone. */
        return -1;
    }

    /* start from a clean slate so the first flush paints everything */
    hw_clear();
    for (uint64_t i = 0; i < CELL_MAX_ROWS * CELL_MAX_COLS; i++) {
        shadow[i].c = '\0';
        shadow[i].fg = 0xffffffffu;
        shadow[i].bg = 0xffffffffu;
    }

    struct tui_state st;
    st.ticks = 0;
    st.line_len = 0;
    st.line[0] = 0;
    st.status = 0;

    for (;;) {
        compose(frame, &st);
        flush();
        st.ticks++;

        int k = kbd_poll();
        if (k == 0) {
            /* Idle: keep the clock ticking without busy-spinning the CPU at
             * full speed. A short pause still lets the meters animate ~400
             * times a second, which looks smooth and keeps the loop hot. */
            __asm__ volatile("pause");
            continue;
        }

        if (k == 27 || k == KBD_KEY_F10)
            break;

        if (k == '\n') {
            /* Minimal built-ins; anything else is echoed as "unknown" so the
             * TUI stays predictable. The shell handles the real command table. */
            st.line[st.line_len] = 0;
            if (st.line_len == 0) {
                st.status = 0;
            } else if (st.line_len == 4 && st.line[0] == 'e' && st.line[1] == 'x' &&
                       st.line[2] == 'i' && st.line[3] == 't') {
                break;
            } else {
                st.status = "TUI only supports 'exit' here - press Esc to return to bsh";
            }
            st.line_len = 0;
            st.line[0] = 0;
            continue;
        }

        if (k == '\b') {
            if (st.line_len) {
                st.line_len--;
                st.line[st.line_len] = 0;
            }
            continue;
        }

        if (k == 9) { /* Tab */
            st.status = "focus switching lands with the widget layer";
            continue;
        }

        if (k >= 32 && k < 127) {
            if (st.line_len + 1 < sizeof(st.line)) {
                st.line[st.line_len++] = (char)k;
                st.line[st.line_len] = 0;
                st.status = 0;
            }
            continue;
        }

        /* Arrows and other keys: acknowledged but inert for now. */
        if (k >= KBD_KEY_UP && k <= KBD_KEY_DEL)
            st.status = "navigation keys arrive with the widget layer";
    }

    /* Hand the screen back to the shell in a known state. */
    hw_clear();
    hw_goto(0, 0);
    for (uint64_t i = 0; i < CELL_MAX_ROWS * CELL_MAX_COLS; i++) {
        shadow[i].c = '\0';
        shadow[i].fg = 0xffffffffu;
        shadow[i].bg = 0xffffffffu;
    }
    return 0;
}
