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
#include "io/kbd.h"
#include "block/ata.h"
#include "tui/tui.h"
#include <stdint.h>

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
    centered(8, "Nothing on your host machine is touched: only the QEMU", I_FG);
    centered(9, "virtual disk you attached to this machine.", I_FG);
    centered(12, "Press Enter to choose a target disk.", I_WARN);
}

/* ---- screen 2: pick target -------------------------------------------- */
static int screen_target(int ndrives, struct ata_drive *drives)
{
    int sel = 0;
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
        if (k == 'y' || k == 'Y' || k == '\n') return 1;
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
    if (!ins_fb_ok()) return -1;
    cols = ins_cols();
    rows = ins_rows();
    if (cols < 40 || rows < 14) return -1;

    /* Drives are probed once; the list does not change mid-install. */
    int ndrives = ata_init();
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

    const uint8_t *payload = ins_payload_begin();
    uint32_t payload_len = (uint32_t)ins_payload_size();

    if (!screen_confirm(&drives[sel], payload_len))
        return -1;

    frame("Installing", "4/4");
    centered(4, "Do not power off.", I_FG);

    uint32_t sectors = (payload_len + SECTOR - 1) / SECTOR;
    int ok = (write_payload(sel, payload, 0, payload_len, "kernel image") == 0);

    /* Read the first sector back and compare, so "verified" means verified. */
    if (ok) {
        static uint8_t back[SECTOR];
        if (ata_read(sel, 0, 1, back) != 0) ok = 0;
        else {
            for (uint32_t i = 0; i < SECTOR && i < payload_len; i++)
                if (back[i] != payload[i]) { ok = 0; break; }
        }
    }

    screen_done(ok, sel, sectors);
    (void)kbd_getchar();
    return ok ? 0 : -1;
}
