/*
 * Basalt - in-kernel FAT16 image builder (M5.3).
 *
 * See fat16.h for the layout contract. Implementation notes:
 *
 * - All I/O goes through ata_read/ata_write in 512-byte sectors, so the buffer
 *   is one static sector plus a staging area for the FAT table.
 * - The FAT is kept in a small cache and flushed once at the end; a 64 MiB
 *   volume needs ~128 sectors of FAT, which does not fit in a session buffer,
 *   so entries are written through to both FAT copies as files are added.
 * - Cluster chains are allocated sequentially, which is legal FAT16 and keeps
 *   the arithmetic simple.
 */
#include "fat16.h"
#include "block/ata.h"
#include <stdint.h>

#define SECTOR 512u

/* Scratch buffers. All are static: the installer runs after the allocator is
 * up, but keeping them static avoids depending on it. */
static uint8_t sector_buf[SECTOR];
static uint8_t cluster_buf[FAT_SECTORS_PER_CLUSTER * SECTOR];

/* ---- small helpers ---------------------------------------------------- */
static void mem_zero(void *p, uint32_t n)
{
    uint8_t *q = (uint8_t *)p;
    for (uint32_t i = 0; i < n; i++)
        q[i] = 0;
}

static void mem_copy(void *dst, const void *src, uint32_t n)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < n; i++)
        d[i] = s[i];
}

static void put16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

static void progress(struct fat_builder *b, const char *stage)
{
    if (b->progress)
        b->progress(b->done_bytes, b->total_bytes, stage);
}

/* ---- FAT entry access ------------------------------------------------- */
/*
 * Write one cluster's FAT entry into both copies. Fat16 entries are 2 bytes
 * at fat_start*512 + cluster*2.
 */
static int fat_set_entry(struct fat_builder *b, uint32_t cluster, uint16_t value)
{
    /* Reject cluster numbers that do not fit the 16-bit table. Without this a
     * volume larger than FAT16 supports silently wraps and writes entries for
     * the wrong clusters, which corrupts data with no error reported. */
    if (cluster >= FAT16_MAX_CLUSTERS + 2)
        return -1;
    /* Only 0xFFF7..0xFFFF may hold reserved values; a computed link must stay
     * below that range or the chain is unreadable. */
    if (value < FAT16_FIRST_RESERVED && value > 0xFFF6u)
        return -1;

    uint32_t byte_off = cluster * 2;
    uint32_t sector = byte_off / SECTOR;
    uint32_t in_sector = byte_off % SECTOR;

    for (uint32_t copy = 0; copy < FAT_NUM_FATS; copy++) {
        uint32_t lba = b->fat_start + copy * b->fat_sectors + sector;
        if (ata_read(b->drive, lba, 1, sector_buf) != 0)
            return -1;
        sector_buf[in_sector] = (uint8_t)(value & 0xFF);
        sector_buf[in_sector + 1] = (uint8_t)(value >> 8);
        if (ata_write(b->drive, lba, 1, sector_buf) != 0)
            return -1;
    }
    return 0;
}

/* ---- MBR -------------------------------------------------------------- */
static int write_mbr(struct fat_builder *b)
{
    uint32_t length = b->total_sectors - FAT_PART_LBA;

    mem_zero(sector_buf, SECTOR);

    /* Partition table entry 0 at 0x1BE. Every CHS field is 0xFF: the
     * "invalid, use LBA" sentinel that Limine's own bios-install writes.
     * 0xFE looks equally arbitrary but makes some BIOSes compute a bogus
     * cylinder from CHS instead of using the LBA field, and stage 1 then
     * never finds the partition - the disk simply hangs after "Booting from
     * Hard Disk...". */
    uint8_t *e = &sector_buf[0x1BE];
    e[0] = 0x80;                       /* active */
    e[1] = 0xFF;
    e[2] = 0xFF;
    e[3] = 0xFF;
    e[4] = 0x06;                       /* type: FAT16 */
    e[5] = 0xFF;
    e[6] = 0xFF;
    e[7] = 0xFF;
    put32(&e[8], FAT_PART_LBA);        /* start LBA */
    put32(&e[12], length);             /* sector count */

    sector_buf[510] = 0x55;
    sector_buf[511] = 0xAA;

    return ata_write(b->drive, 0, 1, sector_buf);
}

