/*
 * Basalt - installer C-ABI bridges (C++ side).
 * Gives the C installer its drawing primitives and the kernel image range.
 */
#include <stdint.h>
#include "console/console.h"
#include "version.h"

/* Provided by linker/x86_64.ld. */
extern "C" {
extern uint8_t __kernel_start[];
extern uint8_t __kernel_end[];

void fb_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);
void fb_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg);
uint64_t fb_columns(void);
uint64_t fb_rows(void);
int fb_ok(void);
}

extern "C" {

void ins_clear(uint32_t fg, uint32_t bg)
{
    fb_fill(0, 0, fb_columns(), fb_rows(), bg);
    (void)fg;
}

void ins_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg)
{
    fb_cell(col, row, c, fg, bg);
}

void ins_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg)
{
    fb_fill(col, row, w, h, bg);
}

void ins_text(uint64_t col, uint64_t row, const char *s, uint32_t fg, uint32_t bg)
{
    uint64_t c = col;
    while (*s) {
        fb_cell(c, row, *s, fg, bg);
        c++;
        s++;
    }
}

uint64_t ins_cols(void) { return fb_columns(); }
uint64_t ins_rows(void) { return fb_rows(); }
int ins_fb_ok(void) { return fb_ok(); }
const char *ins_version(void) { return BASALT_VERSION; }

/* The payload is the kernel image itself, from __kernel_start to __kernel_end
 * as laid out by the linker script. */
const uint8_t *ins_payload_begin(void) { return __kernel_start; }
uint32_t ins_payload_size(void) { return (uint32_t)(__kernel_end - __kernel_start); }

} // extern "C"
