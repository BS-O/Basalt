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
#include "cjk.h"
#include "lang/lang.h"
#include "tui/app.h"
#include "tui/apps/apps.h"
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
const uint16_t *cjk_lookup_bmp(uint32_t cp);
void hw_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16,
                uint32_t fg, uint32_t bg);
uint64_t cjk_width(const char *s);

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

/* Sentinel characters marking CJK cells in the shadow buffer. They never reach
 * the framebuffer as-is: flush() expands them into a glyph blit. */
#define CJK_GLYPH_CELL  0x01
#define CJK_FILLER_CELL 0x02

struct cell {
    char c;
    uint32_t fg;
    uint32_t bg;
    const uint16_t *glyph;   /* non-NULL: draw a 16x16 CJK bitmap at this cell */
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
    b[r * CELL_MAX_COLS + c].glyph = 0;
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
    for (uint64_t y = r; y < r + h && y < rows; y++) {
        for (uint64_t x = c; x < c + w && x < cols; x++) {
            struct cell *cell = &b[y * CELL_MAX_COLS + x];
            cell->c = ' ';
            cell->fg = C_TEXT;
            cell->bg = bg;
            /* Clearing the glyph pointer matters: compose() rebuilds the frame
             * from scratch every pass, and a stale pointer here would make a
             * previously-CJK cell keep painting its bitmap after a language
             * switch back to ASCII. */
            cell->glyph = 0;
        }
    }
}

/* Forward declaration: buf_panel draws its title through the CJK-aware path,
 * but buf_ctext is defined further down. */
static void buf_ctext(struct cell *b, uint64_t col, uint64_t row,
                      const char *s, uint32_t fg, uint32_t bg);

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
    /* [ title ] on the top edge - may contain CJK, so go through buf_ctext */
    buf_ctext(b, p.x + 2, p.y, p.title, C_ACCENT, C_PANEL);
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

/* ---- TUI state -------------------------------------------------------- */
struct tui_state {
    int lang;                /* 0 = English, 1 = Chinese (toggled with F2) */
    int app;                 /* 0 = built-in overview, else index into app_table */
    uint64_t ticks;          /* loop iterations, used for the idle clock */
    char line[96];           /* command line buffer */
    uint64_t line_len;
    const char *status;      /* transient message shown in the footer */
};

/* ---- app registry (M5.3) ----------------------------------------------
 * Index 0 is reserved for the built-in overview, so usable apps start at 1
 * and line up with F3..F7. */
static const struct tui_app *app_table[6];

#define APP_COUNT 6

static void tui_apps_init(void)
{
    app_table[0] = 0;                 /* overview, drawn inline by compose() */
    app_table[1] = app_top();
    app_table[2] = app_fm();
    app_table[3] = app_view();
    app_table[4] = app_calc();
    app_table[5] = app_settings();
}

/* Switch to `idx`, notifying the app. Returns 1 when anything changed. */
static int tui_set_app(struct tui_state *st, int idx)
{
    if (idx < 0 || idx >= APP_COUNT)
        return 0;
    if (idx == st->app)
        return 0;
    st->app = idx;
    st->status = 0;
    if (app_table[idx] != 0 && app_table[idx]->on_enter != 0)
        app_table[idx]->on_enter();
    return 1;
}

/* ---- localized labels (M5.3) -----------------------------------------
 * Two parallel string tables: index 0 is English, 1 is Chinese. The TUI keeps
 * the selected language in tui_state.lang and everything that renders text
 * goes through L(), so a single flag flips the whole screen. */
enum {
    L_MEMORY, L_PLUGINS, L_TOTAL, L_USED, L_FREE, L_FRAMES,
    L_NAME, L_VERSION, L_STATE, L_NO_PLUGINS, L_HINT1, L_HINT2,
    L_CLOCK, L_HELP, L_LANG,
    L_COUNT
};

static const char *const lbl_en[L_COUNT] = {
    " Memory ", " Plugins ", "total  ", "used   ", "free   ", "frames ",
    "name", "version", "state",
    "no plugins installed", "search 'basalt plugin'", "on GitHub",
    "clock ", "Esc/F10 exit | Enter run | F2 language", "EN"
};

