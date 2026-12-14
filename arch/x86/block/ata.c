/*
 * Basalt - ATA PIO block driver (M5.2).
 *
 * Classic port-mapped ATA with the 400 ns alt-status delay trick and PIO
 * transfer loops. No interrupts: everything polls status bits, which matches
 * how the keyboard and TUI already work in M5.x (IRQs stay disabled).
 *
 * Register layout per channel (I/O base):
 *   +0 data, +1 error/features, +2 sector count, +3 LBA low, +4 LBA mid,
 *   +5 LBA high, +6 drive/head, +7 status/command
 * Control base = I/O base + 0x206 (alt status / device control).
 */
#include "ata.h"
#include "io/io.h"

#define CH_PRIMARY_IO    0x1F0
#define CH_PRIMARY_CTRL  0x3F6
#define CH_SECONDARY_IO  0x170
#define CH_SECONDARY_CTRL 0x376

/* status bits */
#define ST_ERR  0x01
#define ST_DRQ  0x08
#define ST_DF   0x20
#define ST_RDY  0x40
#define ST_BSY  0x80

/* commands */
#define CMD_IDENTIFY      0xEC
#define CMD_READ_PIO      0x20
#define CMD_WRITE_PIO     0x30
#define CMD_FLUSH         0xE7
#define CMD_SET_FEATURES  0xEF

/* ATA timeouts, in polling iterations. Generous: TCG emulation is slow. */
#define POLL_LIMIT 2000000u

static struct ata_drive drives[ATA_MAX_DRIVES];
static int drive_count;
static const char *last_error = "";

static void set_err(const char *msg) { last_error = msg; }
const char *ata_last_error(void) { return last_error; }

static uint16_t ch_io(int ch) { return ch == 0 ? CH_PRIMARY_IO : CH_SECONDARY_IO; }
static uint16_t ch_ctrl(int ch) { return ch == 0 ? CH_PRIMARY_CTRL : CH_SECONDARY_CTRL; }

/* 400 ns settle time: reading the alternate status register 4 times is the
 * canonical way to burn the required delay without a timer. */
static void delay_400ns(int ch)
{
    (void)inb(ch_ctrl(ch));
    (void)inb(ch_ctrl(ch));
    (void)inb(ch_ctrl(ch));
    (void)inb(ch_ctrl(ch));
}

static int wait_not_busy(int ch)
{
    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint8_t st = inb(ch_ctrl(ch));
        if (!(st & ST_BSY))
            return 0;
    }
    return -1;
}

static int wait_drq(int ch)
{
    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint8_t st = inb(ch_io(ch) + 7);
        if (st & (ST_ERR | ST_DF)) return -1;
        if (!(st & ST_BSY) && (st & ST_DRQ)) return 0;
    }
    return -1;
}

/* Select drive and wait for it to report ready. Non-destructive. */
static int select_drive(int ch, int drv)
{
    uint16_t io = ch_io(ch);
    outb(io + 6, (uint8_t)(0xA0 | (drv << 4)));
    delay_400ns(ch);
    for (uint32_t i = 0; i < 50000; i++) {
        uint8_t st = inb(ch_io(ch) + 7);
        if (st == 0 || st == 0xFF) return -1;   /* no device / floating bus */
        if (!(st & ST_BSY) && (st & ST_RDY)) return 0;
    }
    return -1;
}

/* Swap bytes in a 16-bit word (ATA strings are big-endian within words). */
static void ata_string(char *dst, const uint16_t *src, int words)
{
    for (int i = 0; i < words; i++) {
        dst[i * 2] = (char)(src[i] >> 8);
        dst[i * 2 + 1] = (char)(src[i] & 0xFF);
    }
    dst[words * 2] = 0;
    /* trim trailing spaces */
    for (int i = words * 2 - 1; i >= 0 && dst[i] == ' '; i--)
        dst[i] = 0;
}

static int identify(int ch, int drv, struct ata_drive *out)
{
    uint16_t io = ch_io(ch);
    uint16_t buf[256];

    if (select_drive(ch, drv) != 0)
        return -1;

    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, CMD_IDENTIFY);
    delay_400ns(ch);

    /* A non-ATA device leaves status at 0 after a short delay. */
    uint8_t st = inb(io + 7);
    if (st == 0)
        return -1;

    if (wait_not_busy(ch) != 0)
        return -1;

    /* ATAPI devices set the signature in LBA mid/high instead of DRQ. */
    if (!(inb(io + 7) & ST_DRQ) || inb(io + 4) != 0 || inb(io + 5) != 0)
        return -1;

    for (int i = 0; i < 256; i++) {
        /* Two statements on purpose: `inb() | (inb() << 8)` has unspecified
         * evaluation order and the data port advances on every read, which
         * swapped/duplicated words (the driver once reported a bogus model). */
        uint16_t lo = inb(io);
        uint16_t hi = inb(io);
        buf[i] = (uint16_t)(lo | (hi << 8));
    }

    out->present = 1;
    out->channel = ch;
    out->drive = drv;
    out->sectors = ((uint32_t)buf[61] << 16) | buf[60];
    ata_string(out->model, &buf[27], 20);
    ata_string(out->serial, &buf[10], 10);
    return 0;
}

