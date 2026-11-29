/* Basalt - make a kernel-virtual range executable/writable (plugin loader). */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Clear the NX bit (and force write) on every page covering [base, base+size).
 * Accepts 4 KiB pages as well as 2 MiB / 1 GiB leaves - the wider the leaf,
 * the wider the range that becomes executable, which is acceptable: the whole
 * higher-half direct map is kernel memory anyway.
 *
 * Walks the page tables currently installed in CR3, through the HHDM. Returns
 * 1 when the whole range was updated, 0 if the range is not fully mapped (in
 * which case nothing is guaranteed). M1 has no VMM of its own: the tables are
 * the ones Limine built.
 */
int exec_map_range(void *base, uint64_t size);

#ifdef __cplusplus
}
#endif
