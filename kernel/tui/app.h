/* Basalt - TUI application interface (M5.3).
 *
 * The TUI shell owns the screen, the shadow buffer and the event loop. An
 * "app" only describes what to draw inside the content area and how to react
 * to keys, which keeps every app free of framebuffer details.
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One text cell in the shadow buffer. Mirrors struct cell in tui.c. */
struct tui_cell {
    char c;
    uint32_t fg;
    uint32_t bg;
    const uint16_t *glyph;   /* non-NULL: a 16x16 CJK bitmap at this cell */
};

/* Drawing surface handed to an app. Coordinates are absolute screen cells. */
struct tui_canvas {
    struct tui_cell *cells;
    uint64_t stride;          /* cells per row in the backing buffer; NOT cols */
    uint64_t cols;            /* visible columns */
    uint64_t rows;            /* visible rows */
    /* Content region the app may use (below the title bar, above the status
     * bar and the hint line). */
    uint64_t x, y, w, h;
};

struct tui_app {
    const char *name_en;      /* shown in the title bar / tab strip */
    const char *name_zh;
    /* Draw the whole content area. Called once per frame. */
    void (*compose)(struct tui_canvas *cv);
    /* Handle a key. Return 1 if the frame needs redrawing, 2 to leave the app,
     * 0 to ignore the key. */
    int (*on_key)(int key);
    /* Called when the app becomes active. Optional. */
    void (*on_enter)(void);
};

/* ---- canvas helpers (implemented in tui.c) ---------------------------- */
void tui_put(struct tui_canvas *cv, uint64_t x, uint64_t y, char c,
             uint32_t fg, uint32_t bg);
void tui_text(struct tui_canvas *cv, uint64_t x, uint64_t y, const char *s,
              uint32_t fg, uint32_t bg);
void tui_ctext(struct tui_canvas *cv, uint64_t x, uint64_t y, const char *s,
               uint32_t fg, uint32_t bg);
void tui_fill(struct tui_canvas *cv, uint64_t x, uint64_t y, uint64_t w, uint64_t h,
              uint32_t bg);
/* Draw a box with a title; returns nothing. */
void tui_box(struct tui_canvas *cv, uint64_t x, uint64_t y, uint64_t w, uint64_t h,
             const char *title, uint32_t frame, uint32_t fg, uint32_t bg);
/* Decimal, right-aligned into `width` cells. */
void tui_ulong(struct tui_canvas *cv, uint64_t x, uint64_t y, unsigned long v,
               uint64_t width, uint32_t fg, uint32_t bg);

/* ---- shared palette --------------------------------------------------- */
#define TC_BG      0x000a0a0du
#define TC_PANEL   0x00131316u
#define TC_FRAME   0x00303844u
#define TC_TEXT    0x00e9e9ecu
#define TC_DIM     0x009096a0u
#define TC_ACCENT  0x006cb6ffu
#define TC_OK      0x0034d399u
#define TC_WARN    0x00fbbf24u
#define TC_ERR     0x00ff8078u
#define TC_BARBG   0x00222a33u

#ifdef __cplusplus
}
#endif
