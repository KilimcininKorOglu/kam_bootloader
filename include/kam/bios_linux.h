#ifndef KAM_BIOS_LINUX_H
#define KAM_BIOS_LINUX_H

/* Start a Linux kernel without EFI, by the 64-bit boot protocol of
 * Documentation/arch/x86/boot.rst. */

#include "entries.h"
#include "fs.h"
#include "memmap.h"

typedef struct kam_linux_boot {
    const kam_memmap_t *map;
    kam_u64 top;             /* free RAM ends here */
    kam_fs_t *fs;
    const kam_char16 *path;
    const kam_char16 *initrd; /* list of paths, "" = none */
    const char *cmdline;
    kam_u8 row;              /* of the cursor on the text screen */
} kam_linux_boot_t;

/* Only returns when the kernel cannot start, with the reason. */
const char *kam_bios_linux(const kam_linux_boot_t *b);

#endif
