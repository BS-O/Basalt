/*
 * Basalt - TUI canvas helpers and app registry (M5.3).
 *
 * The drawing helpers operate on the shadow buffer, so apps never touch the
 * framebuffer directly and every frame goes through the same diff path.
 */
#include "app.h"
#include "cjk.h"
#include <stdint.h>

/* The backing buffer is row-major with its own stride (CELL_MAX_COLS), which
 * is wider than the visible screen. Using cv->cols here would index the wrong
 * cell for every row past the first. */
static struct tui_cell *at(struct tui_canvas *cv, uint64_t x, uint64_t y)
{
    if (x >= cv->cols || y >= cv->rows)
        return 0;
    return &cv->cells[y * cv->stride + x];
}

void tui_put(struct tui_canvas *cv, uint64_t x, uint64_t y, char c,
             uint32_t fg, uint32_t bg)
{
    struct tui_cell *cell = at(cv, x, y);
    if (!cell)
        return;
    cell->c = c;
    cell->fg = fg;
    cell->bg = bg;
    cell->glyph = 0;
}

void tui_text(struct tui_canvas *cv, uint64_t x, uint64_t y, const char *s,
              uint32_t fg, uint32_t bg)
{
    while (s && *s) {
        tui_put(cv, x++, y, *s++, fg, bg);
        if (x >= cv->cols)
            break;
    }
}

/* CJK-aware text: a hanzi occupies two cells and is marked with a glyph
 * pointer, exactly like the main TUI composes it. Uses at() so the row stride
 * is respected. */
void tui_ctext(struct tui_canvas *cv, uint64_t x, uint64_t y, const char *s,
               uint32_t fg, uint32_t bg)
{
    while (s && *s) {
        unsigned char c0 = (unsigned char)s[0];
        if (c0 < 0x80) {
            tui_put(cv, x++, y, (char)c0, fg, bg);
            s++;
            continue;
        }

        /* Decode one UTF-8 sequence. */
        uint32_t cp;
        int extra;
        if ((c0 & 0xE0) == 0xC0) { cp = c0 & 0x1F; extra = 1; }
        else if ((c0 & 0xF0) == 0xE0) { cp = c0 & 0x0F; extra = 2; }
        else if ((c0 & 0xF8) == 0xF0) { cp = c0 & 0x07; extra = 3; }
        else { s++; continue; }

        int bad = 0;
        for (int i = 1; i <= extra; i++)
            if (((unsigned char)s[i] & 0xC0) != 0x80) { bad = 1; break; }
        if (bad) { s++; continue; }
        for (int i = 1; i <= extra; i++)
            cp = (cp << 6) | ((unsigned char)s[i] & 0x3F);
        s += extra + 1;

        const uint16_t *bmp = cjk_lookup_bmp(cjk_alias(cp));
        if (bmp != 0 && x + 1 < cv->cols) {
            struct tui_cell *left = at(cv, x, y);
            struct tui_cell *right = at(cv, x + 1, y);
            if (left) {
                left->c = 0x01;
                left->fg = fg;
                left->bg = bg;
                left->glyph = bmp;
            }
            if (right) {
                right->c = 0x02;   /* filler: flush() leaves it alone */
                right->fg = fg;
                right->bg = bg;
                right->glyph = 0;
            }
            x += 2;
        } else {
            /* No glyph, or no room for two cells: emit a single '?' and
             * advance by one. Advancing by two here (as an earlier version
             * did) pushed the cursor past the row boundary and made the next
             * hanzi start on the following line. */
            tui_put(cv, x, y, '?', fg, bg);
            x += 1;
        }
    }
}

void tui_fill(struct tui_canvas *cv, uint64_t x, uint64_t y, uint64_t w, uint64_t h,
              uint32_t bg)
{
    for (uint64_t r = y; r < y + h && r < cv->rows; r++)
        for (uint64_t c = x; c < x + w && c < cv->cols; c++)
            tui_put(cv, c, r, ' ', TC_TEXT, bg);
}

void tui_box(struct tui_canvas *cv, uint64_t x, uint64_t y, uint64_t w, uint64_t h,
             const char *title, uint32_t frame, uint32_t fg, uint32_t bg)
{
    if (w < 3 || h < 2)
        return;
    tui_fill(cv, x, y, w, h, bg);

    tui_put(cv, x, y, '+', frame, bg);
    tui_put(cv, x + w - 1, y, '+', frame, bg);
    tui_put(cv, x, y + h - 1, '+', frame, bg);
    tui_put(cv, x + w - 1, y + h - 1, '+', frame, bg);
    for (uint64_t c = x + 1; c + 1 < x + w; c++) {
        tui_put(cv, c, y, '-', frame, bg);
        tui_put(cv, c, y + h - 1, '-', frame, bg);
    }
    for (uint64_t r = y + 1; r + 1 < y + h; r++) {
        tui_put(cv, x, r, '|', frame, bg);
        tui_put(cv, x + w - 1, r, '|', frame, bg);
    }
    if (title && *title)
        tui_ctext(cv, x + 2, y, title, fg, bg);
}

void tui_ulong(struct tui_canvas *cv, uint64_t x, uint64_t y, unsigned long v,
               uint64_t width, uint32_t fg, uint32_t bg)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }

    /* right align inside `width` */
    uint64_t start = x;
    if (width > (uint64_t)n)
        start = x + width - (uint64_t)n;
    for (int i = 0; i < n; i++)
        tui_put(cv, start + (uint64_t)i, y, t[n - 1 - i], fg, bg);
}
