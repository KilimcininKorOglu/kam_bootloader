#ifndef KAM_BIOS_CALL_H
#define KAM_BIOS_CALL_H

/* BIOS services for the 64-bit payload. stage2.asm goes back to real mode
 * for the length of one interrupt call. Segment registers are 0, so a
 * pointer passed to the BIOS must be below 64KB. */

#include "types.h"

typedef struct kam_bios_regs {
    kam_u32 eax, ebx, ecx, edx, esi, edi;
    kam_u32 flags; /* out */
} kam_bios_regs_t;

KAM_STATIC_ASSERT(sizeof(kam_bios_regs_t) == 28, bios_regs_size);

#define KAM_FLAG_CF 0x01u
#define KAM_FLAG_ZF 0x40u

typedef void (*kam_bios_call_fn)(kam_bios_regs_t *regs, kam_u32 interrupt);

/* The drive the BIOS booted from. */
typedef struct kam_disk {
    kam_bios_call_fn call;
    kam_u32 drive;
    kam_u32 ratio; /* 512-byte sectors per disk sector: 1, or 4 on a CD */
    kam_u64 sectors; /* size in 512-byte sectors */
} kam_disk_t;

/* 0 = ok. */
int kam_disk_open(kam_disk_t *d, kam_bios_call_fn call, kam_u32 drive);

/* kam_disk_read_fn: ctx is a kam_disk_t, lba counts 512-byte sectors. */
int kam_disk_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf);

/* Write one sector of 512 bytes. 0 = ok. Refused when the sectors of the
 * drive are larger. */
int kam_disk_write(const kam_disk_t *d, kam_u64 lba, const kam_u8 *buf);

#endif
