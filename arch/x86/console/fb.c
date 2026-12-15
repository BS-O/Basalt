/*
 * Basalt - framebuffer text console (L1 HAL).
 *
 * Draws 8x16 glyphs from the generated Terminus font (third_party/terminus,
 * ADR-004) into a 32bpp linear RGB framebuffer provided by Limine (ADR-002).
 * Includes newline handling with simple scroll.
 */
#include "fb.h"
#include "terminus_font.h"

#define FG_WHITE 0x00FFFFFFu
#define GLYPH_H FONT_H
#define GLYPH_W FONT_W

static volatile uint32_t *fb_base;
static uint64_t fb_width, fb_height, fb_pitch;
static int fb_active = 0;
static uint64_t cur_x, cur_y; /* in pixels */
static uint32_t fg_color = FG_WHITE;

void fb_set_fg(uint32_t rgb) { fg_color = rgb & 0x00ffffffu; }

void fb_init(void *addr, uint64_t width, uint64_t height, uint64_t pitch,
             uint16_t bpp, uint8_t memory_model)
{
    if (addr == 0 || bpp != 32 || memory_model != 1 /* LIMINE_FRAMEBUFFER_RGB */ ||
        width == 0 || height < GLYPH_H || pitch < width * 4) {
        fb_active = 0;
        return;
    }
    fb_base = (volatile uint32_t *)addr;
    fb_width = width;
    fb_height = height;
    fb_pitch = pitch;
    cur_x = 0;
    cur_y = 0;
    fb_active = 1;

    /* clear screen to black */
    for (uint64_t row = 0; row < fb_height; row++) {
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base + row * fb_pitch);
        for (uint64_t col = 0; col < fb_width; col++)
            line[col] = 0;
    }
}

int fb_ok(void)
{
    return fb_active;
}

uint64_t fb_columns(void)
{
    return fb_active ? fb_width / GLYPH_W : 0;
}

void fb_clear(void)
{
    if (!fb_active) return;
    for (uint64_t row = 0; row < fb_height; row++) {
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base + row * fb_pitch);
        for (uint64_t col = 0; col < fb_width; col++)
            line[col] = 0;
    }
    cur_x = 0;
    cur_y = 0;
}

static void fb_newline(void)
{
    cur_x = 0;
    cur_y += GLYPH_H;
    if (cur_y + GLYPH_H > fb_height) {
        if (fb_height < GLYPH_H) { /* defensive: never underflow move_bytes */
            cur_y = 0;
            return;
        }
        /* scroll one text row up: memmove, then clear the last row */
        uint64_t move_bytes = (fb_height - GLYPH_H) * fb_pitch;
        volatile uint8_t *base = (volatile uint8_t *)fb_base;
        for (uint64_t i = 0; i < move_bytes; i++)
            base[i] = base[i + GLYPH_H * fb_pitch];
        for (uint64_t row = fb_height - GLYPH_H; row < fb_height; row++) {
            volatile uint32_t *line =
                (volatile uint32_t *)(base + row * fb_pitch);
            for (uint64_t col = 0; col < fb_width; col++)
                line[col] = 0;
        }
        cur_y = fb_height - GLYPH_H;
    }
}

void fb_putc(char c)
{
    if (!fb_active)
        return;

    if (c == '\n') {
        fb_newline();
        return;
    }
    if (c == '\r') {
        cur_x = 0;
        return;
    }
    if (c == '\b') {
        if (cur_x >= GLYPH_W) cur_x -= GLYPH_W;
        return;
    }

    if (c < FONT_FIRST || c > FONT_LAST)
        c = '?';

    const uint8_t *glyph = &font_glyphs[(c - FONT_FIRST) * GLYPH_H];
    for (int row = 0; row < GLYPH_H; row++) {
        uint8_t bits = glyph[row];
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base +
                                  (cur_y + row) * fb_pitch);
        for (int col = 0; col < GLYPH_W; col++) {
            /* Paint the background too: a space must erase the old glyph,
             * otherwise backspace and history redraws leave remnants. */
            line[cur_x + col] = (bits & (0x80u >> col)) ? fg_color : 0;
        }
    }

    cur_x += GLYPH_W;
    if (cur_x + GLYPH_W > fb_width)
        fb_newline();
}

/* ---- TUI support ------------------------------------------------------ */

uint64_t fb_rows(void)
{
    return fb_active ? fb_height / GLYPH_H : 0;
}

void fb_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg)
{
    if (!fb_active) return;
    uint64_t cols = fb_width / GLYPH_W;
    uint64_t rows = fb_height / GLYPH_H;
    if (col >= cols || row >= rows) return;

    if (c < FONT_FIRST || c > FONT_LAST)
        c = (c == 0) ? ' ' : '?';

    const uint8_t *glyph = &font_glyphs[(c - FONT_FIRST) * GLYPH_H];
    uint64_t px = col * GLYPH_W;
    uint64_t py = row * GLYPH_H;
    fg &= 0x00ffffffu;
    bg &= 0x00ffffffu;

    for (int r = 0; r < GLYPH_H; r++) {
        uint8_t bits = glyph[r];
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base + (py + r) * fb_pitch);
        for (int x = 0; x < GLYPH_W; x++)
            line[px + x] = (bits & (0x80u >> x)) ? fg : bg;
    }
}

/*
 * Draw a 16x16 bitmap glyph occupying two adjacent 8-wide character cells.
 * `rows16` holds 16 rows with MSB = leftmost pixel, matching the layout that
 * tools/genfont_cjk.py emits.
 */
void fb_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16,
                uint32_t fg, uint32_t bg)
{
    if (!fb_active || rows16 == 0) return;
    uint64_t cols = fb_width / GLYPH_W;
    uint64_t rows = fb_height / GLYPH_H;
    if (col + 1 >= cols || row >= rows) return;

    uint64_t px = col * GLYPH_W;
    uint64_t py = row * GLYPH_H;
    fg &= 0x00ffffffu;
    bg &= 0x00ffffffu;

    for (int r = 0; r < 16; r++) {
        uint16_t bits = rows16[r];
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base + (py + r) * fb_pitch);
        for (int x = 0; x < 16; x++)
            line[px + x] = (bits & (0x8000u >> x)) ? fg : bg;
    }
}

void fb_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg)
{
    if (!fb_active) return;
    uint64_t cols = fb_width / GLYPH_W;
    uint64_t rows = fb_height / GLYPH_H;
    if (col >= cols || row >= rows) return;
    if (col + w > cols) w = cols - col;
    if (row + h > rows) h = rows - row;

    uint64_t x0 = col * GLYPH_W, x1 = (col + w) * GLYPH_W;
    uint64_t y0 = row * GLYPH_H, y1 = (row + h) * GLYPH_H;
    bg &= 0x00ffffffu;
    for (uint64_t y = y0; y < y1; y++) {
        volatile uint32_t *line =
            (volatile uint32_t *)((volatile uint8_t *)fb_base + y * fb_pitch);
        for (uint64_t x = x0; x < x1; x++)
            line[x] = bg;
    }
}

void fb_goto(uint64_t col, uint64_t row)
{
    cur_x = col * GLYPH_W;
    cur_y = row * GLYPH_H;
}

void fb_cursor(uint64_t *col, uint64_t *row)
{
    if (col) *col = cur_x / GLYPH_W;
    if (row) *row = cur_y / GLYPH_H;
}