int ata_init(void)
{
    drive_count = 0;
    for (int i = 0; i < ATA_MAX_DRIVES; i++)
        drives[i].present = 0;

    for (int ch = 0; ch < 2; ch++) {
        /* soft reset the channel once so a previous stage cannot wedge it */
        outb(ch_ctrl(ch), 0x04);
        delay_400ns(ch);
        outb(ch_ctrl(ch), 0x00);
        delay_400ns(ch);

        for (int drv = 0; drv < 2; drv++) {
            struct ata_drive d;
            for (unsigned k = 0; k < sizeof(d); k++) ((char *)&d)[k] = 0;
            if (identify(ch, drv, &d) == 0) {
                drives[drive_count++] = d;
            }
        }
    }
    return drive_count;
}

int ata_drive(int index, struct ata_drive *out)
{
    if (index < 0 || index >= drive_count) return -1;
    *out = drives[index];
    return 0;
}

/* Program the 28-bit LBA registers for a transfer. */
static int setup_lba(int index, uint32_t lba, uint32_t count, uint8_t cmd)
{
    struct ata_drive *d = &drives[index];
    uint16_t io = ch_io(d->channel);

    if (lba + count > d->sectors) { set_err("LBA beyond disk end"); return -1; }
    if (count == 0) { set_err("zero-length transfer"); return -1; }

    if (select_drive(d->channel, d->drive) != 0) { set_err("drive not ready"); return -1; }

    outb(io + 2, (uint8_t)(count & 0xFF));
    outb(io + 3, (uint8_t)(lba & 0xFF));
    outb(io + 4, (uint8_t)((lba >> 8) & 0xFF));
    outb(io + 5, (uint8_t)((lba >> 16) & 0xFF));
    outb(io + 7, cmd);
    delay_400ns(d->channel);
    return 0;
}

int ata_read(int index, uint32_t lba, uint32_t count, void *buf)
{
    if (index < 0 || index >= drive_count) { set_err("bad drive index"); return -1; }
    struct ata_drive *d = &drives[index];
    uint16_t io = ch_io(d->channel);
    uint16_t *p = (uint16_t *)buf;

    if (setup_lba(index, lba, count, CMD_READ_PIO) != 0)
        return -1;

    for (uint32_t s = 0; s < count; s++) {
        if (wait_drq(d->channel) != 0) { set_err("read: DRQ timeout"); return -1; }
        for (int i = 0; i < 256; i++) {
            uint16_t lo = inb(io);
            uint16_t hi = inb(io);
            p[s * 256 + i] = (uint16_t)(lo | (hi << 8));
        }
        delay_400ns(d->channel);
    }
    return 0;
}

int ata_write(int index, uint32_t lba, uint32_t count, const void *buf)
{
    if (index < 0 || index >= drive_count) { set_err("bad drive index"); return -1; }
    struct ata_drive *d = &drives[index];
    uint16_t io = ch_io(d->channel);
    const uint16_t *p = (const uint16_t *)buf;

    if (setup_lba(index, lba, count, CMD_WRITE_PIO) != 0)
        return -1;

    for (uint32_t s = 0; s < count; s++) {
        if (wait_drq(d->channel) != 0) { set_err("write: DRQ timeout"); return -1; }
        for (int i = 0; i < 256; i++) {
            uint16_t w = p[s * 256 + i];
            outb(io, (uint8_t)(w & 0xFF));
            outb(io, (uint8_t)(w >> 8));
        }
        delay_400ns(d->channel);
    }
    if (wait_not_busy(d->channel) != 0) { set_err("write: busy timeout"); return -1; }
    return 0;
}

/* Re-run IDENTIFY on a configured drive and hand back the first words.
 * Diagnostic hook for the shell's `ata d` command. */
int ata_identify_words(int index, uint16_t *out256)
{
    if (index < 0 || index >= drive_count) return -1;
    struct ata_drive *d = &drives[index];
    uint16_t io = ch_io(d->channel);
    uint16_t buf[256];

    if (select_drive(d->channel, d->drive) != 0) { set_err("identify: not ready"); return -1; }
    outb(io + 2, 0);
    outb(io + 3, 0);
    outb(io + 4, 0);
    outb(io + 5, 0);
    outb(io + 7, CMD_IDENTIFY);
    delay_400ns(d->channel);
    if (wait_not_busy(d->channel) != 0) { set_err("identify: busy"); return -1; }
    if (!(inb(io + 7) & ST_DRQ)) { set_err("identify: no DRQ"); return -1; }

    /* Read the 256-word IDENTIFY block. The device raises DRQ per 256-word
     * burst, but some emulated chipsets drop it if we do not re-check BSY/DRQ
     * while draining - so poll every 32 words. */
    for (int i = 0; i < 256; i++) {
        if ((i & 31) == 0 && i != 0) {
            if (wait_not_busy(d->channel) != 0) { set_err("identify: busy mid-read"); return -1; }
            if (!(inb(io + 7) & ST_DRQ)) { set_err("identify: DRQ lost mid-read"); return -1; }
        }
        uint16_t lo = inb(io);
        uint16_t hi = inb(io);
        buf[i] = (uint16_t)(lo | (hi << 8));
    }

    for (int i = 0; i < 256; i++)
        out256[i] = buf[i];
    return 0;
}

int ata_flush(int index)
{
    if (index < 0 || index >= drive_count) { set_err("bad drive index"); return -1; }
    struct ata_drive *d = &drives[index];
    outb(ch_io(d->channel) + 7, CMD_FLUSH);
    if (wait_not_busy(d->channel) != 0) { set_err("flush: busy timeout"); return -1; }
    return 0;
}
