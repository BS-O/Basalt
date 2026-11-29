/*
 * Basalt - page-table access for the plugin loader (L1 HAL, x86-64).
 *
 * Plugins arrive as Limine modules, i.e. blobs in the higher-half direct map
 * (HHDM). Whether that memory is executable depends on the bootloader's
 * mapping (Limine maps the HHDM non-executable on some builds), so the loader
 * asks for execution explicitly instead of assuming it.
 */
#include "execmap.h"
#include "mm/pmm.h"

#define PTE_PRESENT 0x001ull
#define PTE_RW      0x002ull
#define PTE_PS      0x080ull
#define PTE_NX      (1ull << 63)
#define PTE_ADDR    0x000ffffffffff000ull

static inline uint64_t read_cr3(void)
{
    uint64_t v;
    __asm__ volatile("mov %%cr3, %0" : "=r"(v));
    return v;
}

static inline void reload_cr3(uint64_t v)
{
    __asm__ volatile("mov %0, %%cr3" ::"r"(v) : "memory");
}

int exec_map_range(void *base, uint64_t size)
{
    if (base == 0 || size == 0) return 0;

    const uint64_t hhdm = pmm_hhdm_offset();
    const uint64_t start = (uint64_t)(uintptr_t)base & ~0xfffull;
    const uint64_t end = ((uint64_t)(uintptr_t)base + size + 0xfffull) & ~0xfffull;

    uint64_t *pml4 = (uint64_t *)(uintptr_t)(hhdm + (read_cr3() & PTE_ADDR));
    int ok = 1;

    for (uint64_t va = start; va < end; va += 0x1000) {
        const uint64_t i4 = (va >> 39) & 0x1ff;
        const uint64_t i3 = (va >> 30) & 0x1ff;
        const uint64_t i2 = (va >> 21) & 0x1ff;
        const uint64_t i1 = (va >> 12) & 0x1ff;

        const uint64_t e4 = pml4[i4];
        if (!(e4 & PTE_PRESENT)) { ok = 0; break; }
        uint64_t *pdpt = (uint64_t *)(uintptr_t)(hhdm + (e4 & PTE_ADDR));

        const uint64_t e3 = pdpt[i3];
        if (!(e3 & PTE_PRESENT)) { ok = 0; break; }
        if (e3 & PTE_PS) { /* 1 GiB leaf */
            pdpt[i3] = (e3 | PTE_RW) & ~PTE_NX;
            continue;
        }
        uint64_t *pd = (uint64_t *)(uintptr_t)(hhdm + (e3 & PTE_ADDR));

        const uint64_t e2 = pd[i2];
        if (!(e2 & PTE_PRESENT)) { ok = 0; break; }
        if (e2 & PTE_PS) { /* 2 MiB leaf */
            pd[i2] = (e2 | PTE_RW) & ~PTE_NX;
            continue;
        }
        uint64_t *pt = (uint64_t *)(uintptr_t)(hhdm + (e2 & PTE_ADDR));

        const uint64_t e1 = pt[i1];
        if (!(e1 & PTE_PRESENT)) { ok = 0; break; }
        pt[i1] = (e1 | PTE_RW) & ~PTE_NX;
    }

    reload_cr3(read_cr3()); /* drop stale NX translations */
    return ok;
}