static const char *const lbl_zh[L_COUNT] = {
    " 内存 ", " 插件 ", "总量  ", "已用  ", "空闲  ", "帧数  ",
    "名称", "版本", "状态",
    "未安装插件", "在 GitHub 搜索", "basalt plugin",
    "时间 ", "Esc/F10 退出 | Enter 执行 | F2 切换语言", "中"
};

static const char *L(const struct tui_state *st, int idx)
{
    return st->lang ? lbl_zh[idx] : lbl_en[idx];
}

/* Draw localized text that may contain CJK. Falls back to the ASCII buffer
 * path when the string is pure ASCII, so the common case stays fast. */
static void buf_ctext(struct cell *b, uint64_t col, uint64_t row,
                      const char *s, uint32_t fg, uint32_t bg)
{
    uint64_t c = col;
    const char *p = s;
    int ascii_only = 1;
    for (const char *q = s; *q; q++)
        if ((unsigned char)*q >= 0x80) { ascii_only = 0; break; }

    if (ascii_only) {
        buf_text(b, col, row, s, fg, bg);
        return;
    }

    /* CJK path: decode UTF-8 and emit either one cell or a 2-cell glyph. We
     * cannot call cjk_text() directly here because that writes to the real
     * framebuffer, and the TUI composes into a shadow buffer first. So this
     * mirrors cjk_text()'s layout rules against the buffer. */
    while (*p && c < cols) {
        unsigned char c0 = (unsigned char)p[0];
        uint32_t cp;
        int extra;
        if (c0 < 0x80) { cp = c0; extra = 0; }
        else if ((c0 & 0xE0) == 0xC0) { cp = c0 & 0x1F; extra = 1; }
        else if ((c0 & 0xF0) == 0xE0) { cp = c0 & 0x0F; extra = 2; }
        else if ((c0 & 0xF8) == 0xF0) { cp = c0 & 0x07; extra = 3; }
        else { p++; continue; }

        int bad = 0;
        for (int i = 1; i <= extra; i++)
            if (((unsigned char)p[i] & 0xC0) != 0x80) { bad = 1; break; }
        if (bad) { p++; continue; }
        for (int i = 1; i <= extra; i++)
            cp = (cp << 6) | ((unsigned char)p[i] & 0x3F);
        p += extra + 1;

        if (cp < 0x80) {
            buf_cell(b, c, row, (char)cp, fg, bg);
            c += 1;
        } else {
            if (c + 2 > cols) break;
            /* Mark the two cells; the flush stage turns these into a glyph
             * blit via fb_glyph16 (see tui_flush). */
            const uint16_t *bmp = cjk_lookup_bmp(cp);
            if (bmp) {
                /* left cell carries the bitmap; the right cell is a filler so
                 * the diff and the cursor arithmetic stay 1:1 with columns. */
                buf_cell(b, c, row, CJK_GLYPH_CELL, fg, bg);
                b[row * CELL_MAX_COLS + c].glyph = bmp;
                buf_cell(b, c + 1, row, CJK_FILLER_CELL, fg, bg);
            } else {
                buf_cell(b, c, row, '[', fg, bg);
                buf_cell(b, c + 1, row, ']', fg, bg);
            }
            c += 2;
        }
    }
}

