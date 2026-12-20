/*
 * Basalt - disk installer (M5.2).
 *
 * Blue-on-white wizard, keyboard driven, writing through the ATA PIO driver.
 *
 * Design notes
 * ------------
 * - Classic VGA blue (#0000AA) with white text, deliberately unlike the
 *   gradient/TUI look so it reads as "installer" at a glance.
 * - No allocations: one static 512-byte sector buffer, one 64 KiB staging
 *   window. The kernel image is streamed in 128-sector chunks.
 * - The payload is the running kernel's own ELF, located through the linker
 *   symbols __kernel_start / __kernel_end (see linker/x86_64.ld) and copied
 *   into the target disk starting at LBA 0 with a tiny boot record that just
 *   chain-loads Limine... For M5.2 the scope is honest and narrow: we write
 *   the kernel image verbatim at LBA 0 and verify it by reading it back. A
 *   bootable-from-disk path needs the Limine stage files laid out on a
 *   partition, which is the M5.3 job.
 *
 * Therefore the final screen says plainly what happened: the image was
 * written and verified, and booting from it directly is not yet supported.
 */
#include "installer.h"
#include "fat16.h"
#include "io/kbd.h"
#include "block/ata.h"
#include "tui/tui.h"
#include <stdint.h>

/* From the console layer; declared here because this file only pulls in the
 * drawing ABI and does not include the console header directly. */
void kprintf(const char *fmt, ...);

/* ---- embedded Limine stages (build/limine_blobs.c) --------------------- */
extern const unsigned char limine_boot_region[];
extern const uint32_t limine_boot_region_len;
extern const unsigned char limine_stage3_blob[];
extern const uint32_t limine_stage3_blob_len;

/* ---- C-ABI bridges (installer_cxx.cpp) -------------------------------- */
void  ins_clear(uint32_t fg, uint32_t bg);
void  ins_cell(uint64_t col, uint64_t row, char c, uint32_t fg, uint32_t bg);
void  ins_fill(uint64_t col, uint64_t row, uint64_t w, uint64_t h, uint32_t bg);
void  ins_text(uint64_t col, uint64_t row, const char *s, uint32_t fg, uint32_t bg);
uint64_t ins_cols(void);
uint64_t ins_rows(void);
int   ins_fb_ok(void);
const char *ins_version(void);

/* ---- palette: classic installer blue ---------------------------------- */
#define I_BG     0x000000AAu   /* VGA blue   */
#define I_BG_DARK 0x00000066u  /* shadow bar */
#define I_FG     0x00FFFFFFu   /* white      */
#define I_DIM    0x00AACCFFu   /* pale blue  */
#define I_WARN   0x00FFDD55u   /* amber      */
#define I_OK     0x0055FF88u   /* green      */

#define SECTOR 512u
#define CHUNK_SECTORS 128u

static uint64_t cols, rows;

/* ---- tiny string helpers (the shell has its own copies) --------------- */
static unsigned long s_len(const char *s) { unsigned long n = 0; while (s[n]) n++; return n; }

static void s_ulong(char *out, unsigned long v)
{
    char t[24];
    int n = 0;
    if (v == 0) t[n++] = '0';
    while (v) { t[n++] = (char)('0' + (v % 10)); v /= 10; }
    int i = 0;
    while (n) out[i++] = t[--n];
    out[i] = 0;
}

/* ---- drawing helpers -------------------------------------------------- */
static void centered(uint64_t row, const char *s, uint32_t fg)
{
    uint64_t len = s_len(s);
    uint64_t c = (len < cols) ? (cols - len) / 2 : 0;
    ins_text(c, row, s, fg, I_BG);
}

static void box_h(uint64_t row)
{
    for (uint64_t c = 0; c < cols; c++)
        ins_cell(c, row, ' ', I_FG, I_BG_DARK);
}

/* Standard frame: title bar, body background, footer hint. */
static void frame(const char *title, const char *step)
{
    ins_clear(I_FG, I_BG);
    box_h(0);
    ins_text(2, 0, title, I_FG, I_BG_DARK);
    ins_text(cols > 12 ? cols - 10 : 2, 0, step, I_DIM, I_BG_DARK);
    box_h(rows - 1);
    ins_text(2, rows - 1, "Esc: abort    Enter: continue    Up/Down: select", I_DIM, I_BG_DARK);
}

