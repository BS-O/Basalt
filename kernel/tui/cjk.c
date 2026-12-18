/*
 * Basalt - CJK text rendering (M5.3).
 *
 * Decodes UTF-8 and draws glyphs onto the framebuffer:
 *   - ASCII             -> one 8x16 cell via hw_cell
 *   - CJK (>= U+0080)   -> one 16x16 bitmap spanning two adjacent cells
 *
 * Glyph lookup is a binary search over cjk_unicode, which the generator emits
 * in GB2312 order. Within GB2312 levels 1 and 2 that order is also ascending
 * Unicode, so a binary search is valid; a linear fallback guards against any
 * future range change.
 */
#include "cjk.h"
#include "cjk16.h"
#include <stdint.h>

/* Framebuffer HAL (implemented in tui_cxx.cpp / installer_cxx.cpp). */
void hw_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);
void hw_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16,
                uint32_t fg, uint32_t bg);

#define CJK_MULTIBYTE_MIN 0x80

/* ---- glyph lookup ----------------------------------------------------- */
/* Glyph lookup with aliases.
 *
 * GB2312 has no code point for a few Unicode punctuation marks that modern
 * text uses freely, so they would render as '?'. The *glyphs* do exist in the
 * font under their full-width GB2312 equivalents, so map the codepoints before
 * searching. Verified present in the generated table:
 *   U+2015 HORIZONTAL BAR   (the GB2312 full-width dash)
 *   U+FF0E FULLWIDTH FULL STOP (closest stand-in for a middle dot)
 */
static uint32_t alias(uint32_t cp)
{
    switch (cp) {
    case 0x2014: return 0x2015;   /* em dash     -> full-width dash */
    case 0x2013: return 0x2015;   /* en dash     -> full-width dash */
    case 0x00B7: return 0xFF0E;   /* middle dot  -> full-width dot   */
    case 0x2022: return 0xFF0E;   /* bullet      -> full-width dot   */
    default:     return cp;
    }
}

/*
 * Glyph lookup.
 *
 * cjk_unicode[] is emitted in GB2312 byte order, which is *not* ascending
 * Unicode - this header has thousands of out-of-order pairs. An earlier version
 * binary-searched it anyway and fell back to a linear scan on every miss, so
 * roughly 98% of lookups walked the whole table. Inside the TUI loop, with
 * interrupts off, that was both slow and unnecessary.
 *
 * cjk_sorted[] is a build-time permutation of glyph indices ordered by
 * codepoint, so a plain binary search over it is correct and there is no
 * fallback path left to hide a miss.
 */
static const uint16_t *lookup(uint32_t cp)
{
    if (cp < CJK_MULTIBYTE_MIN || cp > 0xFFFF)
        return 0;

    cp = (uint16_t)alias(cp);

    int lo = 0, hi = CJK_GLYPH_COUNT - 1;
    while (lo <= hi) {
        int mid = lo + (hi - lo) / 2;
        uint16_t u = cjk_unicode[cjk_sorted[mid]];
        if (u == (uint16_t)cp)
            return cjk_bitmaps[cjk_sorted[mid]];
        if (u < (uint16_t)cp)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return 0;
}

int cjk_has_glyph(uint32_t cp) { return lookup(cp) != 0; }
uint32_t cjk_glyph_count(void) { return CJK_GLYPH_COUNT; }

/* Exposed for the TUI shadow buffer, which defers the actual blit to its
 * flush stage and therefore needs the raw 16x16 rows. */
const uint16_t *cjk_lookup_bmp(uint32_t cp) { return lookup(cp); }
uint32_t cjk_alias(uint32_t cp) { return alias(cp); }

/* ---- UTF-8 decoding --------------------------------------------------- */
static uint32_t utf8_next(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    if (*s == 0)
        return 0;

    uint32_t cp;
    int extra;

    if (s[0] < 0x80) { cp = s[0]; extra = 0; }
    else if ((s[0] & 0xE0) == 0xC0) { cp = s[0] & 0x1F; extra = 1; }
    else if ((s[0] & 0xF0) == 0xE0) { cp = s[0] & 0x0F; extra = 2; }
    else if ((s[0] & 0xF8) == 0xF0) { cp = s[0] & 0x07; extra = 3; }
    else { *p = (const char *)s + 1; return 0xFFFD; }

    for (int i = 1; i <= extra; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p = (const char *)s + i;
            return 0xFFFD;   /* truncated sequence */
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p = (const char *)s + extra + 1;
    return cp;
}

/* ---- public API ------------------------------------------------------- */
uint64_t cjk_width(const char *s)
{
    uint64_t w = 0;
    while (s && *s) {
        uint32_t cp = utf8_next(&s);
        if (cp == 0)
            break;
        w += (cp < CJK_MULTIBYTE_MIN) ? 1 : 2;
    }
    return w;
}

uint64_t cjk_text(uint64_t col, uint64_t row, const char *s,
                  uint32_t fg, uint32_t bg, uint64_t max_col)
{
    while (s && *s && col < max_col) {
        uint32_t cp = utf8_next(&s);
        if (cp == 0)
            break;

        if (cp < CJK_MULTIBYTE_MIN) {
            hw_cell(col, row, (char)cp, fg, bg);
            col += 1;
            continue;
        }

        if (col + 2 > max_col)
            break;

        const uint16_t *bmp = lookup(cp);
        if (bmp) {
            hw_glyph16(col, row, bmp, fg, bg);
        } else {
            /* Unmapped codepoint: draw a visible box rather than a blank, so
             * missing coverage shows up during testing. */
            hw_cell(col, row, '[', fg, bg);
            hw_cell(col + 1, row, ']', fg, bg);
        }
        col += 2;
    }
    return col;
}
