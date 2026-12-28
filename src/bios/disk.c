/* KAM BIOS disk access: int 13h extensions through a buffer below 1MB. */

#include "kam/bios_addrs.h"
#include "kam/bios_call.h"

#define KAM_DISK_TRIES 3

/* Disk address packet (int 13h AH=42h). */
typedef struct kam_dap {
    kam_u8 size;
    kam_u8 zero;
    kam_u16 count;
    kam_u16 offset;
    kam_u16 segment;
    kam_u64 lba;
} kam_dap_t;

/* Result of int 13h AH=48h, first part. */
typedef struct kam_drive_info {
    kam_u16 size;
    kam_u16 flags;
    kam_u32 geometry[3];
    kam_u32 sectors[2];
    kam_u16 sector_bytes;
    kam_u16 _pad;
} kam_drive_info_t;

KAM_STATIC_ASSERT(sizeof(kam_dap_t) == 16, dap_size);
KAM_STATIC_ASSERT(sizeof(kam_drive_info_t) == 28, drive_info_size);

static void kam_int13(const kam_disk_t *d, kam_bios_regs_t *r, kam_u32 eax) {
    r->eax = eax;
    r->ebx = 0;
    r->ecx = 0;
    r->edx = d->drive;
    r->esi = KAM_DAP_BASE;
    r->edi = 0;
    d->call(r, 0x13);
}

int kam_disk_open(kam_disk_t *d, kam_bios_call_fn call, kam_u32 drive) {
    volatile kam_drive_info_t *info = (volatile kam_drive_info_t *)KAM_DAP_BASE;
    kam_bios_regs_t r;
    d->call = call;
    d->drive = drive;
    info->size = 26; /* version 1 of the result */
    info->sector_bytes = 0;
    kam_int13(d, &r, 0x4800);
    if ((r.flags & KAM_FLAG_CF) ||
        (info->sector_bytes != 512 && info->sector_bytes != 2048))
        return 1;
    d->ratio = info->sector_bytes / 512u;
    d->sectors = (info->sectors[0] | (kam_u64)info->sectors[1] << 32) *
                 d->ratio;
    /* No size, or one that cannot be: let the drive refuse what is not
     * there. */
    if (d->sectors == 0 || info->sectors[1] >> 16)
        d->sectors = (kam_u64)1 << 48;
    return 0;
}

#define KAM_INT13_READ 0x4200u
#define KAM_INT13_WRITE 0x4300u /* without verify */

/* Move count disk sectors between the drive and the buffer. A drive may
 * need a reset after an error, for example a CD that starts to spin. */
static int kam_disk_move(const kam_disk_t *d, kam_u32 what, kam_u64 lba,
                         kam_u32 count) {
    volatile kam_dap_t *dap = (volatile kam_dap_t *)KAM_DAP_BASE;
    kam_bios_regs_t r;
    int tries;
    for (tries = 0; tries < KAM_DISK_TRIES; tries++) {
        dap->size = sizeof(*dap);
        dap->zero = 0;
        dap->count = (kam_u16)count; /* the BIOS changes it on an error */
        dap->offset = 0;
        dap->segment = KAM_DISK_BUF >> 4;
        dap->lba = lba;
        kam_int13(d, &r, what);
        if (!(r.flags & KAM_FLAG_CF))
            return 0;
        kam_int13(d, &r, 0);
    }
    return 1;
}

int kam_disk_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    const kam_disk_t *d = (const kam_disk_t *)ctx;
    const kam_u8 *src = (const kam_u8 *)KAM_DISK_BUF;
    while (count > 0) {
        kam_u32 skip = (kam_u32)(lba % d->ratio);
        kam_u32 n = KAM_DISK_BUF_SECTORS - skip;
        kam_u32 i;
        if (n > count)
            n = count;
        if (kam_disk_move(d, KAM_INT13_READ, lba / d->ratio,
                          (skip + n + d->ratio - 1) / d->ratio))
            return 1;
        for (i = 0; i < n * 512u; i++)
            buf[i] = src[skip * 512u + i];
        buf += n * 512u;
        lba += n;
        count -= n;
    }
    return 0;
}

int kam_disk_write(const kam_disk_t *d, kam_u64 lba, const kam_u8 *buf) {
    kam_u8 *dst = (kam_u8 *)KAM_DISK_BUF;
    kam_u32 i;
    if (d->ratio != 1 || lba >= d->sectors)
        return 1;
    for (i = 0; i < 512u; i++)
        dst[i] = buf[i];
    return kam_disk_move(d, KAM_INT13_WRITE, lba, 1);
}