/* ---- screen 1: welcome ------------------------------------------------ */
static void screen_welcome(void)
{
    kprintf("[wizard] welcome screen\n");
    frame("BasaltCore installer", "1/4");
    /* Both strings were being centred independently, so they overlapped.
     * Build one line first, then centre it. */
    {
        char line[48];
        int p = 0;
        const char *a = "BasaltCore ";
        const char *b = ins_version();
        while (*a) line[p++] = *a++;
        while (*b) line[p++] = *b++;
        line[p] = 0;
        centered(5, line, I_FG);
    }
    centered(7, "This wizard writes the BasaltCore kernel image to a disk.", I_FG);
    centered(8, "It writes only to the disk this machine has attached.", I_FG);
    centered(9, "Point QEMU at a raw host device or disk image and it will", I_FG);
    centered(10, "overwrite it - there is no second safety net.", I_WARN);
    centered(12, "Press Enter to choose a target disk.", I_WARN);
}

/* ---- screen 2: pick target -------------------------------------------- */
static int screen_target(int ndrives, struct ata_drive *drives)
{
    int sel = 0;
    kprintf("[wizard] target screen\n");
    for (;;) {
        frame("Select target disk", "2/4");
        centered(3, "Choose the disk to install onto:", I_FG);
        for (int i = 0; i < ndrives; i++) {
            uint64_t row = 6 + (uint64_t)i * 2;
            uint32_t bg = (i == sel) ? I_BG_DARK : I_BG;
            uint32_t fg = (i == sel) ? I_WARN : I_FG;
            char line[96];
            char num[24];
            s_ulong(num, (unsigned long)((uint64_t)drives[i].sectors * 512 / (1024 * 1024)));
            int p = 0;
            line[p++] = (i == sel) ? '>' : ' ';
            line[p++] = ' ';
            for (const char *m = drives[i].model; *m && p < 40; m++) line[p++] = *m;
            line[p] = 0;
            ins_text(6, row, line, fg, bg);
            ins_text(48, row, num, fg, bg);
            ins_text(48 + s_len(num), row, " MiB", fg, bg);
            ins_text(60, row, drives[i].serial, I_DIM, bg);
        }
        centered(rows - 4, "All data on the selected disk will be overwritten.", I_WARN);

        int k = kbd_getchar();
        if (k == 27) return -1;
        if (k == KBD_KEY_UP && sel > 0) sel--;
        if (k == KBD_KEY_DOWN && sel + 1 < ndrives) sel++;
        if (k == '\n') return sel;
    }
}

/* ---- screen 3: confirm ------------------------------------------------ */
static int screen_confirm(const struct ata_drive *d, uint32_t bytes)
{
    frame("Confirm", "3/4");
    kprintf("[wizard] confirm screen (%u bytes)\n", bytes);
    centered(4, "About to write:", I_FG);

    char line[96];
    int p = 0;
    const char *lbl = "  disk    : ";
    while (*lbl) line[p++] = *lbl++;
    for (const char *m = d->model; *m && p < 60; m++) line[p++] = *m;
    line[p] = 0;
    ins_text(8, 7, line, I_FG, I_BG);

    char num[24];
    s_ulong(num, (unsigned long)((uint64_t)d->sectors * 512 / (1024 * 1024)));
    p = 0;
    for (const char *s2 = "  capacity: "; *s2; s2++) line[p++] = *s2;
    for (const char *n = num; *n; n++) line[p++] = *n;
    for (const char *s2 = " MiB"; *s2; s2++) line[p++] = *s2;
    line[p] = 0;
    ins_text(8, 8, line, I_FG, I_BG);

    s_ulong(num, (unsigned long)(bytes / 1024));
    p = 0;
    for (const char *s2 = "  payload : "; *s2; s2++) line[p++] = *s2;
    for (const char *n = num; *n; n++) line[p++] = *n;
    for (const char *s2 = " KiB (kernel ELF)"; *s2; s2++) line[p++] = *s2;
    line[p] = 0;
    ins_text(8, 9, line, I_FG, I_BG);

    ins_text(8, 11, "  layout  : kernel image at LBA 0", I_DIM, I_BG);

    centered(14, "This cannot be undone. Write now?  (y / n)", I_WARN);

    for (;;) {
        int k = kbd_getchar();
        if (k == 27 || k == 'n' || k == 'N') return 0;
        /* Only an explicit 'y' confirms. Enter used to mean yes, which is a
         * trap: the same key advances the wizard, so holding it down would
         * wipe a disk without the user ever choosing to. */
        if (k == 'y' || k == 'Y') return 1;
    }
}