static void compose(struct cell *b, const struct tui_state *st)
{
    buf_fill(b, 0, 0, cols, rows, C_BG);

    /* ---- status bar ---- */
    buf_fill(b, 0, 0, cols, 1, C_FRAME);
    buf_text(b, 1, 0, "BasaltCore ", C_TEXT, C_FRAME);
    buf_text(b, 12, 0, tui_version_string(), C_TEXT, C_FRAME);
    buf_text(b, 1 + 12 + 6, 0, tui_milestone_string(), C_ACCENT, C_FRAME);

    /* App tab strip: F1 overview, F3..F7 apps. The active one is highlighted
     * so the key map is discoverable without documentation. */
    {
        uint64_t tx = 1 + 12 + 6 + 5;   /* past "M5.1" */
        for (int i = 0; i < APP_COUNT; i++) {
            const char *name;
            int fn;
            if (i == 0) { name = st->lang ? "总览" : "ovw"; fn = 1; }
            else if (app_table[i] == 0) continue;
            else { name = st->lang ? app_table[i]->name_zh : app_table[i]->name_en;
                   fn = i + 2; }
            int active = (i == st->app);
            if (tx + 3 >= cols) break;
            buf_cell(b, tx, 0, 'F', active ? C_ACCENT : C_DIM, C_FRAME);
            buf_cell(b, tx + 1, 0, (char)('0' + fn), active ? C_ACCENT : C_DIM, C_FRAME);
            buf_cell(b, tx + 2, 0, ':', active ? C_ACCENT : C_DIM, C_FRAME);
            buf_ctext(b, tx + 3, 0, name, active ? C_WARN : C_DIM, C_FRAME);
            tx += 3 + cjk_width(name) + 2;
        }
    }

    /* "uptime" as a fake clock driven by loop ticks (no PIT programming yet) */
    const uint64_t t = st->ticks / 400;
    const char *label = L(st, L_CLOCK);
    /* Label width differs per language ("clock " = 6 cells, "时间 " = 5),
     * so derive the position from the right edge instead of a fixed offset. */
    uint64_t label_w = cjk_width(label);
    uint64_t clock_w = 8;                       /* HH:MM:SS */
    uint64_t cx = (cols > label_w + clock_w + 2) ? (cols - label_w - clock_w - 2) : 1;
    buf_ctext(b, cx, 0, label, C_DIM, C_FRAME);
    cx += label_w;
    unsigned long hh = (unsigned long)((t / 3600) % 100), mm = (unsigned long)((t / 60) % 60),
                  ss = (unsigned long)(t % 60);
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

    /* App 0 is the built-in overview (two panels). Any other app draws into
     * the same content rectangle through the canvas interface. */
    if (st->app != 0 && app_table[st->app] != 0 &&
        app_table[st->app]->compose != 0) {
        struct tui_canvas cv;
        cv.cells = (struct tui_cell *)b;
        cv.stride = CELL_MAX_COLS;   /* backing buffer row width */
        cv.cols = cols;
        cv.rows = rows;
        cv.x = 0;
        cv.y = body_y;
        cv.w = cols;
        cv.h = body_h;

        buf_fill(b, 0, body_y, cols, body_h, C_BG);
        app_table[st->app]->compose(&cv);
        goto command_line;
    }

    uint64_t half = cols / 2;

    struct panel mem = { 0, body_y, half, body_h, L(st, L_MEMORY) };
    struct panel plg = { half, body_y, cols - half, body_h, L(st, L_PLUGINS) };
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
    buf_ctext(b, ix, iy, L(st, L_TOTAL), C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy, (unsigned long)total_mib, C_TEXT, C_PANEL);
    buf_text(b, ix + 7 + 5, iy, "MiB", C_DIM, C_PANEL);

    buf_ctext(b, ix, iy + 2, L(st, L_USED), C_DIM, C_PANEL);
    buf_ulong(b, ix + 7, iy + 2, (unsigned long)used_mib, C_TEXT, C_PANEL);
    buf_text(b, ix + 7 + 5, iy + 2, "MiB", C_DIM, C_PANEL);

    buf_ctext(b, ix, iy + 3, L(st, L_FREE), C_DIM, C_PANEL);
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

    buf_ctext(b, ix, iy + 7, L(st, L_FRAMES), C_DIM, C_PANEL);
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
        buf_ctext(b, px, py, L(st, L_NO_PLUGINS), C_DIM, C_PANEL);
        buf_ctext(b, px, py + 2, L(st, L_HINT1), C_DIM, C_PANEL);
        buf_ctext(b, px, py + 3, L(st, L_HINT2), C_DIM, C_PANEL);
    } else {
        buf_ctext(b, px, py, L(st, L_NAME), C_DIM, C_PANEL);
        buf_ctext(b, px + 14, py, L(st, L_VERSION), C_DIM, C_PANEL);
        buf_ctext(b, px + 24, py, L(st, L_STATE), C_DIM, C_PANEL);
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
command_line:;
    uint64_t cy = rows - 2;
    buf_fill(b, 0, cy, cols, 2, C_PANEL);
    buf_text(b, 1, cy, ">", C_ACCENT, C_PANEL);
    for (uint64_t i = 0; i < st->line_len && 3 + i < cols; i++)
        buf_cell(b, 3 + i, cy, st->line[i], C_TEXT, C_PANEL);

    const char *hint = st->status ? st->status : L(st, L_HELP);
    buf_ctext(b, 1, cy + 1, hint, st->status ? C_WARN : C_DIM, C_PANEL);
}

