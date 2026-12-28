#ifndef KAM_BZIMAGE_H
#define KAM_BZIMAGE_H

/* Setup header of an x86 Linux kernel (Documentation/arch/x86/boot.rst). */

#include "types.h"
#include "memmap.h"

#define KAM_BZ_SETUP_SECTS 0x1F1u
#define KAM_BZ_JUMP_LEN 0x201u /* the header ends at 0x202 + this byte */
#define KAM_BZ_MAGIC 0x202u /* "HdrS" */
#define KAM_BZ_VERSION 0x206u
#define KAM_BZ_LOADFLAGS 0x211u
#define KAM_BZ_INITRD_MAX 0x22Cu
#define KAM_BZ_ALIGNMENT 0x230u
#define KAM_BZ_RELOCATABLE 0x234u
#define KAM_BZ_XLOADFLAGS 0x236u
#define KAM_BZ_CMDLINE_SIZE 0x238u
#define KAM_BZ_PREF_ADDRESS 0x258u
#define KAM_BZ_INIT_SIZE 0x260u
#define KAM_BZ_HEAD 0x290u /* bytes a caller has to read: the most that the
                              header can have in the zero page */
#define KAM_BZ_CMDLINE_DEFAULT 2047u

#define KAM_BZ_LOADED_HIGH 1u
#define KAM_BZ_KERNEL_64 1u
#define KAM_BZ_ABOVE_4G 2u
#define KAM_BZ_ENTRY_64 0x200u /* in the 64-bit part */
#define KAM_BZ_LOW_MIN 0x100000u
#define KAM_BZ_4G 0x100000000ull

static inline kam_u32 kam_bz_u16(const kam_u8 *p) {
    return p[0] | (kam_u32)p[1] << 8;
}

static inline kam_u32 kam_bz_u32(const kam_u8 *p) {
    return kam_bz_u16(p) | kam_bz_u16(p + 2) << 16;
}

static inline int kam_bz_has_header(const kam_u8 *head) {
    const kam_u8 *m = head + KAM_BZ_MAGIC;
    return m[0] == 'H' && m[1] == 'd' && m[2] == 'r' && m[3] == 'S';
}

/* Longest command line of the kernel that starts with these KAM_BZ_HEAD
 * bytes. A kernel without the field, which is every AArch64 one, takes the
 * 2047 characters that Linux has on both architectures. */
static inline kam_u32 kam_bz_cmdline_max(const kam_u8 *head) {
    if (!kam_bz_has_header(head) || kam_bz_u16(head + KAM_BZ_VERSION) < 0x206u)
        return KAM_BZ_CMDLINE_DEFAULT;
    return kam_bz_u32(head + KAM_BZ_CMDLINE_SIZE);
}

/* What a loader without EFI has to know about a kernel file. */
typedef struct kam_bz {
    kam_u64 setup;      /* bytes before the 64-bit part */
    kam_u64 payload;    /* bytes of the 64-bit part */
    kam_u64 window;     /* memory the kernel needs from its start on */
    kam_u64 prefer;     /* the address it wants */
    kam_u64 align;      /* of any other address, 0 = it takes no other */
    kam_u64 initrd_end; /* the initrd ends here at the latest */
    int high;           /* it takes addresses above 4GB */
} kam_bz_t;

/* Version 2.12 is the first one that tells whether there is a 64-bit entry. */
static inline int kam_bz_has_entry_64(const kam_u8 *head) {
    return kam_bz_u16(head + KAM_BZ_VERSION) >= 0x20Cu &&
           (head[KAM_BZ_LOADFLAGS] & KAM_BZ_LOADED_HIGH) &&
           (kam_bz_u16(head + KAM_BZ_XLOADFLAGS) & KAM_BZ_KERNEL_64);
}

/* 0 = a kernel this loader can start, else the reason why not. */
static inline const char *kam_bz_parse(const kam_u8 *head, kam_u64 file_size,
                                       kam_bz_t *k) {
    kam_u32 sects = head[KAM_BZ_SETUP_SECTS];
    kam_u32 align = kam_bz_u32(head + KAM_BZ_ALIGNMENT);
    kam_u32 flags = kam_bz_u16(head + KAM_BZ_XLOADFLAGS);
    if (!kam_bz_has_header(head))
        return "KAM: not a Linux kernel";
    if (!kam_bz_has_entry_64(head))
        return "KAM: this kernel is not 64-bit or too old for BIOS";
    k->setup = ((kam_u64)(sects ? sects : 4) + 1) * 512;
    k->window = kam_bz_u32(head + KAM_BZ_INIT_SIZE);
    k->prefer = kam_bz_u32(head + KAM_BZ_PREF_ADDRESS) |
                (kam_u64)kam_bz_u32(head + KAM_BZ_PREF_ADDRESS + 4) << 32;
    k->align = head[KAM_BZ_RELOCATABLE] ? align : 0;
    k->high = (flags & KAM_BZ_ABOVE_4G) != 0;
    k->initrd_end = k->high ? ~(kam_u64)0
                            : (kam_u64)kam_bz_u32(head + KAM_BZ_INITRD_MAX) + 1;
    if (file_size <= k->setup + KAM_BZ_ENTRY_64)
        return "KAM: the kernel file is damaged";
    k->payload = file_size - k->setup;
    if (k->payload > k->window || (align & (align - 1)) != 0)
        return "KAM: the kernel file is damaged";
    return 0;
}

/* Where the 64-bit part goes: the address the kernel wants, else the lowest
 * free one above it, because a kernel below it moves up by itself. RAM from
 * end on is taken. 0 = there is no place. */
static inline kam_u64 kam_bz_place(const kam_memmap_t *map, const kam_bz_t *k,
                                   kam_u64 end) {
    if (!k->high && end > KAM_BZ_4G)
        end = KAM_BZ_4G;
    if (k->prefer >= KAM_BZ_LOW_MIN && k->prefer < end &&
        k->window <= end - k->prefer &&
        kam_memmap_holds(map, k->prefer, k->window, KAM_MEM_FREE))
        return k->prefer;
    if (k->align == 0)
        return 0;
    return kam_memmap_low(map, k->window, k->align,
                          k->prefer > KAM_BZ_LOW_MIN ? k->prefer
                                                     : KAM_BZ_LOW_MIN,
                          end);
}

#endif
