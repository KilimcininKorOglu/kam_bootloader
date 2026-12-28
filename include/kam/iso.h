#ifndef KAM_ISO_H
#define KAM_ISO_H

/* Read-only ISO9660 (ECMA-119) + El Torito probe. Reads one sector at a
 * time through the caller, so the image size does not matter. Lists the
 * files of the root directory and describes the boot entry. */

#include "types.h"

#define KAM_ISO_SECTOR 2048u

typedef struct kam_iso_io {
    /* Read sector lba into out (KAM_ISO_SECTOR bytes). 0 = ok. */
    int (*read)(void *ctx, kam_u32 lba, kam_u8 *out);
    void *ctx;
    void (*puts)(const char *s);
    void (*putc)(char c);
    void (*putu)(kam_u64 v);
} kam_iso_io_t;

/* 0 = readable volume with a bootable El Torito entry. */
int kam_iso_boot_report(const kam_iso_io_t *io);

#endif
