/*
 * Basalt - TUI app: fm (file manager, M5.3).
 *
 * Lists the in-memory VFS. Enter on a file switches to the viewer; directories
 * are listed but not navigable yet (the VFS is flat, so "/etc/version" and
 * "/proc/meminfo" are the entries that exist).
 */
#include "tui/app.h"
#include "tui/cjk.h"
#include "lang/lang.h"
#include "vfs/vfs.h"
#include <stdint.h>

static int sel;
static int scroll;

/* Set by fm when the user asks to view a file; the TUI shell reads it. */
int fm_request_view = -1;

static const char *T(int zh, int en)
{
    static const char *const zh_s[] = {
        " 文件管理器 ", "名称", "大小", "类型", "目录", "文件", "空",
        "Enter 查看，上下键选择"
    };
    static const char *const en_s[] = {
        " fm ", "name", "size", "type", "dir", "file", "empty",
        "Enter views, Up/Down selects"
    };
    return lang_is_zh() ? zh_s[zh] : en_s[en];
}

static void size_str(char *out, uint32_t n)
{
    if (n < 1024) {
        int p = 0;
        char t[12];
        int k = 0;
        if (n == 0) t[k++] = '0';
        while (n) { t[k++] = (char)('0' + (n % 10)); n /= 10; }
        while (k) out[p++] = t[--k];
        out[p++] = 'B';
        out[p] = 0;
    } else {
        uint32_t k = n / 1024;
        int p = 0;
        char t[12];
        int m = 0;
        if (k == 0) t[m++] = '0';
        while (k) { t[m++] = (char)('0' + (k % 10)); k /= 10; }
        while (m) out[p++] = t[--m];
        out[p++] = 'K';
        out[p] = 0;
    }
}

void fm_compose(struct tui_canvas *cv)
{
    uint64_t x = cv->x, y = cv->y, w = cv->w, h = cv->h;
    tui_box(cv, x, y, w, h, T(0, 0), TC_FRAME, TC_ACCENT, TC_PANEL);

    uint64_t rx = x + 2, ry = y + 2;
    tui_ctext(cv, rx, ry, T(1, 1), TC_DIM, TC_PANEL);
    tui_ctext(cv, rx + 20, ry, T(2, 2), TC_DIM, TC_PANEL);
    tui_ctext(cv, rx + 28, ry, T(3, 3), TC_DIM, TC_PANEL);

    int n = vfs_count();
    uint64_t avail = (h > 5) ? h - 5 : 1;
    if ((uint64_t)scroll + avail > (uint64_t)n)
        scroll = (n > (int)avail) ? n - (int)avail : 0;
    if (sel < scroll) scroll = sel;
    if ((uint64_t)sel >= (uint64_t)scroll + avail) scroll = sel - (int)avail + 1;

    for (uint64_t i = 0; i < avail; i++) {
        int idx = scroll + (int)i;
        if (idx >= n)
            break;
        const struct vfs_entry *e = vfs_get(idx);
        if (!e)
            continue;
        uint64_t row = ry + 2 + i;
        int active = (idx == sel);
        uint32_t bg = active ? TC_FRAME : TC_PANEL;
        uint32_t fg = active ? TC_WARN : TC_TEXT;

        tui_put(cv, rx - 1, row, active ? '>' : ' ', TC_WARN, bg);
        tui_text(cv, rx, row, e->name, fg, bg);

        char sz[16];
        if (e->is_dir) {
            sz[0] = '-';
            sz[1] = 0;
        } else {
            size_str(sz, e->size);
        }
        tui_text(cv, rx + 20, row, sz, TC_DIM, bg);
        tui_ctext(cv, rx + 28, row, e->is_dir ? T(4, 4) : T(5, 5),
                  e->is_dir ? TC_ACCENT : TC_OK, bg);
    }

    if (n == 0)
        tui_ctext(cv, rx, ry + 2, T(6, 6), TC_DIM, TC_PANEL);

    /* footer: total */
    uint64_t tx = x + w - 24;
    if (w > 30) {
        tui_ulong(cv, tx, y + h - 2, (unsigned long)vfs_total_bytes(), 8,
                  TC_DIM, TC_PANEL);
        tui_text(cv, tx + 9, y + h - 2, "B", TC_DIM, TC_PANEL);
    }
    tui_ctext(cv, rx, y + h - 2, T(7, 7), TC_DIM, TC_PANEL);
}

int fm_key(int key)
{
    int n = vfs_count();
    if (key == 0x100 && sel > 0) { sel--; return 1; }
    if (key == 0x101 && sel + 1 < n) { sel++; return 1; }
    if (key == 0x104) { sel = 0; return 1; }         /* Home */
    if (key == 0x105) { sel = n ? n - 1 : 0; return 1; } /* End */
    if (key == '\n') {
        const struct vfs_entry *e = vfs_get(sel);
        if (e && !e->is_dir) { fm_request_view = sel; return 2; }
        return 0;
    }
    return 0;
}

void fm_enter(void) { sel = 0; scroll = 0; }

static const struct tui_app fm_app = {
    "fm", "文件管理器", fm_compose, fm_key, fm_enter
};
const struct tui_app *app_fm(void) { return &fm_app; }

/* Let the viewer know which file to open. */
int fm_take_view_request(void)
{
    int r = fm_request_view;
    fm_request_view = -1;
    return r;
}
