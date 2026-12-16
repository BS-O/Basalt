/*
 * Basalt - locate the kernel ELF file handed over as a Limine module (M5.3).
 *
 * The installer has to write the kernel *as an ELF file*. Its own running
 * image is not one: __kernel_start begins at the boot stub (0xfa = cli), so a
 * disk built from it reads back fine but Limine cannot load it.
 *
 * Rather than embedding a second copy of the kernel at build time - which is
 * circular, since the blob would be linked into the kernel that contains it -
 * limine.conf passes the same ELF over as a module and the installer copies
 * those bytes.
 *
 * The module request itself already exists in boot/limine/requests.c; defining
 * a second one here duplicated the symbol and corrupted the request chain, so
 * the live ISO stopped booting entirely. This file only reads it.
 */
#include "installer.h"
#include "limine.h"
#include <stdint.h>

/* Defined in boot/limine/requests.c. */
extern volatile struct limine_module_request module_request;

/* For diagnostics while bringing the installer up. */
void kprintf(const char *fmt, ...);

static const uint8_t *cached;
static uint32_t cached_len;

/* True when `p` starts with the ELF magic. */
static int looks_like_elf(const void *p)
{
    const uint8_t *b = (const uint8_t *)p;
    return b[0] == 0x7F && b[1] == 'E' && b[2] == 'L' && b[3] == 'F';
}

/* Path of the image we are running from, as listed in limine.conf. Used to
 * avoid installing the installer over the target disk. */
#define SELF_PATH "/boot/basalt-install.elf"

static int same_path(const char *a, const char *b)
{
    while (*a && *b && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void scan(void)
{
    if (cached != 0 || module_request.response == 0)
        return;

    struct limine_module_response *r = module_request.response;
    kprintf("installer: %u module(s) offered\n", (unsigned)r->module_count);

    for (uint64_t i = 0; i < r->module_count; i++) {
        struct limine_file *f = r->modules[i];
        if (f == 0 || f->address == 0 || f->size == 0) {
            kprintf("installer: module %u empty\n", (unsigned)i);
            continue;
        }
        kprintf("installer: module %u path=%s size=%u elf=%d\n",
                (unsigned)i, f->path ? f->path : "(none)",
                (unsigned)f->size, looks_like_elf(f->address));
    }

    for (uint64_t i = 0; i < r->module_count; i++) {
        struct limine_file *f = r->modules[i];
        if (f == 0 || f->address == 0 || f->size == 0)
            continue;
        /* Pick the module that really starts with the ELF magic; plugins
         * (.bpl) do not.
         *
         * A module carrying the same path as the running image is the
         * installer itself, and installing that would produce a disk that
         * boots straight back into the wizard. Skip it and take the other ELF,
         * which limine.conf supplies alongside. */
        if (!looks_like_elf(f->address))
            continue;
        if (f->path != 0 && same_path(f->path, SELF_PATH))
            continue;
        cached = (const uint8_t *)f->address;
        cached_len = (uint32_t)f->size;
        kprintf("installer: using module %u as the kernel to install\n",
                (unsigned)i);
        return;
    }

    /* Fall back to any ELF module if none was distinguishable. */
    for (uint64_t i = 0; i < r->module_count; i++) {
        struct limine_file *f = r->modules[i];
        if (f != 0 && f->address != 0 && f->size != 0 &&
            looks_like_elf(f->address)) {
            cached = (const uint8_t *)f->address;
            cached_len = (uint32_t)f->size;
            kprintf("installer: falling back to module %u\n", (unsigned)i);
            return;
        }
    }

    kprintf("installer: no ELF module found\n");
}

const uint8_t *kernel_elf_from_medium(void)
{
    scan();
    return cached;
}

uint32_t kernel_elf_size(void)
{
    scan();
    return cached_len;
}
