/* Basalt - tiny in-memory virtual filesystem (M5.3).
 *
 * Deliberately minimal: a flat namespace of read-only entries, enough for the
 * file manager and the text viewer to have something real to display while
 * FAT16 support is still pending. When a block device FS arrives it registers
 * through the same table, so the apps do not change.
 */
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define VFS_MAX_ENTRIES 24
#define VFS_MAX_NAME    32

struct vfs_entry {
    char name[VFS_MAX_NAME];
    const char *content;    /* NUL-terminated text; NULL for directories */
    uint32_t size;
    int is_dir;
};

/* Populate the built-in entries (/etc/version, /proc/meminfo, ...). */
void vfs_init(void);

int vfs_count(void);
const struct vfs_entry *vfs_get(int i);

/* Find by exact name; returns an index or -1. */
int vfs_find(const char *name);

/* Total bytes held by all file entries. */
uint32_t vfs_total_bytes(void);

#ifdef __cplusplus
}
#endif
