#ifndef KAM_WINDOWS_H
#define KAM_WINDOWS_H

/* A CD drive with the setup disc of Windows, which is a file (winiso.h). */

#include "cdrom.h"
#include "efi.h"
#include "winiso.h"

#define KAM_WIN_BLOCKS 16u /* pieces of memory */

typedef struct kam_win_drive {
    kam_boot_services_t *bs;
    kam_cdrom_t *cd; /* 0 = there is no drive, why says the reason */
    const char *why;
    kam_u32 blocks;
    void *block[KAM_WIN_BLOCKS];
} kam_win_drive_t;

/* Look at the ISO f, which is the file path on the volume host. When it is
 * a disc of Windows, make a drive with it. f must stay open. */
kam_win_kind_t kam_win_drive_open(kam_boot_services_t *bs, kam_handle_t host,
                                  const kam_char16 *path, kam_file_proto_t *f,
                                  kam_win_drive_t *d);

/* Remove the drive and free the memory. */
void kam_win_drive_close(kam_win_drive_t *d);

#endif
