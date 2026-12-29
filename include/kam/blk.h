#ifndef KAM_BLK_H
#define KAM_BLK_H

/* A disk or partition that is read by byte address, with a small cache for
 * the metadata of a file system. No allocation. */

#include "types.h"

#define KAM_SECTOR 512u
#define KAM_BLK_PAGE 4096u
#define KAM_BLK_PAGES 8u

/* Bytes that a device shows in place of its own. */
typedef struct kam_overlay {
    kam_u64 at;
    kam_u64 bytes;
    const kam_u8 *data;
} kam_overlay_t;

/* Read count 512-byte sectors. 0 = ok. */
typedef int (*kam_disk_read_fn)(void *ctx, kam_u64 lba, kam_u32 count,
                                kam_u8 *buf);

/* Change a sector number of a device that lies on another one into the number
 * on the disk below, for a write in place. 0 = ok. */
typedef int (*kam_disk_place_fn)(void *ctx, kam_u64 *lba);

typedef struct kam_blk {
    kam_disk_read_fn read;
    kam_disk_place_fn place; /* 0 = the numbers are those of the disk */
    void *ctx;
    kam_u64 start; /* first sector on the disk */
    kam_u64 bytes; /* size, a multiple of the sector size */
    kam_u64 page[KAM_BLK_PAGES]; /* number + 1 of the cached page, 0 = none */
    kam_u32 next;                /* page to replace */
    kam_u8 data[KAM_BLK_PAGES][KAM_BLK_PAGE];
} kam_blk_t;

void kam_blk_init(kam_blk_t *b, kam_disk_read_fn read, void *ctx,
                  kam_u64 start, kam_u64 sectors);

/* Copy n bytes from the byte address at. 0 = ok. An address outside of the
 * device is an error, so callers may pass what they found on the disk. */
int kam_blk_read(kam_blk_t *b, kam_u64 at, void *dst, kam_u64 n);

static inline kam_u32 kam_le16(const kam_u8 *p) {
    return (kam_u32)p[0] | ((kam_u32)p[1] << 8);
}

static inline kam_u32 kam_le32(const kam_u8 *p) {
    return kam_le16(p) | (kam_le16(p + 2) << 16);
}

static inline kam_u32 kam_be16(const kam_u8 *p) {
    return ((kam_u32)p[0] << 8) | (kam_u32)p[1];
}

static inline kam_u32 kam_be32(const kam_u8 *p) {
    return (kam_be16(p) << 16) | kam_be16(p + 2);
}

static inline kam_u64 kam_be64(const kam_u8 *p) {
    return ((kam_u64)kam_be32(p) << 32) | kam_be32(p + 4);
}

static inline kam_u64 kam_le64(const kam_u8 *p) {
    return kam_le32(p) | ((kam_u64)kam_le32(p + 4) << 32);
}

#endif
