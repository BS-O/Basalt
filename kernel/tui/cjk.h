/* Basalt - CJK text rendering on the framebuffer (M5.3).
 *
 * The bitmap console is ASCII-only (8x16 Terminus). Hanzi are 16x16, so they
 * occupy two adjacent ASCII cells. This layer owns the UTF-8 decoding and the
 * cell bookkeeping; callers just pass UTF-8 strings.
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Draw a UTF-8 string starting at cell (col,row). Returns the column just past
 * the last glyph drawn (so callers can chain). Stops at `max_col`. */
uint64_t cjk_text(uint64_t col, uint64_t row, const char *utf8,
                  uint32_t fg, uint32_t bg, uint64_t max_col);

/* Width in cells that `utf8` would occupy. */
uint64_t cjk_width(const char *utf8);

/* Non-zero when the glyph for this codepoint exists in the bundled font. */
int cjk_has_glyph(uint32_t codepoint);

/* Glyph count, for diagnostics. */
uint32_t cjk_glyph_count(void);

/* Raw 16x16 rows for a codepoint, or NULL when the font has no glyph. The TUI
 * shadow buffer needs these so it can defer the blit to its flush stage. */
const uint16_t *cjk_lookup_bmp(uint32_t cp);

/* Map a Unicode codepoint to the one the font actually stores (GB2312 has no
 * em dash or middle dot, for example). Returns the input unchanged when no
 * alias applies. */
uint32_t cjk_alias(uint32_t cp);

#ifdef __cplusplus
}
#endif
