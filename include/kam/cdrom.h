#ifndef KAM_CDROM_H
#define KAM_CDROM_H

/* An ISO file that the firmware sees as a CD drive, without a copy in RAM.
 * The drive is gone when the started system takes over. */

#include "blk.h"
#include "efi.h"

#define KAM_CD_SECTOR 2048u
#define KAM_CD_PIECES 8u

typedef struct kam_cdrom kam_cdrom_t;

/* Make a drive with the open file f, which lies on the volume host. The
 * caller closes f after the drive. pieces are copied, their data is not. */
kam_status_t kam_cdrom_create(kam_boot_services_t *bs, kam_handle_t host,
                              kam_file_proto_t *f, kam_u64 bytes,
                              const kam_overlay_t *pieces, kam_u32 count,
                              kam_cdrom_t **out);

/* Volume on the drive that holds the file path, or 0. */
kam_handle_t kam_cdrom_volume(const kam_cdrom_t *cd, const kam_char16 *path);

/* When a driver of the firmware does not let go, the drive stays without a
 * disc. The file and the data of the pieces are free in any case. */
void kam_cdrom_destroy(kam_cdrom_t *cd);

#endif
