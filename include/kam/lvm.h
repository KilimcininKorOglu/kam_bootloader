#ifndef KAM_LVM_H
#define KAM_LVM_H

/* Logical volumes of Linux (LVM2), read-only: linear and striped ones. A
 * volume of another kind, or with a part on a disk that is not there, is
 * left out. No allocation. */

#include "types.h"
#include "blk.h"

#define KAM_PVS_MAX 16u     /* physical volumes on all disks */
#define KAM_LV_SEGS 128u    /* of one logical volume */
#define KAM_LV_STRIPES 8u
#define KAM_LVM_ID 32u      /* characters of a UUID without the '-' */

/* A physical volume: a disk or partition, or something above one. */
typedef struct kam_pv {
    kam_disk_read_fn read;
    kam_disk_place_fn place;
    void *ctx;
    kam_u64 start; /* sectors */
    kam_u64 count;
    char id[KAM_LVM_ID];
    char group[KAM_LVM_ID]; /* the volume group */
    kam_u64 seqno;          /* the highest number has the newest text */
    kam_u64 area;           /* metadata area, byte address. 0 = no text */
    kam_u64 area_bytes;
    kam_u64 text; /* in the area */
    kam_u64 text_bytes;
} kam_pv_t;

typedef struct kam_pvs {
    kam_pv_t pv[KAM_PVS_MAX];
    kam_u32 count;
} kam_pvs_t;

typedef struct kam_lv_seg {
    kam_u64 start; /* sectors in the logical volume */
    kam_u64 count;
    kam_u64 stripe_size; /* sectors */
    kam_u32 stripes;
    kam_u32 pv[KAM_LV_STRIPES];
    kam_u64 at[KAM_LV_STRIPES]; /* sectors in the physical volume */
} kam_lv_seg_t;

typedef struct kam_lv {
    const kam_pvs_t *pvs;
    char id[KAM_LVM_ID];
    kam_u64 sectors;
    kam_u32 segs;
    kam_lv_seg_t seg[KAM_LV_SEGS];
} kam_lv_t;

/* Add b to the list when it is a physical volume. 1 = it is one. */
int kam_pv_add(kam_pvs_t *pvs, kam_blk_t *b);

typedef enum kam_lv_status {
    KAM_LV_OK,
    KAM_LV_SKIP, /* there is one, but not for this reader */
    KAM_LV_END
} kam_lv_status_t;

/* The logical volume with this number in the group of physical volume pv.
 * Each group has its volumes under one pv only. work is any memory. */
kam_lv_status_t kam_lv_get(const kam_pvs_t *pvs, kam_u32 pv, kam_u32 number,
                           kam_blk_t *work, kam_lv_t *out);

/* b becomes the logical volume, which must stay in memory. */
void kam_lv_blk(kam_blk_t *b, kam_lv_t *lv);

/* The checksum of LVM over n more bytes. */
#define KAM_LVM_CRC_START 0xF597A6CFu
kam_u32 kam_lvm_crc(kam_u32 crc, const kam_u8 *p, kam_usize n);

#endif
