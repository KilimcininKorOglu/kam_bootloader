#ifndef KAM_GRUBCFG_H
#define KAM_GRUBCFG_H

/* The boot entries of a Linux ISO. Distributions put a file
 * /boot/grub/loopback.cfg on their ISOs, for a start of the kernel while the
 * ISO is a file on a disk. It is written in the script language of GRUB:
 * this reader knows the part of the language that such files use, and skips
 * the rest. The content is hostile input. */

#include "types.h"
#include "entries.h"
#include "fs.h"

typedef struct kam_iso_src {
    kam_fs_t *iso;
    const char *path;     /* of the ISO, as Linux sees it on its volume */
    const char *uuid;     /* of that volume, "" = not known */
    const char *platform; /* "efi" or "pc" */
    const char *cpu;      /* "x86_64" or "arm64" */
} kam_iso_src_t;

/* Add the Linux entries to an empty list. An entry that does not tell its
 * system where the ISO is cannot work and is left out. Returns the entry
 * that the ISO wants as the default, or KAM_MENU_STAY (menu.h) when there is
 * none at all. */
kam_usize kam_grubcfg_read(const kam_iso_src_t *src, kam_list_t *list);

/* 1 = a system on the ISO can get this path on its command line. */
int kam_grubcfg_path_ok(const char *path);

#endif