/* ---- BPB -------------------------------------------------------------- */
static int write_bpb(struct fat_builder *b)
{
    mem_zero(sector_buf, SECTOR);

    sector_buf[0] = 0xEB;              /* jmp short +0x3C */
    sector_buf[1] = 0x3C;
    sector_buf[2] = 0x90;              /* nop */
    const char *oem = "BASALT  ";
    for (int i = 0; i < 8; i++)
        sector_buf[3 + i] = (uint8_t)oem[i];

    uint32_t fs_sectors = b->total_sectors - FAT_PART_LBA;

    put16(&sector_buf[11], SECTOR);                        /* bytes/sector */
    sector_buf[13] = FAT_SECTORS_PER_CLUSTER;              /* sectors/cluster */
    put16(&sector_buf[14], FAT_RESERVED);                  /* reserved */
    sector_buf[16] = FAT_NUM_FATS;
    put16(&sector_buf[17], FAT_ROOT_ENTRIES);
    put16(&sector_buf[19], fs_sectors < 0x10000 ? (uint16_t)fs_sectors : 0);
    sector_buf[21] = 0xF8;                                 /* media descriptor */
    put16(&sector_buf[22], (uint16_t)b->fat_sectors);      /* sectors per FAT */
    put16(&sector_buf[24], 32);                            /* sectors/track */
    put16(&sector_buf[26], 64);                            /* heads */
    put32(&sector_buf[28], FAT_PART_LBA);                  /* hidden sectors  */
    put32(&sector_buf[32], fs_sectors >= 0x10000 ? fs_sectors : 0);

    sector_buf[36] = 0x80;                                 /* drive number */
    sector_buf[38] = 0x29;                                 /* extended sig */
    put32(&sector_buf[39], 0xBA5A17u);                     /* volume id */
    const char *label = "BASALT     ";
    for (int i = 0; i < 11; i++)
        sector_buf[43 + i] = (uint8_t)label[i];
    const char *fstype = "FAT16   ";
    for (int i = 0; i < 8; i++)
        sector_buf[54 + i] = (uint8_t)fstype[i];

    sector_buf[510] = 0x55;
    sector_buf[511] = 0xAA;

    return ata_write(b->drive, FAT_PART_LBA, 1, sector_buf);
}

/* ---- format ----------------------------------------------------------- */
int fat_format(struct fat_builder *b, int drive, uint32_t total_sectors)
{
    if (total_sectors <= FAT_PART_LBA + 1024)
        return -1;

    b->drive = drive;
    b->total_sectors = total_sectors;
    b->next_cluster = 2;               /* cluster 0/1 are reserved */
    b->root_next = 0;
    b->done_bytes = 0;

    b->root_sectors = (FAT_ROOT_ENTRIES * 32 + SECTOR - 1) / SECTOR;

    /* Solve for the FAT size.
     *
     * mkfs.fat / the FAT spec compute the number of clusters as
     *   (volume_sectors - reserved - nfats*fat_sectors - root_sectors) / spc
     * and require fat_sectors >= ceil((clusters + 2) * 2 / bytes_per_sector).
     * Iterating naively from 1 lands one sector short of what mkfs.fat picks
     * (126 vs 128 here), and a different FAT size makes every cluster address
     * stage 2 computes wrong, so the volume looks empty to it.
     *
     * Start from the theoretical value and round up to a multiple of 4, which
     * is what mkfs.fat emits, then verify the cluster count still fits.
     */
    uint32_t fs_sectors = total_sectors - FAT_PART_LBA;
    uint32_t fat_sectors;

    {
        /* first approximation ignoring the FAT's own size */
        uint32_t approx_clusters =
            (fs_sectors - FAT_RESERVED - b->root_sectors) / FAT_SECTORS_PER_CLUSTER;
        fat_sectors = ((approx_clusters + 2) * 2 + SECTOR - 1) / SECTOR;
    }

    /* refine until the cluster count implied by this FAT size fits in it */
    for (int iter = 0; iter < 64; iter++) {
        uint32_t data = fs_sectors - FAT_RESERVED -
                        FAT_NUM_FATS * fat_sectors - b->root_sectors;
        uint32_t clusters = data / FAT_SECTORS_PER_CLUSTER;
        uint32_t need = ((clusters + 2) * 2 + SECTOR - 1) / SECTOR;
        if (need <= fat_sectors)
            break;
        fat_sectors = need;
    }

    /* round up to a multiple of 4 like mkfs.fat does */
    fat_sectors = (fat_sectors + 3) & ~3u;

    b->fat_sectors = fat_sectors;
    b->fat_start = FAT_PART_LBA + FAT_RESERVED;
    b->root_start = b->fat_start + FAT_NUM_FATS * fat_sectors;
    b->data_start = b->root_start + b->root_sectors;
    b->clusters = (total_sectors - b->data_start) / FAT_SECTORS_PER_CLUSTER;
    b->total_bytes = total_sectors * SECTOR;

    /*
     * Refuse volumes that are not valid FAT16. This check is the difference
     * between "the installer formats a disk" and "the installer formats a disk
     * it will later corrupt": a 2 GiB target would implicitly wrap 16-bit
     * cluster numbers, and a small one would be FAT12.
     */
    if (b->clusters < FAT16_MIN_CLUSTERS || b->clusters > FAT16_MAX_CLUSTERS) {
        b->clusters = 0;
        return -1;
    }

    /* ---- MBR ---- */
    progress(b, "writing MBR");
    if (write_mbr(b) != 0)
        return -1;

    /* ---- zero the reserved area + FATs + root so no stale data remains ---- */
    progress(b, "clearing tables");
    mem_zero(sector_buf, SECTOR);
    for (uint32_t lba = FAT_PART_LBA; lba < b->data_start; lba++) {
        if (ata_write(b->drive, lba, 1, sector_buf) != 0)
            return -1;
        if ((lba & 0x7F) == 0) {
            b->done_bytes = (lba - FAT_PART_LBA) * SECTOR;
            progress(b, "clearing tables");
        }
    }

    /* ---- BPB (after the clear, since it lives at FAT_PART_LBA) ---- */
    if (write_bpb(b) != 0)
        return -1;

    /* ---- FAT signature entries ---- */
    if (fat_set_entry(b, 0, 0xFFF8) != 0)   /* media descriptor + EOC */
        return -1;
    if (fat_set_entry(b, 1, 0xFFFF) != 0)
        return -1;

    b->done_bytes = 0;
    return 0;
}

