/*
 * Basalt - TUI app: top (system monitor, M5.3).
 *
 * Shows the same live numbers as the main status screen plus a scrolling
 * plugin table and a memory bar. Keyboard: Up/Down scroll the plugin list.
 */
#include "tui/app.h"
#include "tui/cjk.h"
#include "lang/lang.h"
#include <stdint.h>

extern uint64_t sh_pmm_total(void);
extern uint64_t sh_pmm_used(void);
extern uint64_t sh_plugins_count(void);
extern const char *sh_plugin_name(uint64_t i);
extern const char *sh_plugin_version(uint64_t i);
extern int sh_plugin_state(uint64_t i);

static int scroll;

static const char *T(int zh, int en)
{
    static const char *const zh_s[] = {
        " 系统监视 ", "内存", "插件", "总量", "已用", "空闲", "使用率", "名称", "版本", "状态",
        "正常", "失败", "等待", "无插件"
    };
    static const char *const en_s[] = {
        " top ", "Memory", "Plugins", "total", "used", "free", "usage", "name",
        "version", "state", "ok", "fail", "reg", "no plugins"
    };
    return lang_is_zh() ? zh_s[zh] : en_s[en];
}

void top_compose(struct tui_canvas *cv)
{
    uint64_t x = cv->x, y = cv->y, w = cv->w, h = cv->h;
    uint64_t half = w / 2;

    tui_box(cv, x, y, half, h, T(1, 1), TC_FRAME, TC_ACCENT, TC_PANEL);

    uint64_t total = sh_pmm_total();
    uint64_t used = sh_pmm_used();
    uint64_t total_mib = total * 4 / 1024;
    uint64_t used_mib = used * 4 / 1024;
    uint64_t permille = total ? (used * 1000) / total : 0;

    uint64_t ix = x + 2, iy = y + 2;
    tui_ctext(cv, ix, iy, T(3, 3), TC_DIM, TC_PANEL);
    tui_ulong(cv, ix + 10, iy, (unsigned long)total_mib, 6, TC_TEXT, TC_PANEL);
    tui_text(cv, ix + 17, iy, "MiB", TC_DIM, TC_PANEL);

    tui_ctext(cv, ix, iy + 1, T(4, 4), TC_DIM, TC_PANEL);
    tui_ulong(cv, ix + 10, iy + 1, (unsigned long)used_mib, 6, TC_TEXT, TC_PANEL);
    tui_text(cv, ix + 17, iy + 1, "MiB", TC_DIM, TC_PANEL);

    tui_ctext(cv, ix, iy + 2, T(5, 5), TC_DIM, TC_PANEL);
    tui_ulong(cv, ix + 10, iy + 2, (unsigned long)(total_mib - used_mib), 6,
              TC_TEXT, TC_PANEL);
    tui_text(cv, ix + 17, iy + 2, "MiB", TC_DIM, TC_PANEL);

    /* usage bar */
    tui_ctext(cv, ix, iy + 4, T(6, 6), TC_DIM, TC_PANEL);
    uint64_t bar_w = (half > 26) ? half - 22 : 8;
    uint64_t filled = total ? (used * bar_w) / total : 0;
    tui_put(cv, ix + 8, iy + 4, '[', TC_DIM, TC_PANEL);
    for (uint64_t i = 0; i < bar_w; i++)
        tui_put(cv, ix + 9 + i, iy + 4, i < filled ? '#' : '-',
                i < filled ? (permille > 800 ? TC_WARN : TC_OK) : TC_BARBG, TC_PANEL);
    tui_put(cv, ix + 9 + bar_w, iy + 4, ']', TC_DIM, TC_PANEL);

    tui_ulong(cv, ix + 11 + bar_w, iy + 4, (unsigned long)(permille / 10), 3,
              TC_TEXT, TC_PANEL);
    tui_put(cv, ix + 14 + bar_w, iy + 4, '.', TC_DIM, TC_PANEL);
    tui_put(cv, ix + 15 + bar_w, iy + 4, (char)('0' + permille % 10), TC_TEXT, TC_PANEL);
    tui_put(cv, ix + 16 + bar_w, iy + 4, '%', TC_DIM, TC_PANEL);

    /* ---- plugin table ---- */
    tui_box(cv, x + half, y, w - half, h, T(2, 2), TC_FRAME, TC_ACCENT, TC_PANEL);
    uint64_t px = x + half + 2, py = y + 2;
    uint64_t n = sh_plugins_count();

    tui_ctext(cv, px, py, T(7, 7), TC_DIM, TC_PANEL);
    tui_ctext(cv, px + 14, py, T(8, 8), TC_DIM, TC_PANEL);
    tui_ctext(cv, px + 24, py, T(9, 9), TC_DIM, TC_PANEL);

    uint64_t rows_avail = (h > 5) ? h - 5 : 1;
    if (n == 0) {
        tui_ctext(cv, px, py + 2, T(13, 13), TC_DIM, TC_PANEL);
    } else {
        if ((uint64_t)scroll + rows_avail > n)
            scroll = (int)((n > rows_avail) ? n - rows_avail : 0);
        for (uint64_t i = 0; i < rows_avail; i++) {
            uint64_t idx = (uint64_t)scroll + i;
            if (idx >= n)
                break;
            uint64_t row = py + 2 + i;
            tui_text(cv, px, row, sh_plugin_name(idx), TC_TEXT, TC_PANEL);
            tui_text(cv, px + 14, row, sh_plugin_version(idx), TC_DIM, TC_PANEL);
            int ps = sh_plugin_state((uint64_t)idx);
            tui_ctext(cv, px + 24, row,
                      ps > 0 ? T(10, 10) : (ps < 0 ? T(11, 11) : T(12, 12)),
                      ps > 0 ? TC_OK : (ps < 0 ? TC_WARN : TC_DIM), TC_PANEL);
        }
    }
}

int top_key(int key)
{
    uint64_t n = sh_plugins_count();
    if (key == 0x100) {            /* Up */
        if (scroll > 0) { scroll--; return 1; }
    }
    if (key == 0x101) {            /* Down */
        if ((uint64_t)(scroll + 1) < n) { scroll++; return 1; }
    }
    return 0;
}

void top_enter(void) { scroll = 0; }

#include "tui/app.h"
static const struct tui_app top_app = {
    "top", "系统监视", top_compose, top_key, top_enter
};
const struct tui_app *app_top(void) { return &top_app; }
