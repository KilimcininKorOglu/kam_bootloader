#ifndef KAM_SCAN_H
#define KAM_SCAN_H

/* Volume scan: add bootable files to the entry list. First the entries that
 * Linux systems write (bls.h) of all volumes, those on our own disk before
 * the others. Then per volume: KERNEL.ELF, every other *.EFI for
 * chainloading and *.ISO probes. */

#include "efi.h"
#include "entries.h"
#include "bls.h"

#define KAM_SCAN_DEPTH 4

/* EFI_FILE_INFO */
#define KAM_INFO_ATTR_OFF 72u
#define KAM_INFO_NAME_OFF 80u
#define KAM_INFO_NAME_MAX 256u /* longest FAT name + terminator */
#define KAM_INFO_BYTES (KAM_INFO_NAME_OFF + KAM_INFO_NAME_MAX * 2)
#define KAM_ATTR_DIR 0x10u

/* Add the Linux entries below the directory system ("" = the root). */
void kam_bls_volume(kam_file_proto_t *root, const char *system,
                    kam_bls_src_t *src);

typedef enum kam_uki_kind {
    KAM_UKI_NONE, /* another kind of program, or unreadable */
    KAM_UKI_OK,
    KAM_UKI_LONG /* its command line does not fit */
} kam_uki_kind_t;

/* Is the file a kernel with its command line inside, wherever it lies? Then
 * line gets that command line. cap: bytes with the terminator. */
kam_uki_kind_t kam_uki_cmdline(kam_file_proto_t *root, const kam_char16 *path,
                               char *line, kam_usize cap);

/* Open the volume behind a device handle. */
kam_status_t kam_fs_open_volume(kam_boot_services_t *bs, kam_handle_t dev,
                                kam_file_proto_t **root_out);

/* Scan every SimpleFileSystem volume, own_dev first (vol 0). Skips files
 * that the list has already, and own_path: the device path of the running
 * loader, may be 0. */
void kam_scan_all(kam_boot_services_t *bs, kam_handle_t own_dev,
                  const kam_u8 *own_path, kam_list_t *list);

#endif
