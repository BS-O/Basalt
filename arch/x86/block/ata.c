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
#define POLL_LIMIT 20000000u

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

/*
 * Wait for the device to be ready to transfer a PIO block.
 *
 * QEMU (and real drives after an implicit seek) can report BSY together with
 * DRQ: the status byte goes 0xd0 = BSY|RDY|... for a moment while the data
 * register is already primed. Requiring BSY to be clear first therefore hangs.
 * Accept as soon as DRQ is set and no error/device-fault bit is raised.
 */
static int wait_drq(int ch)
{
    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint8_t st = inb(ch_io(ch) + 7);
        if (st & (ST_ERR | ST_DF)) return -1;
        if (st & ST_DRQ) return 0;
    }
    return -1;
}

/*
 * Like wait_not_busy() but reads the PRIMARY status port instead of the alt
 * status port. Required after issuing a PIO command: reading alt-status in
 * QEMU clears the pending DRQ, which truncates the transfer.
 */
static int wait_not_busy_primary(int ch)
{
    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint8_t st = inb(ch_io(ch) + 7);
        if (st & (ST_ERR | ST_DF)) return -1;
        if (!(st & ST_BSY)) return 0;
    }
    return -1;
}

/* Select drive and wait for it to report ready. Non-destructive. */
static int select_drive(int ch, int drv)
{
    uint16_t io = ch_io(ch);
    outb(io + 6, (uint8_t)(0xE0 | (drv << 4)));   /* 0xE0 = LBA mode; 0xA0 would select CHS */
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

/*
 * Soft-reset a channel and wait for both drives to settle.
 * Per ATA-1: after SRST deassert the device sets BSY for up to 31s (real
 * hardware) or a few ms (emulated); we must poll until BSY clears AND the
 * status is not 0x00/0xFF before talking to it.
 */
static int channel_reset(int ch)
{
    /*
     * Both writes keep bit 1 (nIEN) set: this kernel is polled-only and its IDT
     * has exception gates but no IRQ gates, so an ATA interrupt would arrive as
     * an unhandled vector and halt the machine. nIEN=1 tells the drive not to
     * raise IRQ14/15 at all.
     *
     * The reset value was 0x00, which clears nIEN - a latent triple-fault armed
     * on every call, surviving only because interrupts happen to stay disabled
     * (cli) everywhere this runs.
     */
    outb(ch_ctrl(ch), 0x06);   /* SRST = 1, nIEN = 1 */
    delay_400ns(ch);
    delay_400ns(ch);
    delay_400ns(ch);
    delay_400ns(ch);
    outb(ch_ctrl(ch), 0x02);   /* SRST = 0, nIEN = 1 */
    delay_400ns(ch);
    delay_400ns(ch);
    delay_400ns(ch);
    delay_400ns(ch);

    for (uint32_t i = 0; i < POLL_LIMIT; i++) {
        uint8_t st = inb(ch_io(ch) + 7);
        if (st == 0xFF) return -1;          /* no controller */
        if (!(st & ST_BSY)) return 0;
    }
    return -1;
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

    /* NOTE: do NOT call delay_400ns() here. It reads the ALT STATUS port
     * (0x3f6), and in QEMU reading alt-status after a PIO command clears the
     * DRQ that the device just raised, so the 256-word transfer would die a
     * few words in. Poll the primary status port instead. */
    uint8_t st = inb(io + 7);
    if (st == 0)
        return -1;   /* no device on this position */

    if (wait_not_busy_primary(ch) != 0)
        return -1;

    /* ATAPI devices put 0x14/0xEB in LBA mid/high instead of asserting DRQ. */
    if (!(inb(io + 7) & ST_DRQ) || inb(io + 4) != 0 || inb(io + 5) != 0)
        return -1;

    for (int i = 0; i < 256; i++) {
        /* Two statements on purpose: `inb() | (inb() << 8)` has unspecified
         * evaluation order and the data port advances on every read, which
         * swapped/duplicated words (the driver once reported a bogus model). */
        buf[i] = inw(io);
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
        /* Reset the channel and WAIT for BSY to clear before probing. The
         * previous version reset and immediately called IDENTIFY, which made
         * QEMU answer mid-reset and lose DRQ a few words into the transfer. */
        if (channel_reset(ch) != 0)
            continue;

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
/*
 * LBA28 covers 0..0x0FFFFFFF (128 GiB). Bits 24..27 belong in the low nibble of
 * the drive/head register alongside the mode and drive bits.
 */
#define ATA_LBA28_MAX 0x0FFFFFFFu

static int setup_lba(int index, uint32_t lba, uint32_t count, uint8_t cmd)
{
    struct ata_drive *d = &drives[index];
    uint16_t io = ch_io(d->channel);

    /* Overflow-safe bound check. `lba + count` could wrap and let a transfer
     * run past the end of the disk; compare against (sectors - lba) instead. */
    if (lba >= d->sectors || count > d->sectors - lba) {
        set_err("LBA beyond disk end");
        return -1;
    }
    if (count == 0) { set_err("zero-length transfer"); return -1; }

    /*
     * This driver speaks LBA28 only. Silently truncating a 32-bit LBA to 28 bits
     * would read or write the wrong sector on a disk larger than 128 GiB - and
     * the installer happily formats whatever it is pointed at, so "wrong
     * sector" means destroyed data, not a failed test. Refuse instead.
     */
    if (lba > ATA_LBA28_MAX) {
        set_err("LBA beyond the 128 GiB LBA28 limit");
        return -1;
    }

    if (select_drive(d->channel, d->drive) != 0) { set_err("drive not ready"); return -1; }

    outb(io + 2, (uint8_t)(count & 0xFF));
    outb(io + 3, (uint8_t)(lba & 0xFF));
    outb(io + 4, (uint8_t)((lba >> 8) & 0xFF));
    outb(io + 5, (uint8_t)((lba >> 16) & 0xFF));
    /* Re-write the drive/head register with bits 24..27 of the LBA. select_drive
     * already set the mode and drive bits, but it has no LBA to place, so the
     * high nibble is only correct if it is set here. */
    outb(io + 6, (uint8_t)(0xE0 | (d->drive << 4) | ((lba >> 24) & 0x0F)));
    outb(io + 7, cmd);
    /* do not read alt-status here: it would clear the DRQ we are about to poll */
    (void)inb(io + 7);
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
        uint8_t _st = inb(io + 7); (void)_st;
        for (int i = 0; i < 256; i++) {
            p[s * 256 + i] = inw(io);
        }
        (void)inb(io + 7);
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
            outw(io, p[s * 256 + i]);
        }
        (void)inb(io + 7);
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
    /* Same rule as identify(): never read alt-status after the command. */
    if (wait_not_busy_primary(d->channel) != 0) { set_err("identify: busy"); return -1; }
    if (!(inb(io + 7) & ST_DRQ)) { set_err("identify: no DRQ"); return -1; }

    /* Drain the whole 256-word block in one go. */
    for (int i = 0; i < 256; i++) {
        buf[i] = inw(io);
    }

    for (int i = 0; i < 256; i++)
        out256[i] = buf[i];
    return 0;
}

int ata_flush(int index)
{
    if (index < 0 || index >= drive_count) { set_err("bad drive index"); return -1; }
    struct ata_drive *d = &drives[index];

    /*
     * FLUSH CACHE applies to whichever drive is currently selected. Without
     * selecting first, a flush issued for drive 1 could be delivered to drive 0
     * on the same channel - so the data we think is on disk may still be in the
     * other drive's cache, and the installer's "power off is safe" claim would
     * rest on that.
     */
    if (select_drive(d->channel, d->drive) != 0) { set_err("flush: drive not ready"); return -1; }

    outb(ch_io(d->channel) + 7, CMD_FLUSH);
    if (wait_not_busy(d->channel) != 0) { set_err("flush: busy timeout"); return -1; }
    return 0;
}

/* Diagnostic: current status byte of a drive's channel, for the shell. */
uint8_t ata_status(int index)
{
    if (index < 0 || index >= drive_count) return 0;
    return inb(ch_io(drives[index].channel) + 7);
}

/* Diagnostic: error register of a drive's channel. */
uint8_t ata_error(int index)
{
    if (index < 0 || index >= drive_count) return 0;
    return inb(ch_io(drives[index].channel) + 1);
}