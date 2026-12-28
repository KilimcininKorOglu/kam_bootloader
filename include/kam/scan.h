#ifndef KAM_SCAN_H
#define KAM_SCAN_H

/* Volume scan: add bootable files to the entry list.
 * Per volume: KERNEL.ELF first, then every other *.EFI for chainloading,
 * then *.ISO probes. */

#include "efi.h"
#include "entries.h"

#define KAM_SCAN_DEPTH 4

/* Open the volume behind a device handle. */
kam_status_t kam_fs_open_volume(kam_boot_services_t *bs, kam_handle_t dev,
                                kam_file_proto_t **root_out);

/* Scan every SimpleFileSystem volume, own_dev first (vol 0). Skips files
 * that the list has already, and own_path: the device path of the running
 * loader, may be 0. */
void kam_scan_all(kam_boot_services_t *bs, kam_handle_t own_dev,
                  const kam_u8 *own_path, kam_list_t *list);

#endif
