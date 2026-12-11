/*
 * Basalt - physical memory manager (M2): dynamic bitmap allocator.
 *
 * M1 used a 256 MiB static bitmap and never reserved the kernel image or the
 * Limine modules, so "free" memory could include the kernel itself. M2 fixes
 * both:
 *   - the bitmap is sized from the memory map and placed in a usable region,
 *     avoiding the kernel image and every loaded module;
 *   - after usable ranges are freed, frame 0, the kernel image, all modules
 *     and the bitmap itself are marked in use.
 *
 * Allocation is still a linear first-fit scan: simple, predictable, and fast
 * enough at this scale. The VMM (M3+) can replace it without changing the API.
 */
#include "pmm.h"
#include <limine.h>
#include "string.h"

extern volatile struct limine_memmap_request memmap_request;
extern volatile struct limine_hhdm_request hhdm_request;
extern volatile struct limine_module_request module_request;
extern volatile struct limine_executable_address_request executable_address_request;

/* Defined by linker/x86_64.ld. */
extern char __kernel_start[];
extern char __kernel_end[];

#define FRAME_SIZE    4096u
#define MAX_RESERVED  40u     /* kernel + up to 32 modules + slack */

static uint8_t *bitmap;        /* HHDM pointer to the bitmap */
static uint64_t bitmap_bytes;
static uint64_t bitmap_paddr;
static uint64_t frame_count;   /* frames covered = max_paddr / 4KiB */
static uint64_t used_count;
static uint64_t hhdm;
static int inited;

static struct { uint64_t start, end; } reserved[MAX_RESERVED];
static uint64_t reserved_count;

static uint64_t align_up(uint64_t v, uint64_t a) { return (v + a - 1) & ~(a - 1); }
static uint64_t align_down(uint64_t v, uint64_t a) { return v & ~(a - 1); }

static void set_used(uint64_t i, int used)
{
    if (i >= frame_count) return;
    uint64_t byte = i >> 3;
    uint8_t mask = (uint8_t)(1u << (i & 7));
    int cur = (bitmap[byte] & mask) != 0;
    if (used && !cur) { bitmap[byte] |= mask; used_count++; }
    else if (!used && cur) { bitmap[byte] &= (uint8_t)~mask; used_count--; }
}

/* Mark every frame touched by [base, base+len) as used. */
static void reserve_range(uint64_t base, uint64_t len)
{
    if (len == 0) return;
    uint64_t first = align_down(base, FRAME_SIZE) / FRAME_SIZE;
    uint64_t last = align_up(base + len, FRAME_SIZE) / FRAME_SIZE;
    if (last > frame_count) last = frame_count;
    for (uint64_t i = first; i < last; i++) set_used(i, 1);
}

static void add_reserved(uint64_t base, uint64_t len)
{
    if (len == 0 || reserved_count >= MAX_RESERVED) return;
    reserved[reserved_count].start = align_down(base, FRAME_SIZE);
    reserved[reserved_count].end = align_up(base + len, FRAME_SIZE);
    reserved_count++;
}

static uint64_t place_bitmap(struct limine_memmap_response *mm, uint64_t bytes)
{
    for (uint64_t i = 0; i < mm->entry_count; i++) {
        struct limine_memmap_entry *e = mm->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE || e->length < bytes) continue;

        uint64_t start = align_up(e->base, FRAME_SIZE);
        uint64_t end = align_down(e->base + e->length, FRAME_SIZE);
        if (end <= start || end - start < bytes) continue;

        /* Push the candidate past any reserved range it collides with. */
        for (int guard = 0; guard < (int)MAX_RESERVED + 1; guard++) {
            int moved = 0;
            for (uint64_t r = 0; r < reserved_count; r++) {
                if (start < reserved[r].end && start + bytes > reserved[r].start) {
                    start = align_up(reserved[r].end, FRAME_SIZE);
                    moved = 1;
                }
            }
            if (!moved) break;
        }

        if (start + bytes <= end) return start;
    }
    return 0;
}

