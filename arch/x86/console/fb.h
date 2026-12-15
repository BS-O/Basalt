/* Basalt - linear framebuffer text console sink (L1 HAL). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Configure the sink; safe to call with addr==0 (sink stays disabled). */
void fb_init(void *addr, uint64_t width, uint64_t height, uint64_t pitch,
             uint16_t bpp, uint8_t memory_model);
void fb_putc(char c);
void fb_clear(void); /* wipe to black, cursor home */
int fb_ok(void); /* nonzero if a usable 32bpp RGB framebuffer is active */
uint64_t fb_columns(void); /* text columns, 0 when the framebuffer is off */
uint64_t fb_rows(void);    /* text rows, 0 when the framebuffer is off */
void fb_set_fg(uint32_t rgb); /* set glyph colour, 0x00RRGGBB */

/* ---- TUI support (M5) -------------------------------------------------
 * These are additive: fb_putc keeps its scrolling behaviour for the shell.
 * The TUI drives the screen with fb_cell/fb_fill and its own cursor, so it
 * never triggers fb_putc's auto-scroll. */

/* Draw one character cell at (col,row) with explicit foreground/background
 * colours. Out-of-range coordinates are ignored. */
void fb_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);

/* Fill a w x h cell rectangle with a background colour (no glyphs). */
void fb_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg);

/* Draw a 16x16 bitmap glyph across two adjacent 8-wide cells (M5.3 CJK). */
void fb_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16,
                uint32_t fg, uint32_t bg);

/* Move the shell's text cursor (in cells). Used to park the cursor before the
 * TUI takes over and to put it back on exit. */
void fb_goto(uint64_t col, uint64_t row);

/* Read the shell's current text cursor position (in cells). */
void fb_cursor(uint64_t *col, uint64_t *row);

#ifdef __cplusplus
}
#endif
