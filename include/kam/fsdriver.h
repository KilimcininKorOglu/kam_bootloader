#ifndef KAM_FSDRIVER_H
#define KAM_FSDRIVER_H

/* Firmware reads FAT only. This driver gives every other volume that KAM
 * can read a SimpleFileSystem protocol, so that LoadImage and the rest of
 * the loader open its files like those on the ESP. Read-only. */

#include "efi.h"
#include "fs.h"
#include "isolive.h"
#include "luks.h"

void kam_fsdrv_install(kam_boot_services_t *bs);

/* Before the loader returns: the firmware then frees the code behind the
 * protocols. */
void kam_fsdrv_remove(kam_boot_services_t *bs);

/* The encrypted disks that kam_fsdrv_install found, 0 = no more. After one
 * of them is open, remove the driver and install it again. */
kam_luks_t *kam_fsdrv_crypt(kam_u32 number);

/* Call it before the first disk is opened: the keys go away when a kernel
 * takes over the computer. 0 = that is not possible, so open none. */
int kam_fsdrv_guard(kam_boot_services_t *bs);

/* Forget the keys now. */
void kam_fsdrv_wipe(void);

/* The same, before the loader returns. */
void kam_fsdrv_unguard(kam_boot_services_t *bs);

/* 1 = the files on dev come from this driver. */
int kam_fsdrv_owns(kam_boot_services_t *bs, kam_handle_t dev);

/* 1 = dev is on an encrypted disk that KAM.INI names. */
int kam_fsdrv_home(kam_handle_t dev);

/* Where Linux finds the file path on dev. Returns 0 or the reason why it
 * would not. */
const char *kam_fsdrv_place(kam_boot_services_t *bs, kam_handle_t dev,
                            const kam_char16 *path, kam_iso_host_t *h);

/* Show the ISO in the open file f, which lies on the volume host, as a
 * volume of its own. *dev is its handle. The driver closes f. 0 = it is no
 * ISO9660 image. One ISO at a time. */
kam_fs_t *kam_fsdrv_iso(kam_boot_services_t *bs, kam_handle_t host,
                        kam_file_proto_t *f, kam_handle_t *dev);
void kam_fsdrv_iso_close(kam_boot_services_t *bs);

/* Read sectors of an open file, for kam_blk_init. */
int kam_file_sectors(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf);
kam_u64 kam_file_bytes(kam_file_proto_t *f);

/* 1 = NTFS or exFAT, which Windows can read. FAT is not possible: its driver in
 * the firmware locks itself while it reads the volume on the CD drive, and the
 * drive would need this driver for the file. */
int kam_fsdrv_windows(kam_boot_services_t *bs, kam_handle_t dev);

/* The volume with this UUID or label, on any disk. 0 = none. */
kam_handle_t kam_fsdrv_find(kam_boot_services_t *bs, const char *want);

/* The next directory of the volume that may hold a Linux system, see
 * kam_fs_system. 0 = no more. */
int kam_fsdrv_system(kam_boot_services_t *bs, kam_handle_t dev, kam_u64 *pos,
                     char *path, kam_usize cap);

#endif