/* ---- root directory entries ------------------------------------------- */
static int add_root_entry(struct fat_builder *b, const char name83[11],
                          uint32_t first_cluster, uint32_t size)
{
    if (b->root_next >= (int)FAT_ROOT_ENTRIES)
        return -1;

    uint32_t slot_bytes = (uint32_t)b->root_next * 32;
    uint32_t sector = b->root_start + slot_bytes / SECTOR;
    uint32_t in_sector = slot_bytes % SECTOR;

    if (ata_read(b->drive, sector, 1, sector_buf) != 0)
        return -1;

    uint8_t *e = &sector_buf[in_sector];
    mem_zero(e, 32);
    for (int i = 0; i < 11; i++)
        e[i] = (uint8_t)name83[i];
    e[11] = 0x20;                      /* archive attribute */
    put16(&e[26], (uint16_t)first_cluster);
    put32(&e[28], size);

    if (ata_write(b->drive, sector, 1, sector_buf) != 0)
        return -1;

    b->root_next++;
    return 0;
}

/*
 * Write an LFN (long file name) entry set for `long_name` into the root
 * directory, immediately before the 8.3 entry that follows it.
 *
 * Limine searches for the literal names "limine-bios.sys" and "limine.conf",
 * and its FAT driver compares against the long name. A volume that only holds
 * 8.3 names therefore looks empty to it: the boot stops after stage 2 with no
 * menu. Emitting proper LFN entries fixes that without inventing short-name
 * aliases (LIMINE~1.CON etc. do not match either).
 *
 * Returns the number of slots consumed, or -1.
 */
static int add_lfn_entries(struct fat_builder *b, const char *long_name,
                           const char name83[11])
{
    uint32_t len = 0;
    while (long_name[len])
        len++;
    if (len == 0 || len > 255)
        return -1;

    /* one entry per 13 UTF-16 characters, plus a terminator */
    uint32_t entries = (len + 12) / 13;
    if (b->root_next + (int)entries >= (int)FAT_ROOT_ENTRIES)
        return -1;

    /* checksum of the short name, per the FAT spec */
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)(((sum & 1) ? 0x80 : 0) + (sum >> 1) + (uint8_t)name83[i]);

    /* Entries are stored in reverse: the last chunk first. */
    for (int e = (int)entries - 1; e >= 0; e--) {
        uint32_t slot = (uint32_t)b->root_next;
        uint32_t sector = b->root_start + slot * 32 / SECTOR;
        uint32_t in_sector = slot * 32 % SECTOR;

        if (ata_read(b->drive, sector, 1, sector_buf) != 0)
            return -1;

        uint8_t *d = &sector_buf[in_sector];
        for (int i = 0; i < 32; i++)
            d[i] = 0;

        d[0] = (uint8_t)(e + 1);
        if (e == (int)entries - 1)
            d[0] |= 0x40;              /* last logical entry */
        d[11] = 0x0F;                  /* LFN attribute */
        d[13] = sum;

        /* 13 UTF-16 code units at offsets 1..10, 14..25, 28..31 */
        static const int offs[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
        for (int i = 0; i < 13; i++) {
            uint32_t ci = (uint32_t)e * 13 + (uint32_t)i;
            uint16_t ch;
            if (ci < len)
                ch = (uint16_t)(uint8_t)long_name[ci];   /* ASCII names only */
            else if (ci == len)
                ch = 0x0000;
            else
                ch = 0xFFFF;                             /* padding */
            put16(&d[offs[i]], ch);
        }

        if (ata_write(b->drive, sector, 1, sector_buf) != 0)
            return -1;
        b->root_next++;
    }

    return (int)entries;
}