uint64_t pmm_init(void)
{
    if (inited) return (frame_count - used_count) * (FRAME_SIZE / 1024);
    if (memmap_request.response == 0 || hhdm_request.response == 0) return 0;

    hhdm = hhdm_request.response->offset;
    struct limine_memmap_response *mm = memmap_request.response;

    uint64_t max_paddr = 0;
    for (uint64_t i = 0; i < mm->entry_count; i++) {
        struct limine_memmap_entry *e = mm->entries[i];
        if (e->type == LIMINE_MEMMAP_USABLE && e->base + e->length > max_paddr)
            max_paddr = e->base + e->length;
    }
    if (max_paddr == 0) return 0;

    frame_count = align_up(max_paddr, FRAME_SIZE) / FRAME_SIZE;
    if (frame_count > (1ull << 32)) return 0; /* sanity: >16 TiB is not ours */
    bitmap_bytes = (frame_count + 7) / 8;

    /* Collect what the allocator must never hand out (physical addresses). */
    if (executable_address_request.response != 0) {
        uint64_t phys = executable_address_request.response->physical_base;
        uint64_t ksize = (uint64_t)(__kernel_end - __kernel_start);
        add_reserved(phys, ksize);
    }
    if (module_request.response != 0) {
        struct limine_module_response *mods = module_request.response;
        for (uint64_t i = 0; i < mods->module_count; i++) {
            struct limine_file *f = mods->modules[i];
            uint64_t va = (uint64_t)(uintptr_t)f->address;
            if (va >= hhdm) add_reserved(va - hhdm, f->size);
        }
    }

    bitmap_paddr = place_bitmap(mm, bitmap_bytes);
    if (bitmap_paddr == 0) return 0;
    bitmap = (uint8_t *)(uintptr_t)(hhdm + bitmap_paddr);
    memset(bitmap, 0, bitmap_bytes);

    /* Start with everything used, then free the usable ranges. */
    for (uint64_t i = 0; i < bitmap_bytes; i++) bitmap[i] = 0xff;
    used_count = frame_count;

    for (uint64_t i = 0; i < mm->entry_count; i++) {
        struct limine_memmap_entry *e = mm->entries[i];
        if (e->type != LIMINE_MEMMAP_USABLE) continue;
        uint64_t first = align_up(e->base, FRAME_SIZE) / FRAME_SIZE;
        uint64_t last = align_down(e->base + e->length, FRAME_SIZE) / FRAME_SIZE;
        if (last > frame_count) last = frame_count;
        for (uint64_t f = first; f < last; f++) set_used(f, 0);
    }

    /* Nothing below 4 KiB is ever allocatable (real-mode IVT, null page). */
    reserve_range(0, FRAME_SIZE);
    if (executable_address_request.response != 0) {
        uint64_t phys = executable_address_request.response->physical_base;
        reserve_range(phys, (uint64_t)(__kernel_end - __kernel_start));
    }
    if (module_request.response != 0) {
        struct limine_module_response *mods = module_request.response;
        for (uint64_t i = 0; i < mods->module_count; i++) {
            struct limine_file *f = mods->modules[i];
            uint64_t va = (uint64_t)(uintptr_t)f->address;
            if (va >= hhdm) reserve_range(va - hhdm, f->size);
        }
    }
    reserve_range(bitmap_paddr, bitmap_bytes);

    inited = 1;
    return (frame_count - used_count) * (FRAME_SIZE / 1024);
}

basalt_paddr pmm_alloc_frame(void)
{
    if (!inited) return 0;
    for (uint64_t i = 0; i < frame_count; i++) {
        if (!(bitmap[i >> 3] & (1u << (i & 7)))) {
            set_used(i, 1);
            return i * FRAME_SIZE;
        }
    }
    return 0;
}

void pmm_free_frame(basalt_paddr frame)
{
    if (!inited || frame == 0) return;
    set_used(frame / FRAME_SIZE, 0);
}

uint64_t pmm_total_frames(void) { return frame_count; }
uint64_t pmm_used_frames(void)  { return used_count; }
uint64_t pmm_hhdm_offset(void)  { return hhdm; }
uint64_t pmm_bitmap_paddr(void) { return bitmap_paddr; }
uint64_t pmm_bitmap_bytes(void) { return bitmap_bytes; }
