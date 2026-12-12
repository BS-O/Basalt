/* Basalt - plugin registry and BSPL loader (v2). */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "bplugin.h"
#include "../version.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Identity handed to plugins through struct bspl_api. */
#define BASALT_KERNEL_NAME "BasaltCore"
#define BASALT_KERNEL_VERSION BASALT_VERSION

/* Per-plugin lifecycle state (see plugin_state()). */
#define BSPL_STATE_REGISTERED  0
#define BSPL_STATE_INIT_OK     1
#define BSPL_STATE_INIT_FAILED (-1)

/*
 * Scan the Limine module list and register every valid BSPL blob. Invalid
 * modules are skipped and the reason is printed to the console. Returns the
 * number of plugins registered (capped at BSPL_MAX_PLUGINS).
 */
uint64_t plugins_init(void);

uint64_t plugins_count(void);

/* Number of modules rejected during plugins_init(). */
uint64_t plugins_skipped(void);

const char *plugin_name(uint64_t i);    /* "none" when out of range */
const char *plugin_version(uint64_t i); /* "" when out of range */
uint32_t plugin_api(uint64_t i);        /* 0 when out of range */
int plugin_state(uint64_t i);           /* BSPL_STATE_* */

/*
 * Build the kernel service table and call init() of every registered plugin.
 * Each call is preceded by making the module mapping executable. Returns the
 * number of plugins that ended up in BSPL_STATE_INIT_OK (plugins without an
 * init count as ok: nothing to fail).
 */
uint64_t plugins_boot(void);

/* ---- C-ABI bridges implemented in bridge_cxx.cpp (console/halt are C++) ---- */
void plugins_cxx_putc(char c);
void plugins_cxx_fb_clear(void);
void plugins_cxx_halt(void);

#ifdef __cplusplus
}
#endif
