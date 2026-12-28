#ifndef KAM_FSDRIVER_H
#define KAM_FSDRIVER_H

/* Firmware reads FAT only. This driver gives every other volume that KAM
 * can read a SimpleFileSystem protocol, so that LoadImage and the rest of
 * the loader open its files like those on the ESP. Read-only. */

#include "efi.h"

void kam_fsdrv_install(kam_boot_services_t *bs);

/* Before the loader returns: the firmware then frees the code behind the
 * protocols. */
void kam_fsdrv_remove(kam_boot_services_t *bs);

/* 1 = the files on dev come from this driver. */
int kam_fsdrv_owns(kam_boot_services_t *bs, kam_handle_t dev);

/* The volume with this UUID or label, on any disk. 0 = none. */
kam_handle_t kam_fsdrv_find(kam_boot_services_t *bs, const char *want);

/* The next directory of the volume that may hold a Linux system, see
 * kam_fs_system. 0 = no more. */
int kam_fsdrv_system(kam_boot_services_t *bs, kam_handle_t dev, kam_u64 *pos,
                     char *path, kam_usize cap);

#endif
