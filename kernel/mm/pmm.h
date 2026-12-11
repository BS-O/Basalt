/* Basalt - physical memory manager interface (M2: dynamic bitmap). */
#pragma once
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t basalt_paddr;

/* Initialize from the Limine memmap response. Returns free KiB after the
 * kernel image, modules, bitmap and frame 0 are reserved; 0 on failure. */
uint64_t pmm_init(void);

/* Allocate one 4KiB physical frame; returns 0 when out of memory. */
basalt_paddr pmm_alloc_frame(void);

/* Free one 4KiB physical frame previously returned by pmm_alloc_frame. */
void pmm_free_frame(basalt_paddr frame);

/* Allocator stats for the boot log / shell. */
uint64_t pmm_total_frames(void);   /* frames covered by the bitmap */
uint64_t pmm_used_frames(void);    /* in use, including reserved ranges */
uint64_t pmm_hhdm_offset(void);

/* Where the bitmap itself lives (physical address / size in bytes). */
uint64_t pmm_bitmap_paddr(void);
uint64_t pmm_bitmap_bytes(void);

#ifdef __cplusplus
}
#endif
