/*
 * Basalt - shell C-ABI bridges (C++ side).
 * Exposes console/kprintf/pmm/plugins/halt to the pure-C shell as sh_* symbols.
 */
#include "console/console.h"
#include "cpu/halt.h"
#include "lib/kprintf.h"
#include "mm/pmm.h"
#include "plugins/plugins.h"
#include "block/ata.h"
#include "string.h"
#include <stdint.h>

extern "C" {

void sh_putc(char c) { basalt::console::putc(c); }
void sh_write(const char *s) { basalt::console::write(s); }
void sh_clear(void) { basalt::console::fb_clear(); }
uint64_t sh_fb_columns(void) { return basalt::console::columns(); }
void sh_set_fg(uint32_t rgb) { basalt::console::set_fg(rgb); }
void sh_kprintf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); kvprintf(fmt, ap); va_end(ap); }
void sh_halt(void) { basalt::halt(); }
uint64_t sh_pmm_total(void) { return pmm_total_frames(); }
uint64_t sh_pmm_used(void) { return pmm_used_frames(); }
uint64_t sh_plugins_count(void) { return plugins_count(); }
uint64_t sh_plugins_skipped(void) { return plugins_skipped(); }
const char *sh_plugin_name(uint64_t i) { return plugin_name(i); }
const char *sh_plugin_version(uint64_t i) { return plugin_version(i); }
int sh_plugin_state(uint64_t i) { return plugin_state(i); }
uint32_t sh_plugin_api(uint64_t i) { return plugin_api(i); }

/* ---- ATA block device (M5.2) ---- */
int sh_ata_init(void) { return ata_init(); }
int sh_ata_drive(int i, struct ata_drive *out) { return ata_drive(i, out); }
int sh_ata_read(int i, uint32_t lba, uint32_t count, void *buf) { return ata_read(i, lba, count, buf); }
int sh_ata_write(int i, uint32_t lba, uint32_t count, const void *buf) { return ata_write(i, lba, count, buf); }
const char *sh_ata_last_error(void) { return ata_last_error(); }
int sh_ata_identify_all(int i, uint16_t *out256) { return ata_identify_words(i, out256); }
uint8_t sh_ata_status(int i) { return ata_status(i); }
uint8_t sh_ata_error(int i) { return ata_error(i); }

} // extern "C"