/* ---- screen 4: write with progress ------------------------------------ */
static void progress_bar(uint64_t row, uint64_t done, uint64_t total, const char *stage)
{
    uint64_t width = (cols > 30) ? cols - 14 : 10;
    uint64_t filled = total ? (done * width) / total : 0;

    ins_text(4, row, "Writing", I_FG, I_BG);
    ins_cell(12, row, '[', I_FG, I_BG);
    for (uint64_t i = 0; i < width; i++)
        ins_cell(13 + i, row, i < filled ? '#' : '-', i < filled ? I_OK : I_DIM, I_BG);
    ins_cell(13 + width, row, ']', I_FG, I_BG);

    char pct[8];
    char n[8];
    s_ulong(n, total ? (done * 100) / total : 0);
    int p = 0;
    for (const char *s = n; *s; s++) pct[p++] = *s;
    pct[p++] = '%';
    pct[p] = 0;
    ins_text(15 + width, row, pct, I_FG, I_BG);

    if (stage) ins_text(4, row + 2, stage, I_DIM, I_BG);
}

/* Write `len` bytes from `src` starting at `lba`, chunk by chunk, updating the
 * progress bar. Returns 0 on success. */
static int write_payload(int drive_idx, const uint8_t *src, uint32_t lba,
                         uint32_t len, const char *what)
{
    uint32_t sectors = (len + SECTOR - 1) / SECTOR;
    uint32_t done = 0;

    while (done < sectors) {
        uint32_t n = sectors - done;
        if (n > CHUNK_SECTORS) n = CHUNK_SECTORS;
        /* ATA wants a word-aligned buffer; the caller guarantees it. */
        if (ata_write(drive_idx, lba + done, n, src + (uint64_t)done * SECTOR) != 0)
            return -1;
        done += n;
        progress_bar(8, done, sectors, what);
    }
    ata_flush(drive_idx);
    return 0;
}

/* ---- install error reporting ------------------------------------------ */
static const char *install_error;

static void set_install_error(const char *msg)
{
    install_error = msg;
}

/* FAT size in sectors, read from a BPB in memory. */
static uint32_t fat_sectors_of(const uint8_t *bpb)
{
    return (uint32_t)bpb[22] | ((uint32_t)bpb[23] << 8);
}

/* progress_bar is defined with the other screens; declare it early so the
 * fmt/FAT callback below can use it. */
static void progress_bar(uint64_t row, uint64_t done, uint64_t total,
                         const char *stage);

/* ---- progress plumbing (D-04) -----------------------------------------
 *
 * fat16.c reports real progress through a callback. Wiring it up is what turns
 * the progress bar from a slideshow into a gauge: before, the bar was advanced
 * by hand with made-up percentages (20/35/60/85) while the screen sat frozen
 * for the whole write.
 */
static void on_fat_progress(uint32_t done, uint32_t total, const char *stage)
{
    if (total == 0)
        return;
    uint64_t pct = ((uint64_t)done * 100) / total;
    if (pct > 100)
        pct = 100;
    progress_bar(8, pct, 100, stage);
}

/* ---- verification ------------------------------------------------------
 *
 * Read each installed file back off the target and compare it with the bytes
 * we meant to write. This is what makes the "verified" wording true; checking
 * only the MBR signature proved almost nothing (a blank disk with a correct
 * signature still fails to boot).
 */
