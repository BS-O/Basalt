/*
 * Basalt - TUI C-ABI bridges (C++ side).
 *
 * The TUI engine (kernel/tui/tui.c) is plain C at the ABI boundary. This file
 * gives it the framebuffer primitives, version strings and plugin metadata it
 * needs, all through extern "C" shims. Same pattern as kernel/shell/shell_cxx.cpp.
 */
#include <stdint.h>
#include "console/console.h"
#include "version.h"
#include "plugins/plugins.h"
#include "mm/pmm.h"
#include "lib/kprintf.h"

extern "C" {
void fb_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);
void fb_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg);
void fb_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16, uint32_t fg, uint32_t bg);
uint64_t fb_columns(void);
uint64_t fb_rows(void);
void fb_goto(uint64_t col, uint64_t row);
int fb_ok(void);
}

extern "C" {

/* ---- framebuffer primitives ---- */
void hw_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg)
{
    fb_cell(col, row, c, fg, bg);
}

void hw_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg)
{
    fb_fill(col, row, w, h, bg);
}

void hw_glyph16(uint64_t col, uint64_t row, const uint16_t *rows16,
                uint32_t fg, uint32_t bg)
{
    fb_glyph16(col, row, rows16, fg, bg);
}

uint64_t hw_cols(void) { return fb_columns(); }
uint64_t hw_rows(void) { return fb_rows(); }
int hw_fb_ok(void) { return fb_ok(); }
void hw_goto(uint64_t col, uint64_t row) { fb_goto(col, row); }
void hw_clear(void) { basalt::console::fb_clear(); }
void hw_putc_raw(char c) { basalt::console::putc(c); }

/* ---- version strings ---- */
const char *tui_version_string(void) { return BASALT_VERSION; }
const char *tui_milestone_string(void) { return BASALT_MILESTONE; }

/* ---- plugin metadata (name/version come via shell_cxx.cpp's sh_* shims) ---- */
const char *tui_plugin_version(uint64_t i) { return plugin_version(i); }
int tui_plugin_state(uint64_t i) { return plugin_state(i); }

/* ---- memory counters (the shell already exposes these as sh_pmm_*) ---- */

} // extern "C"