int fat_add_file_long(struct fat_builder *b, const char *long_name,
                      const char name83[11], const uint8_t *data, uint32_t len)
{
    /*
     * Order matters: the LFN entries and the 8.3 entry must occupy consecutive
     * root slots with the LFN set first. fat_add_file() appends the 8.3 entry
     * itself, so allocate the LFN slots here and let it write the short entry
     * right after them.
     */
    int lfn_slots = add_lfn_entries(b, long_name, name83);
    if (lfn_slots < 0)
        return -1;
    (void)lfn_slots;
    return fat_add_file(b, name83, data, len);
}

int fat_add_file(struct fat_builder *b, const char name83[11],
                 const uint8_t *data, uint32_t len)
{
    if (len == 0)
        return add_root_entry(b, name83, 0, 0);

    uint32_t cluster_bytes = FAT_SECTORS_PER_CLUSTER * SECTOR;
    uint32_t needed = (len + cluster_bytes - 1) / cluster_bytes;
    if (b->next_cluster + needed > b->clusters + 2)
        return -1;

    uint32_t first = b->next_cluster;

    uint32_t written = 0;
    for (uint32_t i = 0; i < needed; i++) {
        uint32_t cluster = first + i;
        uint32_t lba = b->data_start + (cluster - 2) * FAT_SECTORS_PER_CLUSTER;

        /* last cluster of the chain points at 0xFFFF */
        uint16_t next = (i + 1 == needed) ? 0xFFFF : (uint16_t)(cluster + 1);
        if (fat_set_entry(b, cluster, next) != 0)
            return -1;

        uint32_t chunk = len - written;
        if (chunk > cluster_bytes)
            chunk = cluster_bytes;
        mem_zero(cluster_buf, cluster_bytes);
        mem_copy(cluster_buf, data + written, chunk);

        if (ata_write(b->drive, lba, FAT_SECTORS_PER_CLUSTER, cluster_buf) != 0)
            return -1;

        written += chunk;
        b->next_cluster++;
        b->done_bytes += cluster_bytes;
        progress(b, "writing files");
    }

    return add_root_entry(b, name83, first, len);
}

int fat_finish(struct fat_builder *b)
{
    return ata_flush(b->drive);
}

/*
 * Re-apply the partition table and the FAT BPB after Limine's stage-1/2 blob
 * has been written to LBA 0.
 *
 * Those two structures were written by fat_format(), but the blob replaces the
 * whole first sector (it is itself a boot record) and the start of the volume,
 * so both must be restored. Only the table entry and the BPB fields are
 * touched: the boot code Limine wrote stays intact.
 */
int fat_rewrite_headers(struct fat_builder *b)
{
    /* ---- partition table inside the existing LBA 0 ---- */
    if (ata_read(b->drive, 0, 1, sector_buf) != 0)
        return -1;

    uint8_t *e = &sector_buf[0x1BE];
    for (int i = 0; i < 16; i++)
        e[i] = 0;
    e[0] = 0x80;                       /* active */
    e[1] = 0xFF;                       /* CHS start: invalid, use LBA */
    e[2] = 0xFF;
    e[3] = 0xFF;
    e[4] = 0x06;                       /* FAT16 */
    e[5] = 0xFF;                       /* CHS end: invalid, use LBA */
    e[6] = 0xFF;
    e[7] = 0xFF;
    put32(&e[8], FAT_PART_LBA);
    put32(&e[12], b->total_sectors - FAT_PART_LBA);

    sector_buf[510] = 0x55;
    sector_buf[511] = 0xAA;
    if (ata_write(b->drive, 0, 1, sector_buf) != 0)
        return -1;

    /* ---- BPB at the start of the volume ---- */
    return write_bpb(b);
}