/* Push only the cells that differ from what is already on screen. */
static void flush(void)
{
    for (uint64_t r = 0; r < rows; r++) {
        for (uint64_t c = 0; c < cols; c++) {
            struct cell *n = &frame[r * CELL_MAX_COLS + c];
            struct cell *o = &shadow[r * CELL_MAX_COLS + c];

            /* A CJK left cell carries a glyph pointer and must be drawn as a
             * 16x16 bitmap; the following filler cell must not be painted at
             * all, because fb_glyph16 already covered both cells. Painting the
             * filler is what made hanzi show only their left half. */
            if (n->c == CJK_FILLER_CELL) {
                /* Exception: if this position used to hold ordinary content
                 * (for example a glyph was replaced by a longer one, or the
                 * layout shifted), that content is still on screen under the
                 * new glyph's right half only when nothing was drawn here.
                 * Nothing to do - the glyph covers it. But if the *old* cell
                 * was not transparent to begin with, the glyph has already
                 * painted over it, so merely recording the new state is right. */
                if (o->c != CJK_FILLER_CELL || o->glyph != n->glyph ||
                    o->fg != n->fg || o->bg != n->bg)
                    *o = *n;
                continue;
            }

            if (n->glyph != o->glyph ||
                n->c != o->c || n->fg != o->fg || n->bg != o->bg) {
                if (n->glyph != 0) {
                    hw_glyph16(c, r, n->glyph, n->fg, n->bg);
                } else {
                    hw_cell(c, r, n->c, n->fg, n->bg);
                }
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
    tui_apps_init();
    st.lang = lang_is_zh() ? 1 : 0;   /* follow the global setting (set by `lang` or F2) */
    st.app = 0;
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

        /* F10 always leaves the TUI. Esc leaves the current app first and only
         * leaves the TUI when the overview is already showing - the two-stage
         * behaviour the app-selection comment below describes.
         *
         * This used to break out on Esc unconditionally, before the app branch
         * ever ran, so the later "Esc leaves the app" case was dead code: Esc
         * inside an app discarded the whole session, taking any in-progress
         * state (a half-typed expression in calc, a scroll position) with it.
         * F10 remains the one-keystroke escape. */
        if (k == KBD_KEY_F10)
            break;

        if (k == 27) {
            if (st.app != 0) {
                tui_set_app(&st, 0);
                continue;
            }
            break;
        }

        if (k == KBD_KEY_F2) {       /* toggle the global language setting */
            lang_set(lang_is_zh() ? LANG_EN_US : LANG_ZH_CN);
            st.lang = lang_is_zh() ? 1 : 0;
            st.status = 0;
            continue;
        }

        /* ---- app selection and key forwarding (M5.3) ----
         * F1 = overview, F3..F7 = top/fm/view/calc/settings. Inside an app,
         * ordinary keys go to it; Esc leaves the app and returns to the
         * overview (a second Esc leaves the TUI). */
        if (k == KBD_KEY_F1) { tui_set_app(&st, 0); continue; }
        if (k == KBD_KEY_F3) { tui_set_app(&st, 1); continue; }
        if (k == KBD_KEY_F4) { tui_set_app(&st, 2); continue; }
        if (k == KBD_KEY_F5) { tui_set_app(&st, 3); continue; }
        if (k == KBD_KEY_F6) { tui_set_app(&st, 4); continue; }
        if (k == KBD_KEY_F7) { tui_set_app(&st, 5); continue; }

        if (st.app != 0 && app_table[st.app] != 0) {
            /* Esc was handled above (it returns to the overview), so an app
             * never sees it here. */
            int r = app_table[st.app]->on_key ? app_table[st.app]->on_key(k) : 0;
            if (r == 2) {            /* app asked to hand over (fm -> view) */
                tui_set_app(&st, 3);
            }
            continue;
        }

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