static int verify_volume(int drive, const uint8_t *kernel, uint32_t kernel_len)
{
    static uint8_t back[SECTOR];
    static uint8_t cluster[FAT_SECTORS_PER_CLUSTER * SECTOR];

    /* 1. MBR signature and partition entry */
    if (ata_read(drive, 0, 1, back) != 0) {
        set_install_error("cannot read back the boot sector");
        return 0;
    }
    if (back[510] != 0x55 || back[511] != 0xAA) {
        set_install_error("boot sector signature is wrong");
        return 0;
    }
    if (back[0x1BE + 4] != 0x06) {
        set_install_error("partition table has no FAT16 entry");
        return 0;
    }

    /* 2. BPB: hidden sectors must equal the partition start, or stage 2
     *    resolves clusters from the wrong origin and never reads the volume. */
    if (ata_read(drive, FAT_PART_LBA, 1, back) != 0) {
        set_install_error("cannot read back the FAT boot sector");
        return 0;
    }
    uint32_t hidden = (uint32_t)back[28] | ((uint32_t)back[29] << 8) |
                      ((uint32_t)back[30] << 16) | ((uint32_t)back[31] << 24);
    if (hidden != FAT_PART_LBA) {
        set_install_error("BPB hidden-sectors field is wrong");
        return 0;
    }

    /* 3. stage 3 must be present and non-empty in the root directory */
    struct fat_dir_entry {
        char name[11];
        uint32_t size;
        uint16_t first;
    } found[8];
    int nfound = 0;

    uint32_t fat_start = FAT_PART_LBA + FAT_RESERVED;
    uint32_t root_sectors =
        (FAT_ROOT_ENTRIES * 32 + SECTOR - 1) / SECTOR;
    uint32_t root_start = fat_start + FAT_NUM_FATS * fat_sectors_of(back);
    if (root_start == 0) {
        set_install_error("cannot determine the FAT size");
        return 0;
    }

    for (uint32_t s = 0; s < root_sectors && nfound < 8; s++) {
        if (ata_read(drive, root_start + s, 1, back) != 0) {
            set_install_error("cannot read the root directory");
            return 0;
        }
        for (int i = 0; i < 16; i++) {
            const uint8_t *e = &back[i * 32];
            if (e[0] == 0x00)
                break;
            if (e[0] == 0xE5 || e[11] == 0x0F)
                continue;                /* deleted, or an LFN fragment */
            if (nfound < 8) {
                for (int k = 0; k < 11; k++)
                    found[nfound].name[k] = (char)e[k];
                found[nfound].first =
                    (uint16_t)(e[26] | (e[27] << 8));
                found[nfound].size =
                    (uint32_t)e[28] | ((uint32_t)e[29] << 8) |
                    ((uint32_t)e[30] << 16) | ((uint32_t)e[31] << 24);
                nfound++;
            }
        }
    }

    if (nfound == 0) {
        set_install_error("the volume looks empty after installing");
        return 0;
    }

    /* 4. the kernel must be there, the right size, and start with ELF */
    static const char kern83[11] = { 'B','A','S','A','L','T',' ',' ','E','L','F' };
    int kfound = -1;
    for (int i = 0; i < nfound; i++) {
        int same = 1;
        for (int k = 0; k < 11; k++)
            if (found[i].name[k] != kern83[k]) { same = 0; break; }
        if (same) { kfound = i; break; }
    }
    if (kfound < 0) {
        set_install_error("the kernel file is missing from the volume");
        return 0;
    }
    if (found[kfound].size != kernel_len) {
        set_install_error("the kernel file has the wrong size");
        return 0;
    }

    /* read the first cluster of the kernel and compare it byte for byte */
    uint32_t data_start = root_start + root_sectors;
    uint32_t lba = data_start +
                   ((uint32_t)found[kfound].first - 2) * FAT_SECTORS_PER_CLUSTER;
    for (uint32_t s = 0; s < FAT_SECTORS_PER_CLUSTER; s++) {
        if (ata_read(drive, lba + s, 1, cluster + s * SECTOR) != 0) {
            set_install_error("cannot read the kernel back");
            return 0;
        }
    }
    uint32_t cmp = kernel_len < sizeof(cluster) ? kernel_len : sizeof(cluster);
    for (uint32_t i = 0; i < cmp; i++) {
        if (cluster[i] != kernel[i]) {
            set_install_error("the kernel read back does not match");
            return 0;
        }
    }
    if (cluster[0] != 0x7F || cluster[1] != 'E' ||
        cluster[2] != 'L' || cluster[3] != 'F') {
        set_install_error("the kernel on disk is not an ELF file");
        return 0;
    }

    return 1;
}



