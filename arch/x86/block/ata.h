/* Basalt - ATA PIO block driver (M5.2).
 *
 * Polled (no IRQs, consistent with the rest of M5.x) ATA-1/ATA-2 PIO access to
 * the primary and secondary IDE channels. Enough to IDENTIFY drives, read and
 * write 512-byte sectors with 28-bit LBA, which is all the installer needs.
 *
 * Scope/limits (deliberate, documented):
 *   - 28-bit LBA only (128 GiB), no LBA48
 *   - no DMA, no NCQ, no partition table parsing
 *   - master/slave on both channels
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ATA_SECTOR_SIZE 512
#define ATA_MAX_DRIVES  4

struct ata_drive {
    int present;
    int channel;        /* 0 = primary, 1 = secondary */
    int drive;          /* 0 = master, 1 = slave */
    uint32_t sectors;   /* 28-bit LBA capacity */
    char model[41];     /* NUL-terminated */
    char serial[21];
};

/* Probe all four possible drives. Returns the number found. */
int ata_init(void);

/* Describe drive index (0..3). Returns 0 on success, -1 if absent. */
int ata_drive(int index, struct ata_drive *out);

/* Read `count` sectors starting at LBA `lba` into `buf`. 0 = ok, <0 = error. */
int ata_read(int index, uint32_t lba, uint32_t count, void *buf);

/* Write `count` sectors from `buf`. 0 = ok, <0 = error.
 * DESTRUCTIVE: this really writes the target device. */
int ata_write(int index, uint32_t lba, uint32_t count, const void *buf);

/* Flush the device's write cache. */
int ata_flush(int index);

/* Diagnostic: re-run IDENTIFY and hand back the first 8 words (word 0/1 =
 * configuration, 49 = capabilities, 60/61 = LBA count, 83 = LBA48 support).
 * Returns 0 on success. */
int ata_identify_words(int index, uint16_t *out256);

/* Diagnostic: current status byte of the drive's channel. */
uint8_t ata_status(int index);
uint8_t ata_error(int index);

/* Last error, for the UI to display. */
const char *ata_last_error(void);

#ifdef __cplusplus
}
#endif
