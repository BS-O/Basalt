/*
 * Basalt - TUI app: view (text viewer, M5.3).
 *
 * Shows one VFS entry with wrapping-free horizontal scroll and vertical
 * scrolling. Opened from fm (Enter on a file) or directly as the default app.
 * Keys: Up/Down/PgUp/PgDn scroll, Left/Right scroll horizontally, Enter/Esc->
 * back to the caller is handled by the shell.
 */
#include "tui/app.h"
#include "tui/cjk.h"
#include "lang/lang.h"
#include "vfs/vfs.h"
#include <stdint.h>

static int file_idx = -1;
static int top_line;
static int left_col;

int view_take_open_request = -1;

static const char *T(int zh, int en)
{
    static const char *const zh_s[] = { " 文本查看 ", "空文件", "文件未找到" };
    static const char *const en_s[] = { " view ", "empty file", "file not found" };
    return lang_is_zh() ? zh_s[zh] : en_s[en];
}

void view_open(int idx)
{
    file_idx = idx;
    top_line = 0;
    left_col = 0;
}

void view_compose(struct tui_canvas *cv)
{
    uint64_t x = cv->x, y = cv->y, w = cv->w, h = cv->h;

    const struct vfs_entry *e = (file_idx >= 0) ? vfs_get(file_idx) : 0;
    char title[40];
    int p = 0;
    const char *t = T(0, 0);
    while (*t && p < 30) title[p++] = *t++;
    if (e) {
        title[p++] = ' ';
        for (int i = 0; e->name[i] && p < 38; i++)
            title[p++] = e->name[i];
    }
    title[p] = 0;

    tui_box(cv, x, y, w, h, title, TC_FRAME, TC_ACCENT, TC_PANEL);

    if (!e) {
        tui_ctext(cv, x + 2, y + 2, T(2, 2), TC_WARN, TC_PANEL);
        return;
    }
    if (!e->content || e->size == 0) {
        tui_ctext(cv, x + 2, y + 2, T(1, 1), TC_DIM, TC_PANEL);
        return;
    }

    /* Render from top_line, skipping left_col characters per line. */
    uint64_t inner_w = (w > 4) ? w - 4 : 1;
    uint64_t inner_h = (h > 4) ? h - 4 : 1;
    const char *s = e->content;
    int line = 0;
    uint64_t drawn = 0;

    while (*s && drawn < inner_h) {
        const char *eol = s;
        while (*eol && *eol != '\n') eol++;

        if (line >= top_line) {
            const char *q = s;
            int skip = left_col;
            while (skip-- > 0 && q < eol) q++;
            uint64_t col = x + 2;
            uint64_t limit = x + 2 + inner_w;
            while (q < eol && col < limit) {
                char ch = *q++;
                if (ch == '\t') {
                    for (int i = 0; i < 4 && col < limit; i++)
                        tui_put(cv, col++, y + 2 + drawn, ' ', TC_TEXT, TC_PANEL);
                } else {
                    tui_put(cv, col++, y + 2 + drawn, ch, TC_TEXT, TC_PANEL);
                }
            }
            drawn++;
        }

        line++;
        if (*eol == 0)
            break;
        s = eol + 1;
    }

    /* footer: position */
    char info[32];
    int k = 0;
    info[k++] = 'L';
    {
        char nb[12];
        int n = 0;
        int v = top_line + 1;
        if (v == 0) nb[n++] = '0';
        while (v) { nb[n++] = (char)('0' + (v % 10)); v /= 10; }
        while (n) info[k++] = nb[--n];
    }
    info[k] = 0;
    tui_text(cv, x + 2, y + h - 2, info, TC_DIM, TC_PANEL);
}

int view_key(int key)
{
    const struct vfs_entry *e = (file_idx >= 0) ? vfs_get(file_idx) : 0;
    if (!e || !e->content)
        return 0;

    /* count lines */
    int lines = 1;
    for (const char *s = e->content; *s; s++)
        if (*s == '\n') lines++;

    if (key == 0x100) { if (top_line > 0) { top_line--; return 1; } }
    if (key == 0x101) { if (top_line + 1 < lines) { top_line++; return 1; } }
    if (key == 0x102) { top_line = 0; return 1; }                    /* PgUp */
    if (key == 0x103) {                                              /* PgDn */
        if (top_line + 10 < lines) { top_line += 10; return 1; }
        top_line = lines - 1;
        return 1;
    }
    if (key == 0x104) { top_line = 0; left_col = 0; return 1; }      /* Home */
    if (key == 0x106) { if (left_col > 0) { left_col -= 8; return 1; } }
    if (key == 0x107) { left_col += 8; return 1; }
    return 0;
}

void view_enter(void)
{
    /* fm hands the chosen index over through view_take_open_request(). */
    extern int fm_take_view_request(void);
    int req = fm_take_view_request();
    if (req >= 0)
        view_open(req);
    else if (file_idx < 0)
        view_open(vfs_find("/etc/motd"));
}

static const struct tui_app view_app = {
    "view", "文本查看", view_compose, view_key, view_enter
};
const struct tui_app *app_view(void) { return &view_app; }
