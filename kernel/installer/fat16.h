/* Basalt - in-kernel FAT16 image builder (M5.3).
 *
 * Writes a bootable FAT16 volume plus the Limine BIOS stages straight to a
 * block device, so the installer performs a real install rather than copying a
 * prebuilt image.
 *
 * The layout and the ordering of the steps mirror tools/mkdisk.sh, which was
 * verified to boot on QEMU. Anything changed here must keep these invariants:
 *
 *   LBA 0            MBR: stage 1 + one active FAT16 partition at PART_LBA
 *   LBA 8..63        stage 2 (embedded blob; Limine always uses byte 0x1000)
 *   LBA PART_LBA     FAT16 boot sector (BPB)
 *   PART_LBA + R     FAT1, FAT2, root directory, data
 *
 * and the two non-obvious fields that broke earlier attempts:
 *
 *   - BPB "hidden sectors" must equal PART_LBA. A zero there makes stage 2
 *     resolve clusters relative to the wrong origin and it never reads the
 *     volume (boot hangs before the menu).
 *   - The partition must start at >= 63 (limine's own safety check) and must
 *     not overlap the stage-2 region.
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Geometry chosen to match the verified host-side image. */
#define FAT_PART_LBA      2048u
#define FAT_RESERVED      128u
#define FAT_SECTORS_PER_CLUSTER 4u
#define FAT_ROOT_ENTRIES  512u
#define FAT_NUM_FATS      2u

/*
 * FAT16 is only valid for 4085..65524 clusters. Below that the volume is a
 * FAT12 (whose 12-bit entries this code cannot write) and above it a FAT32;
 * silently producing either would yield a filesystem that looks fine to a
 * directory listing and then corrupts data. The installer refuses both.
 */
#define FAT16_MIN_CLUSTERS 4085u
#define FAT16_MAX_CLUSTERS 65524u
/* Entries 0xFFF7..0xFFFF are reserved/EOC markers, never valid cluster links. */
#define FAT16_EOC          0xFFFFu
#define FAT16_FIRST_RESERVED 0xFFF7u

/* Progress callback: bytes written so far, and a short stage description. */
typedef void (*fat_progress_fn)(uint32_t done, uint32_t total, const char *stage);

struct fat_builder {
    int drive;                 /* ATA drive index */
    uint32_t total_sectors;    /* device capacity */
    uint32_t fat_start;        /* first FAT sector (absolute LBA) */
    uint32_t fat_sectors;      /* sectors per FAT */
    uint32_t root_start;       /* first root-directory sector */
    uint32_t root_sectors;
    uint32_t data_start;       /* first data sector */
    uint32_t next_cluster;     /* next free cluster number */
    uint32_t clusters;         /* usable cluster count */
    int root_next;             /* next free root-directory slot */
    fat_progress_fn progress;
    uint32_t total_bytes;      /* for progress reporting */
    uint32_t done_bytes;
};

/* Format a fresh FAT16 volume at FAT_PART_LBA and write the MBR. Returns 0 on
 * success. Destroys the previous contents of the device. */
int fat_format(struct fat_builder *b, int drive, uint32_t total_sectors);

/* Create a file in the root directory with the given 8.3 name (11 chars, space
 * padded, e.g. "LIMINE  SYS") and contents. Returns 0 on success. */
int fat_add_file(struct fat_builder *b, const char name83[11],
                 const uint8_t *data, uint32_t len);

/* Same, but also emit LFN entries so the file is reachable under `long_name`.
 * Limine matches its config and stage-3 files by long name, so this is what
 * the installer must use for those two. */
int fat_add_file_long(struct fat_builder *b, const char *long_name,
                      const char name83[11], const uint8_t *data, uint32_t len);

/* Flush cached writes. */
int fat_finish(struct fat_builder *b);

/* Re-apply the MBR partition table and the FAT BPB. Needed after Limine's
 * stage-1/2 blob overwrites sector 0 and the volume's first sector. */
int fat_rewrite_headers(struct fat_builder *b);

#ifdef __cplusplus
}
#endif
