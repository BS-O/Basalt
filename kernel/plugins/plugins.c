/*
 * Basalt - plugin registry and BSPL loader (v2).
 *
 * A plugin is a flat, position-independent blob loaded by Limine as a module.
 * The first 32 bytes are struct bspl_header (see bplugin.h):
 *
 *   off 0   magic    'BSPL'
 *   off 4   api      must be 1 or 2
 *   off 8   init     module-relative offset of the entry point (0 = none)
 *   off 16  name     module-relative offset of the NUL-terminated name
 *   off 24  version  module-relative offset of the NUL-terminated version
 *
 * Every offset is relative to the start of the module, never an absolute
 * address, so the loader works no matter where Limine placed the blob.
 *
 * v1 blobs are header-only (init must be 0) and stay accepted for
 * compatibility with existing .bpl files; v2 blobs may carry real code. Before
 * calling init() the loader asks the x86 HAL to make the whole module mapping
 * executable and writable (Limine maps the HHDM NX on some builds), then hands
 * the plugin the kernel service table.
 */
#include "plugins.h"
#include "bplugin.h"
#include "limine.h"
#include "lib/kprintf.h"
#include "mm/pmm.h"
#include "string.h"
#include "cpu/execmap.h"

extern volatile struct limine_module_request module_request;

struct plugin {
    const char *name;
    const char *version;
    uint8_t *base;
    uint64_t size;
    uint64_t init;
    uint32_t api;
    int state;
};

static struct plugin reg[BSPL_MAX_PLUGINS];
static uint64_t reg_count;
static uint64_t reg_skipped;

/* ---- helpers ---------------------------------------------------------- */

static int names_equal(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

/*
 * Validate that a module-relative offset points at a NUL-terminated string of
 * at least one and at most `cap` characters that lies fully inside the module.
 */
static const char *module_string(uint8_t *base, uint64_t size, uint64_t off, uint64_t cap)
{
    if (off == 0 || off >= size) return 0;
    const uint8_t *p = base + off;
    for (uint64_t n = 0; n < cap; n++) {
        if (off + n >= size) return 0;      /* ran off the module */
        if (p[n] == 0) return (const char *)p;
    }
    return 0;                                /* not NUL-terminated within cap */
}

static int already_registered(const char *name)
{
    for (uint64_t i = 0; i < reg_count; i++)
        if (names_equal(reg[i].name, name)) return 1;
    return 0;
}

static void skip(const char *path, const char *why)
{
    reg_skipped++;
    kprintf("plugins  : skip %s (%s)\n", path ? path : "<module>", why);
}

/* ---- discovery -------------------------------------------------------- */

uint64_t plugins_init(void)
{
    reg_count = 0;
    reg_skipped = 0;
    if (module_request.response == 0) return 0;

    struct limine_module_response *mods = module_request.response;
    for (uint64_t i = 0; i < mods->module_count; i++) {
        struct limine_file *f = mods->modules[i];
        const char *path = f->path;

        if (f->size < BSPL_HEADER_SIZE) { skip(path, "too small for a BSPL header"); continue; }

        uint8_t *base = (uint8_t *)(uintptr_t)f->address;
        struct bspl_header *h = (struct bspl_header *)base;

        if (h->magic != BSPL_MAGIC) { skip(path, "bad magic"); continue; }

        /* api 1 = header-only legacy, api 2 = callable code, newer = unknown */
        if (h->api != 1 && h->api != 2) { skip(path, "unsupported api"); continue; }
        if (h->api == 1 && h->init != 0) { skip(path, "api 1 blob with init"); continue; }

        const char *name = module_string(base, f->size, h->name, BSPL_MAX_NAME);
        if (!name) { skip(path, "name offset out of range"); continue; }
        const char *version = module_string(base, f->size, h->version, BSPL_MAX_VERSION);
        if (!version) { skip(path, "version offset out of range"); continue; }

        if (already_registered(name)) { skip(path, "duplicate plugin name"); continue; }

        if (reg_count >= BSPL_MAX_PLUGINS) { skip(path, "registry full"); continue; }

        if (h->init != 0 && (h->init >= f->size || h->init < BSPL_HEADER_SIZE)) {
            skip(path, "init offset out of range");
            continue;
        }

        struct plugin *p = &reg[reg_count++];
        p->name = name;
        p->version = version;
        p->base = base;
        p->size = f->size;
        p->init = h->init;
        p->api = h->api;
        p->state = BSPL_STATE_REGISTERED;
    }
    return reg_count;
}

uint64_t plugins_count(void) { return reg_count; }
uint64_t plugins_skipped(void) { return reg_skipped; }

const char *plugin_name(uint64_t i)
{
    if (i >= reg_count) return "none";
    return reg[i].name;
}

const char *plugin_version(uint64_t i)
{
    if (i >= reg_count) return "";
    return reg[i].version;
}

uint32_t plugin_api(uint64_t i)
{
    if (i >= reg_count) return 0;
    return reg[i].api;
}

int plugin_state(uint64_t i)
{
    if (i >= reg_count) return BSPL_STATE_REGISTERED;
    return reg[i].state;
}

/* ---- service table ---------------------------------------------------- */

static void *api_alloc_frame(void)
{
    uint64_t pa = pmm_alloc_frame();
    if (pa == 0) return 0;
    return (void *)(uintptr_t)(pmm_hhdm_offset() + pa);
}

static void api_free_frame(void *frame)
{
    if (frame == 0) return;
    pmm_free_frame((uint64_t)(uintptr_t)frame - pmm_hhdm_offset());
}

static uint64_t api_usable_kib(void)
{
    return (pmm_total_frames() - pmm_used_frames()) * 4;
}

static const struct bspl_api g_api = {
    .api_version = BSPL_API_VERSION,
    .size = sizeof(struct bspl_api),
    .kernel_name = BASALT_KERNEL_NAME,
    .kernel_version = BASALT_KERNEL_VERSION,
    .kprintf = kprintf,
    .putc = plugins_cxx_putc,
    .fb_clear = plugins_cxx_fb_clear,
    .alloc_frame = api_alloc_frame,
    .free_frame = api_free_frame,
    .usable_kib = api_usable_kib,
    .total_frames = pmm_total_frames,
    .halt = plugins_cxx_halt,
};

/* ---- boot ------------------------------------------------------------- */

uint64_t plugins_boot(void)
{
    uint64_t ok = 0;
    for (uint64_t i = 0; i < reg_count; i++) {
        struct plugin *p = &reg[i];

        if (p->init == 0) {
            /* Legacy/header-only plugin: nothing to run, so nothing to fail. */
            p->state = BSPL_STATE_INIT_OK;
            ok++;
            continue;
        }

        /* Limine's HHDM may be mapped NX; make the module callable first. */
        if (!exec_map_range(p->base, p->size)) {
            kprintf("plugins  : %s - module not fully mapped, init skipped\n", p->name);
            p->state = BSPL_STATE_INIT_FAILED;
            continue;
        }

        kprintf("plugins  : init %s %s (api %u)\n",
                p->name, p->version, (unsigned)p->api);
        int r = ((bspl_init_fn)(uintptr_t)(p->base + p->init))(&g_api);
        if (r == 0) {
            p->state = BSPL_STATE_INIT_OK;
            ok++;
        } else {
            kprintf("plugins  : %s - init returned %d\n", p->name, r);
            p->state = BSPL_STATE_INIT_FAILED;
        }
    }
    return ok;
}
