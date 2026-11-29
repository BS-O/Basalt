/*
 * Basalt Plugin ABI - BSPL v2 (public header).
 *
 * This is the only header a plugin author needs. It describes:
 *   1. struct bspl_header  - the 32-byte header at offset 0 of every .bpl blob
 *   2. struct bspl_api     - the kernel service table handed to plugin init
 *   3. bspl_init_fn        - the signature of a plugin entry point
 *
 * The ABI is C, little-endian, x86-64 System V calling convention. A plugin is
 * a position-independent flat binary: every name/init field in the header is a
 * *module-relative offset* (never an absolute address), and the plugin code
 * must be built without absolute relocations so the kernel can call it at
 * whatever address Limine loaded the module at.
 *
 * See docs/PLUGIN-GUIDE.md for the full walkthrough.
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 'B','S','P','L' read as a little-endian uint32. */
#define BSPL_MAGIC 0x4253504Cu

/* Current ABI. v1 blobs (header-only, init must be 0) are still accepted. */
#define BSPL_API_VERSION 2u

/* Size of struct bspl_header in bytes; blobs smaller than this are rejected. */
#define BSPL_HEADER_SIZE 32u

/* Registry limits. */
#define BSPL_MAX_PLUGINS 16
#define BSPL_MAX_NAME    48
#define BSPL_MAX_VERSION 32

/*
 * Header layout (32 bytes, little-endian):
 *
 *   off  size  field
 *   0    4     magic    = BSPL_MAGIC
 *   4    4     api      = 2 for this revision
 *   8    8     init     module-relative offset of bspl_init_fn (0 = no init)
 *   16   8     name     module-relative offset of the NUL-terminated name
 *   24   8     version  module-relative offset of the NUL-terminated version
 */
struct bspl_header {
    uint32_t magic;
    uint32_t api;
    uint64_t init;
    uint64_t name;
    uint64_t version;
};

/*
 * Kernel service table passed to every plugin init.
 *
 * Contract notes:
 *  - The table is read-only for plugins and lives in kernel memory for the
 *    whole uptime; a plugin may cache it (passing it around, not in writable
 *    globals - a flat blob has no loader to relocate .data).
 *  - Check `api_version` and `size` before using fields near the end: a newer
 *    kernel appends fields and bumps `size`, it never reorders them.
 *  - Allocations are single 4 KiB physical frames, returned already mapped at
 *    their higher-half direct-map (HHDM) address. Contiguous multi-frame
 *    allocation arrives with the VMM; do not assume two allocs are adjacent.
 *  - init() runs on the kernel stack, in ring 0, with the kernel's own heap
 *    and memory map: a buggy plugin can corrupt the kernel or triple-fault
 *    the machine (M1 has no IDT). Treat this ABI as trusted code.
 */
struct bspl_api {
    uint32_t api_version;   /* == BSPL_API_VERSION */
    uint32_t size;          /* sizeof(struct bspl_api), for forward compat */

    const char *kernel_name;     /* "BasaltCore" */
    const char *kernel_version;  /* e.g. "0.1.0" */

    /* console output (boot log style: '\n' expands to CRLF on COM1) */
    void (*kprintf)(const char *fmt, ...);
    void (*putc)(char c);
    void (*fb_clear)(void);

    /* physical memory, one 4 KiB frame at a time; 0 on exhaustion */
    void *(*alloc_frame)(void);
    void (*free_frame)(void *frame);

    /* memory statistics */
    uint64_t (*usable_kib)(void);
    uint64_t (*total_frames)(void);

    /* terminal state: parks the CPU forever */
    void (*halt)(void);
};

typedef int (*bspl_init_fn)(const struct bspl_api *api);

#ifdef __cplusplus
}
#endif
