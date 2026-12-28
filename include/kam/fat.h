#ifndef KAM_FAT_H
#define KAM_FAT_H

/* Read-only FAT16 / FAT32 reader for the BIOS path (UEFI firmware brings
 * its own). No allocation. A disk is untrusted input: every cluster number
 * is checked and every chain walk has a bound. */

#include "types.h"
#include "efi.h" /* kam_char16 */

#define KAM_FAT_SECTOR 512u
#define KAM_FAT_NAME_MAX 260u /* 20 long-name records of 13 characters */

typedef enum kam_fat_status {
    KAM_FAT_OK,
    KAM_FAT_MISSING, /* no such file */
    KAM_FAT_BROKEN   /* read error, or structures that cannot be right */
} kam_fat_status_t;

/* Read count 512-byte sectors. 0 = ok. */
typedef int (*kam_disk_read_fn)(void *ctx, kam_u64 lba, kam_u32 count,
                                kam_u8 *buf);

typedef struct kam_fat {
    kam_disk_read_fn read;
    void *ctx;
    kam_u64 fat_lba;
    kam_u64 root_lba; /* FAT16: fixed root directory */
    kam_u64 data_lba;
    kam_u32 root_sectors;
    kam_u32 root_cluster; /* FAT32 */
    kam_u32 cluster_sectors;
    kam_u32 clusters;
    kam_u32 entry_bytes; /* of one FAT entry: 2 or 4 */
    kam_u64 table_lba;   /* FAT sector in table[] */
    kam_u8 table[KAM_FAT_SECTOR];
    kam_u8 dir[KAM_FAT_SECTOR];
    kam_char16 name[KAM_FAT_NAME_MAX + 1];
} kam_fat_t;

typedef struct kam_fat_file {
    kam_u32 cluster; /* 0 as a directory: the root */
    kam_u32 size;
    int is_dir;
} kam_fat_file_t;

/* Open the volume that starts at lba. */
kam_fat_status_t kam_fat_mount(kam_fat_t *f, kam_disk_read_fn read, void *ctx,
                               kam_u64 lba);

/* Find a file by its path ('\' separators, ASCII case ignored). */
kam_fat_status_t kam_fat_find(kam_fat_t *f, const kam_char16 *path,
                              kam_fat_file_t *out);

/* Read a whole file. dst has room for the size rounded up to a sector. */
kam_fat_status_t kam_fat_read(kam_fat_t *f, const kam_fat_file_t *file,
                              kam_u8 *dst);

#endif
