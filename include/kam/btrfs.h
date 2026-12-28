#ifndef KAM_BTRFS_H
#define KAM_BTRFS_H

/* Volumes of btrfs on more than one disk. The members have to be known
 * before the first of them is mounted: add every partition, then mount. A
 * volume on one disk needs none of this. */

#include "fs.h"

#define KAM_BTRFS_DEVS 16u

typedef struct kam_btrfs_dev {
    kam_disk_read_fn read;
    void *ctx;
    kam_u64 start; /* sectors */
    kam_u64 sectors;
    kam_u64 id;
    kam_u64 generation; /* the highest one has seen the last change */
    kam_u8 fsid[16];
} kam_btrfs_dev_t;

/* Add b when it is a member of a volume with others. 1 = it is one. */
int kam_btrfs_add(kam_blk_t *b);

/* The member added last: its ctx has to stay valid. */
kam_btrfs_dev_t *kam_btrfs_last(void);

/* Forget all members. */
void kam_btrfs_reset(void);

#endif
