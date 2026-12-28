#ifndef KAM_ISOLIVE_H
#define KAM_ISOLIVE_H

/* Start a Linux live system from an ISO that stays a file on a disk. The
 * kernel and the initrd come out of the ISO, the system then finds the file
 * again by itself. Shared by the UEFI and the BIOS path. */

#include "grubcfg.h"

/* The volume with the ISO, as the live system will see it. */
typedef struct kam_iso_host {
    char uuid[KAM_FS_ID];
    char path[KAM_FS_PATH]; /* of the ISO */
} kam_iso_host_t;

/* Fill h for the file path. fs = 0: a volume that only the firmware reads.
 * Returns 0, or why Linux could not find the file. */
const char *kam_iso_place(kam_fs_t *fs, const kam_char16 *path,
                          kam_iso_host_t *h);

/* A file as a disk. */
typedef struct kam_loop {
    kam_fs_t *fs;
    kam_node_t file;
} kam_loop_t;

void kam_loop_blk(kam_blk_t *b, kam_loop_t *l);

/* Read the entries of the ISO into an empty menu. Returns the entry for the
 * countdown, or KAM_MENU_STAY when the ISO has none. */
kam_usize kam_iso_entries(kam_fs_t *iso, const kam_iso_host_t *h,
                          const char *platform, kam_list_t *list);

#define KAM_ISO_NO_MENU "KAM: the ISO has no menu for a start from a file"

#endif
