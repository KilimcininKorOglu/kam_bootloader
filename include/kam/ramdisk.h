#ifndef KAM_RAMDISK_H
#define KAM_RAMDISK_H

/* A disc image in memory that the firmware sees as a CD drive. */

#include "efi.h"

typedef struct kam_ramdisk_proto kam_ramdisk_proto_t;

typedef struct kam_ramdisk {
    kam_ramdisk_proto_t *proto;
    kam_u64 base;
    kam_usize pages;
    kam_u8 *path; /* device path of the drive */
} kam_ramdisk_t;

/* Copy size bytes of f into memory and register them as a CD drive.
 * KAM_EFI_UNSUPPORTED: this firmware has no RAM disk support.
 * KAM_EFI_OUT_OF_RESOURCES: not enough free memory. */
kam_status_t kam_ramdisk_create(kam_boot_services_t *bs, kam_file_proto_t *f,
                                kam_u64 size, kam_ramdisk_t *rd);

/* Volume below the device path drive that holds the file path, or 0. */
kam_handle_t kam_drive_volume(kam_boot_services_t *bs, const kam_u8 *drive,
                              const kam_char16 *path);

/* The same for the drive of rd. */
kam_handle_t kam_ramdisk_volume(kam_boot_services_t *bs,
                                const kam_ramdisk_t *rd,
                                const kam_char16 *path);

/* Remove the drive and free its memory. */
void kam_ramdisk_destroy(kam_boot_services_t *bs, kam_ramdisk_t *rd);

#endif
