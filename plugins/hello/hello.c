/*
 * Basalt example plugin - "hello" (BSPL v2).
 *
 * Everything here is position independent: the blob is linked at address 0 and
 * Limine may load it anywhere. Only RIP-relative accesses and calls through
 * struct bspl_api are used, so the kernel can call bspl_entry() at
 * module_base + 32 without applying relocations.
 *
 * Build: `make iso` wraps this object into build/plugin-hello.bpl.
 */
#include "plugins/bplugin.h"

__attribute__((section(".text.bspl_entry"), used))
int bspl_entry(const struct bspl_api *api)
{
    if (api == 0) return -1;

    api->kprintf("hello    : plugin running, kernel %s %s\n",
                 api->kernel_name, api->kernel_version);
    api->kprintf("hello    : bspl api v%u (%u-byte table), %u KiB usable\n",
                 (unsigned)api->api_version, (unsigned)api->size,
                 (unsigned)api->usable_kib());

    void *frame = api->alloc_frame();
    if (frame == 0) {
        api->kprintf("hello    : alloc_frame() returned null, PMM exhausted\n");
        return -2;
    }

    /* Prove the frame is mapped through the HHDM and writable. */
    volatile unsigned char *p = (volatile unsigned char *)frame;
    p[0] = 0x5a;
    p[4095] = 0xa5;
    int ok = (p[0] == 0x5a && p[4095] == 0xa5);
    api->kprintf("hello    : frame at 0x%lx, rw check %s\n",
                 (unsigned long long)(uintptr_t)frame, ok ? "ok" : "FAILED");
    api->free_frame(frame);

    if (!ok) return -3;
    api->kprintf("hello    : init done, %u frames in use\n",
                 (unsigned)api->total_frames());
    return 0;
}
