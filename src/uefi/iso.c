/* KAM ISO9660 + El Torito probe. Every offset inside a sector is checked;
 * a sector the caller cannot read fails the image. */

#include "kam/iso.h"

#define KAM_ISO_PVD_LBA 16u
#define KAM_ISO_BOOT_LBA 17u
#define KAM_ISO_ROOT_RECORD 156u
#define KAM_ISO_DIR_SECTORS 64u /* sanity cap on the root directory */

/* Directory record (ECMA-119 9.1): the fixed part is 33 bytes, the name
 * follows it. The shortest record has a one-byte name. */
#define KAM_REC_EXTENT 2u
#define KAM_REC_SIZE 10u
#define KAM_REC_FLAGS 25u
#define KAM_REC_NAME_LEN 32u
#define KAM_REC_NAME 33u
#define KAM_REC_MIN 34u
#define KAM_REC_FLAG_DIR 2u

static kam_u8 kam_iso_buf[KAM_ISO_SECTOR];

static kam_u16 kam_rd16(const kam_u8 *p) {
    return (kam_u16)((kam_u16)p[0] | ((kam_u16)p[1] << 8));
}

static kam_u32 kam_rd32(const kam_u8 *p) {
    return (kam_u32)p[0] | ((kam_u32)p[1] << 8) | ((kam_u32)p[2] << 16) |
           ((kam_u32)p[3] << 24);
}

static int kam_mem_eq(const kam_u8 *a, const char *b, kam_usize n) {
    kam_usize i;
    for (i = 0; i < n; i++) {
        if (a[i] != (kam_u8)b[i])
            return 0;
    }
    return 1;
}

/* Print a file name without its ";1" version suffix. */
static void kam_iso_put_name(const kam_iso_io_t *io, const kam_u8 *name,
                             kam_u8 len) {
    kam_u8 i;
    io->puts("ISO file: ");
    for (i = 0; i < len && name[i] != ';'; i++)
        io->putc(name[i] >= 32 && name[i] < 127 ? (char)name[i] : '?');
    io->puts("\n");
}

/* Records never cross a sector boundary; a zero length pads to the end.
 * 0 = ok. */
static int kam_iso_dir_sector(const kam_iso_io_t *io, const kam_u8 *sec,
                              kam_u32 used) {
    kam_u32 pos = 0;
    while (pos < used && sec[pos] != 0) {
        const kam_u8 *r = sec + pos;
        kam_u8 len = r[0];
        if (len < KAM_REC_MIN || len > used - pos)
            return 1;
        if ((kam_u32)KAM_REC_NAME + r[KAM_REC_NAME_LEN] > len)
            return 1;
        if (!(r[KAM_REC_FLAGS] & KAM_REC_FLAG_DIR))
            kam_iso_put_name(io, r + KAM_REC_NAME, r[KAM_REC_NAME_LEN]);
        pos += len;
    }
    return 0;
}

static int kam_iso_root_dir(const kam_iso_io_t *io, kam_u32 lba,
                            kam_u32 size) {
    kam_u32 i;
    for (i = 0; i < KAM_ISO_DIR_SECTORS && size > 0; i++) {
        kam_u32 used = size < KAM_ISO_SECTOR ? size : KAM_ISO_SECTOR;
        if (lba > 0xFFFFFFFFu - i || io->read(io->ctx, lba + i, kam_iso_buf))
            return 1;
        if (kam_iso_dir_sector(io, kam_iso_buf, used))
            return 1;
        size -= used;
    }
    return 0;
}

static int kam_iso_volume(const kam_iso_io_t *io) {
    const kam_u8 *root = kam_iso_buf + KAM_ISO_ROOT_RECORD;
    if (io->read(io->ctx, KAM_ISO_PVD_LBA, kam_iso_buf))
        return 1;
    if (kam_iso_buf[0] != 1 || !kam_mem_eq(kam_iso_buf + 1, "CD001", 5))
        return 1;
    if (kam_rd16(kam_iso_buf + 128) != KAM_ISO_SECTOR)
        return 1;
    io->puts("ISO: PVD ok\n");
    return kam_iso_root_dir(io, kam_rd32(root + KAM_REC_EXTENT),
                            kam_rd32(root + KAM_REC_SIZE));
}

/* Validation entry: header id 1, words sum to zero, key 0xAA55. The
 * platform is 0 for x86 or 0xEF for UEFI-only media. */
static int kam_iso_catalog_ok(const kam_u8 *cat) {
    kam_u32 sum = 0;
    kam_u32 i;
    for (i = 0; i < 32; i += 2)
        sum += kam_rd16(cat + i);
    return cat[0] == 1 && (cat[1] == 0 || cat[1] == 0xEF) &&
           (sum & 0xFFFFu) == 0 && kam_rd16(cat + 30) == 0xAA55u;
}

static int kam_iso_boot_entry(const kam_iso_io_t *io, const kam_u8 *e) {
    kam_u32 lba = kam_rd32(e + 8);
    if (e[0] != 0x88)
        return 1;
    io->puts("ISO: bootable, media ");
    io->putu(e[1]);
    io->puts(" sectors ");
    io->putu(kam_rd16(e + 6));
    io->puts(" at ");
    io->putu(lba);
    io->puts("\n");
    return io->read(io->ctx, lba, kam_iso_buf);
}

static int kam_iso_el_torito(const kam_iso_io_t *io) {
    kam_u32 lba;
    if (io->read(io->ctx, KAM_ISO_BOOT_LBA, kam_iso_buf))
        return 1;
    if (kam_iso_buf[0] != 0 || !kam_mem_eq(kam_iso_buf + 1, "CD001", 5) ||
        !kam_mem_eq(kam_iso_buf + 7, "EL TORITO SPECIFICATION", 23))
        return 1;
    lba = kam_rd32(kam_iso_buf + 71);
    io->puts("ISO: El Torito catalog at ");
    io->putu(lba);
    io->puts("\n");
    if (io->read(io->ctx, lba, kam_iso_buf) ||
        !kam_iso_catalog_ok(kam_iso_buf))
        return 1;
    return kam_iso_boot_entry(io, kam_iso_buf + 32);
}

int kam_iso_boot_report(const kam_iso_io_t *io) {
    if (kam_iso_volume(io) || kam_iso_el_torito(io))
        return 1;
    io->puts("KAM-ISO-OK\n");
    return 0;
}
