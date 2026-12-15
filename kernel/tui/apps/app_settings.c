/*
 * Basalt - TUI app: settings (M5.3).
 *
 * A small list of adjustable items. Today it holds the language; the list is
 * structured so more rows (theme, default view) can be added without touching
 * the input handling. Keys: Up/Down select, Enter/Space toggle.
 */
#include "tui/app.h"
#include "tui/cjk.h"
#include "lang/lang.h"
#include <stdint.h>

static int sel;

static const char *T(int zh, int en)
{
    static const char *const zh_s[] = {
        " 设置 ", "语言", "主题", "默认视图", "深色", "浅色", "系统监视",
        "上下键选择，Enter 切换"
    };
    static const char *const en_s[] = {
        " settings ", "language", "theme", "default view", "dark", "light",
        "top", "Up/Down select, Enter toggles"
    };
    return lang_is_zh() ? zh_s[zh] : en_s[en];
}

#define ROWS 3

void settings_compose(struct tui_canvas *cv)
{
    uint64_t x = cv->x, y = cv->y, w = cv->w, h = cv->h;
    tui_box(cv, x, y, w, h, T(0, 0), TC_FRAME, TC_ACCENT, TC_PANEL);

    static const char *const names_en[ROWS] = { "language", "theme", "default view" };
    static const char *const names_zh[ROWS] = { "语言", "主题", "默认视图" };
    (void)names_en;
    (void)names_zh;

    uint64_t rx = x + 3, ry = y + 3;
    for (int i = 0; i < ROWS; i++) {
        uint64_t row = ry + (uint64_t)i * 2;
        uint32_t bg = (i == sel) ? TC_FRAME : TC_PANEL;
        uint32_t fg = (i == sel) ? TC_WARN : TC_TEXT;

        tui_put(cv, rx, row, i == sel ? '>' : ' ', TC_WARN, bg);

        const char *label = (i == 0) ? T(1, 1) : (i == 1 ? T(2, 2) : T(3, 3));
        tui_ctext(cv, rx + 2, row, label, fg, bg);

        /* value column */
        const char *val = "-";
        if (i == 0)
            val = lang_current();
        else if (i == 1)
            val = T(4, 4);          /* only the dark theme exists so far */
        else if (i == 2)
            val = T(6, 6);
        /* The value column can hold hanzi (深色, 系统监视), so it must go
         * through the CJK-aware path. Using tui_text() here rendered every
         * non-ASCII value as '?'. */
        tui_ctext(cv, rx + 20, row, val, TC_OK, bg);
    }

    tui_ctext(cv, rx, y + h - 2, T(7, 7), TC_DIM, TC_PANEL);
}

int settings_key(int key)
{
    if (key == 0x100) {                 /* Up */
        if (sel > 0) { sel--; return 1; }
    }
    if (key == 0x101) {                 /* Down */
        if (sel + 1 < ROWS) { sel++; return 1; }
    }
    if (key == '\n' || key == ' ') {
        if (sel == 0) {
            /* cycle the language */
            lang_set(lang_is_zh() ? LANG_EN_US : LANG_ZH_CN);
            return 1;
        }
        return 1;   /* other rows are display-only for now */
    }
    return 0;
}

void settings_enter(void) { sel = 0; }

static const struct tui_app settings_app = {
    "settings", "设置", settings_compose, settings_key, settings_enter
};
const struct tui_app *app_settings(void) { return &settings_app; }