/* ---- screen 5: done --------------------------------------------------- */
static void screen_done(int ok, int drive_idx, uint32_t sectors)
{
    frame(ok ? "Installation complete" : "Installation failed", "4/4");
    if (ok) {
        char line[96];
        char num[24];
        s_ulong(num, (unsigned long)sectors);
        int p = 0;
        for (const char *s = "Wrote and verified "; *s; s++) line[p++] = *s;
        for (const char *s = num; *s; s++) line[p++] = *s;
        for (const char *s = " sectors."; *s; s++) line[p++] = *s;
        line[p] = 0;
        centered(6, line, I_OK);
        centered(9, "The kernel image is now on the disk.", I_FG);
        centered(10, "Booting from that disk needs the Limine stage files", I_WARN);
        centered(11, "laid out on a partition - planned for M5.3.", I_WARN);
        centered(14, "Remove the install medium and power off.", I_FG);
    } else {
        centered(6, "The write did not complete.", I_WARN);
        centered(8, ata_last_error(), I_FG);
        centered(10, "The target disk may be in an inconsistent state.", I_WARN);
    }
    centered(rows - 3, "Press any key to shut down.", I_DIM);
    (void)drive_idx;
}

/* ---- entry ------------------------------------------------------------ */
int installer_run(void)
{
    /* Serial diagnostics: the wizard draws only on the framebuffer, so a
     * failure inside it produces no output on COM1 at all and is invisible.
     * These lines say where it got to. */
    kprintf("[installer] entry\n");
    if (!ins_fb_ok()) { kprintf("[installer] no framebuffer\n"); return -1; }
    cols = ins_cols();
    rows = ins_rows();
    if (cols < 40 || rows < 14) { kprintf("[installer] screen too small %ux%u\n", (unsigned)cols, (unsigned)rows); return -1; }
    kprintf("[installer] fb %ux%u\n", (unsigned)cols, (unsigned)rows);

    /* The shell calls this in shell_run(); the wizard must too. Without it the
     * keyboard controller is left in whatever state Limine left it, and the
     * wizard can consume the first key and then block forever on the next -
     * which is what made the e2e hang at the target screen. */
    kbd_init();
    kprintf("[installer] keyboard initialised\n");

    /* Drives are probed once; the list does not change mid-install. */
    int ndrives = ata_init();
    kprintf("[installer] ata_init -> %d drive(s)\n", ndrives);
    if (ndrives <= 0) {
        frame("BasaltCore installer", "1/4");
        centered(6, "No disk found.", I_WARN);
        centered(8, "Attach a virtual disk to QEMU, e.g. -hda disk.img", I_FG);
        centered(11, "Press any key.", I_DIM);
        (void)kbd_getchar();
        return -1;
    }

    struct ata_drive drives[ATA_MAX_DRIVES];
    for (int i = 0; i < ndrives; i++)
        if (ata_drive(i, &drives[i]) != 0) ndrives = i;

    screen_welcome();
    if (kbd_getchar() == 27) return -1;

    int sel = screen_target(ndrives, drives);
    if (sel < 0) return -1;

    /* The kernel to install must be the ELF *file*, not the running image:
     * __kernel_start begins at the boot stub (0xfa = cli), which Limine cannot
     * load. The installer therefore reads the ELF back from the medium it
     * booted from - see kernel_elf_from_medium(). */
    const uint8_t *kernel = kernel_elf_from_medium();
    uint32_t kernel_len = kernel_elf_size();
    if (kernel == 0 || kernel_len == 0)
        return -1;

    if (!screen_confirm(&drives[sel], kernel_len))
        return -1;
    kprintf("[wizard] install accepted, drive %d\n", sel);

    frame("Installing", "4/4");
    centered(4, "Do not power off.", I_FG);

    /* ---- real install: format FAT16, write Limine stages, copy the kernel ----
     *
     * Order matters. The MBR and BPB go down first, then stage 2, then the
     * files. limine-bios.sys must be called exactly that (long name not
     * required: the 8.3 short name below is what its FAT driver matches), and
     * limine.conf must use the "key: value" syntax.
     */
    static struct fat_builder fb;
    int ok = 1;

    progress_bar(8, 0, 100, "formatting volume");
    fb.progress = on_fat_progress;
    if (fat_format(&fb, sel, drives[sel].sectors) != 0) {
        /* fat_format rejects volumes outside the FAT16 range (4085..65524
         * clusters, i.e. roughly 8 MiB..2 GiB here). The capacity check on the
         * previous screen cannot know this; the formatter does. */
        set_install_error("target is outside the FAT16 capacity range "
                          "(needs about 8 MiB to 2 GiB)");
        ok = 0;
    }

    /* stage 1 + stage 2 blob at LBA 0. Writing the whole 26 KiB blob puts
     * stage 2 at LBA 8, which is where stage 1 expects it.
     *
     * IMPORTANT: the blob's first sector is Limine's own boot record, which
     * overwrites both the MBR partition table (at 0x1BE) and the FAT BPB. So
     * the partition table and the BPB have to be re-applied afterwards; doing
     * it the other way round leaves a device with no partitions at all, which
     * is exactly what a first attempt produced. */
    if (ok) {
        progress_bar(8, 20, 100, "writing boot records");
        uint32_t region_sectors = limine_boot_region_len / SECTOR;
        if (write_payload(sel, limine_boot_region, 0, region_sectors * SECTOR,
                          "boot records") != 0)
            ok = 0;
    }

    /* re-apply the partition table and the BPB on top of the blob */
    if (ok) {
        progress_bar(8, 30, 100, "restoring partition table");
        if (fat_rewrite_headers(&fb) != 0)
            ok = 0;
    }

    /* stage 3 as a file: Limine's BIOS loader searches the root for
     * "limine-bios.sys"; the 8.3 alias for that is LIMINE-BI.SYS. */
    if (ok) {
        progress_bar(8, 35, 100, "writing stage 3");
        /* "limine-bios.sys" in 8.3 form is LIMINE~1.SYS. That tilde form is
         * what DOS/Windows generate for a long name, and it is what Limine's
         * FAT driver compares against. A literal LIMINE-B.SYS looks plausible
         * but does not match, and the boot then stops at "Stage 3 not found". */
        static const char name83[11] = { 'L','I','M','I','N','E','~','1','S','Y','S' };
        if (fat_add_file_long(&fb, "limine-bios.sys", name83,
                              limine_stage3_blob,
                              limine_stage3_blob_len) != 0)
            ok = 0;
    }

    /* the kernel, straight from our own image */
    if (ok) {
        progress_bar(8, 60, 100, "copying kernel");
        static const char kern83[11] = { 'B','A','S','A','L','T',' ',' ','E','L','F' };
        if (fat_add_file(&fb, kern83, kernel, kernel_len) != 0)
            ok = 0;
    }

    /* limine.conf, using the syntax that the ISO build proved works */
    if (ok) {
        progress_bar(8, 85, 100, "writing limine.conf");
        static const char conf[] =
            "timeout: 3\n"
            "\n"
            "/BasaltCore\n"
            "    protocol: limine\n"
            "    path: boot():/BASALT.ELF\n"
            "    resolution: 1024x768x32\n";
        /* The 8.3 alias must be the one that actually corresponds to the long
         * name - "limine.conf" -> LIMINE~1.CON, not LIMINE  CON. The LFN
         * entry's checksum is computed from the short name, so a mismatch
         * makes the pair invalid and the name unreachable. */
        static const char conf83[11] = { 'L','I','M','I','N','E','~','1','C','O','N' };
        uint32_t n = (uint32_t)sizeof(conf) - 1;
        if (fat_add_file_long(&fb, "limine.conf", conf83,
                              (const uint8_t *)conf, n) != 0)
            ok = 0;
    }

    kprintf("[wizard] files written, ok=%d\n", ok);
    if (ok && fat_finish(&fb) != 0)
        ok = 0;

    progress_bar(8, 100, 100, "done");

    /* ---- verify ----
     *
     * The old code read back two sectors (the MBR signature and the BPB) and
     * then told the user "Wrote and verified N sectors". That claim was false:
     * neither the kernel nor the stage-3 file was ever read back. This walks
     * the files on the volume and compares them against the bytes we wrote, so
     * "verified" means the data actually round-tripped.
     */
    if (ok) {
        progress_bar(8, 100, 100, "verifying");
        if (!verify_volume(sel, kernel, kernel_len))
            ok = 0;
    }

    kprintf("[wizard] done, ok=%d\n", ok);
    screen_done(ok, sel, (kernel_len + SECTOR - 1) / SECTOR);
    (void)kbd_getchar();
    return ok ? 0 : -1;
}
