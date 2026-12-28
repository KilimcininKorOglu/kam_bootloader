#ifndef KAM_BZIMAGE_H
#define KAM_BZIMAGE_H

/* Setup header of an x86 Linux kernel (Documentation/arch/x86/boot.rst). */

#include "types.h"

#define KAM_BZ_MAGIC 0x202u /* "HdrS" */
#define KAM_BZ_VERSION 0x206u
#define KAM_BZ_CMDLINE_SIZE 0x238u
#define KAM_BZ_HEAD 0x23Cu /* bytes a caller has to read */
#define KAM_BZ_CMDLINE_DEFAULT 2047u

/* Longest command line of the kernel that starts with these KAM_BZ_HEAD
 * bytes. A kernel without the field, which is every AArch64 one, takes the
 * 2047 characters that Linux has on both architectures. */
static inline kam_u32 kam_bz_cmdline_max(const kam_u8 *head) {
    const kam_u8 *m = head + KAM_BZ_MAGIC;
    const kam_u8 *s = head + KAM_BZ_CMDLINE_SIZE;
    if (m[0] != 'H' || m[1] != 'd' || m[2] != 'r' || m[3] != 'S' ||
        ((kam_u32)head[KAM_BZ_VERSION + 1] << 8 | head[KAM_BZ_VERSION]) <
            0x0206u)
        return KAM_BZ_CMDLINE_DEFAULT;
    return (kam_u32)s[0] | ((kam_u32)s[1] << 8) | ((kam_u32)s[2] << 16) |
           ((kam_u32)s[3] << 24);
}

#endif
