/* KAM CD drive: Block I/O on top of an open file. The firmware finds the
 * El Torito partitions on it as it does on a real CD. */

#include "kam/cdrom.h"
#include "kam/devpath.h"
#include "kam/ramdisk.h" /* kam_drive_volume */

#define KAM_CD_CHUNK (8u << 20) /* some firmware fails on larger reads */
#define KAM_CD_NODE 20u         /* device path node, bytes */

/* The protocol comes first: the firmware hands its pointer back. */
struct kam_cdrom {
    kam_block_io_t bio;
    kam_block_media_t media;
    kam_boot_services_t *bs;
    kam_handle_t dev;
    kam_u8 *path;
    kam_file_proto_t *file;
    kam_u64 bytes; /* of the file */
    kam_u32 pieces;
    kam_overlay_t piece[KAM_CD_PIECES];
};

static kam_status_t kam_cd_file(const kam_cdrom_t *cd, kam_u64 at,
                                kam_u8 *dst, kam_u64 n) {
    kam_status_t s = cd->file->setpos(cd->file, at);
    while (!KAM_EFI_ERROR(s) && n > 0) {
        kam_usize got = (kam_usize)(n < KAM_CD_CHUNK ? n : KAM_CD_CHUNK);
        s = cd->file->read(cd->file, &got, dst);
        if (!KAM_EFI_ERROR(s) && got == 0)
            return KAM_EFI_DEVICE_ERROR;
        dst += got;
        n -= got;
    }
    return s;
}

/* The part of p that lies in the n bytes from at on. */
static void kam_cd_lay_over(const kam_overlay_t *p, kam_u64 at, kam_u8 *dst,
                            kam_u64 n) {
    kam_u64 i = p->at > at ? p->at - at : 0;
    for (; i < n && at + i < p->at + p->bytes; i++)
        dst[i] = p->data[at + i - p->at];
}

static kam_status_t kam_cd_read(kam_block_io_t *self, kam_u32 media,
                                kam_u64 lba, kam_usize size, void *buf) {
    const kam_cdrom_t *cd = (const kam_cdrom_t *)self;
    kam_u64 count = size / KAM_CD_SECTOR;
    kam_status_t s;
    kam_u32 i;
    if (!cd->file)
        return KAM_EFI_DEVICE_ERROR;
    if (media != cd->media.id)
        return KAM_EFI_MEDIA_CHANGED;
    if (size % KAM_CD_SECTOR != 0)
        return KAM_EFI_BAD_BUFFER_SIZE;
    if (lba > cd->media.last_block || count > cd->media.last_block + 1 - lba)
        return KAM_EFI_INVALID_PARAMETER;
    s = kam_cd_file(cd, lba * KAM_CD_SECTOR, (kam_u8 *)buf, size);
    for (i = 0; !KAM_EFI_ERROR(s) && i < cd->pieces; i++)
        kam_cd_lay_over(&cd->piece[i], lba * KAM_CD_SECTOR, (kam_u8 *)buf,
                        size);
    return s;
}

static kam_status_t kam_cd_write(kam_block_io_t *self, kam_u32 media,
                                 kam_u64 lba, kam_usize size,
                                 const void *buf) {
    (void)self;
    (void)media;
    (void)lba;
    (void)size;
    (void)buf;
    return KAM_EFI_WRITE_PROTECTED;
}

static kam_status_t kam_cd_reset(kam_block_io_t *self, kam_u8 extended) {
    (void)self;
    (void)extended;
    return KAM_EFI_SUCCESS;
}

static kam_status_t kam_cd_flush(kam_block_io_t *self) {
    (void)self;
    return KAM_EFI_SUCCESS;
}

/* The path of the volume with the file, then a node for the drive. */
static int kam_cd_path(kam_cdrom_t *cd, kam_handle_t host) {
    static const kam_u8 node[KAM_CD_NODE + 4] = {
        4,    3,    KAM_CD_NODE, 0, /* media, vendor-defined */
        0x4B, 0x41, 0x4D, 0x43, 0x44, 0x52, 0x4E, 0x4F,
        0x8A, 0x37, 0x61, 0x1C, 0x5B, 0xE2, 0x09, 0xD7,
        0x7F, 0xFF, 4,    0};
    const kam_u8 *base = 0;
    kam_usize len, i;
    if (KAM_EFI_ERROR(cd->bs->handle_proto(host, &KAM_GUID_DEVPATH,
                                           (void **)&base)) ||
        !base)
        return 0;
    len = kam_devpath_len(base);
    if (len == 0 ||
        KAM_EFI_ERROR(cd->bs->alloc_pool(KAM_EFI_LOADER_DATA,
                                         len + sizeof(node),
                                         (void **)&cd->path)))
        return 0;
    for (i = 0; i < len; i++)
        cd->path[i] = base[i];
    for (i = 0; i < sizeof(node); i++)
        cd->path[len + i] = node[i];
    return 1;
}

static void kam_cd_describe(kam_cdrom_t *cd) {
    cd->bio.rev = 0x10000;
    cd->bio.media = &cd->media;
    cd->bio.reset = kam_cd_reset;
    cd->bio.read_blocks = kam_cd_read;
    cd->bio.write_blocks = kam_cd_write;
    cd->bio.flush_blocks = kam_cd_flush;
    cd->media.id = 1;
    cd->media.removable = 1;
    cd->media.present = 1;
    cd->media.read_only = 1;
    cd->media.block_size = KAM_CD_SECTOR;
    cd->media.last_block = cd->bytes / KAM_CD_SECTOR - 1;
}

/* Hand the drive to the firmware, which looks for its partitions. */
static kam_status_t kam_cd_install(kam_cdrom_t *cd) {
    kam_status_t s = cd->bs->install_proto(&cd->dev, &KAM_GUID_DEVPATH, 0,
                                           cd->path);
    if (KAM_EFI_ERROR(s))
        return s;
    s = cd->bs->install_proto(&cd->dev, &KAM_GUID_BLOCK_IO, 0, &cd->bio);
    if (KAM_EFI_ERROR(s)) {
        cd->bs->uninstall_proto(cd->dev, &KAM_GUID_DEVPATH, cd->path);
        return s;
    }
    cd->bs->connect(cd->dev, 0, 0, 1);
    return KAM_EFI_SUCCESS;
}

kam_status_t kam_cdrom_create(kam_boot_services_t *bs, kam_handle_t host,
                              kam_file_proto_t *f, kam_u64 bytes,
                              const kam_overlay_t *pieces, kam_u32 count,
                              kam_cdrom_t **out) {
    kam_cdrom_t *cd = 0;
    kam_status_t s;
    kam_usize i;
    if (count > KAM_CD_PIECES || bytes < KAM_CD_SECTOR)
        return KAM_EFI_INVALID_PARAMETER;
    s = bs->alloc_pool(KAM_EFI_LOADER_DATA, sizeof(*cd), (void **)&cd);
    if (KAM_EFI_ERROR(s))
        return s;
    for (i = 0; i < sizeof(*cd); i++)
        ((kam_u8 *)cd)[i] = 0;
    cd->bs = bs;
    cd->file = f;
    cd->bytes = bytes;
    cd->pieces = count;
    for (i = 0; i < count; i++)
        cd->piece[i] = pieces[i];
    kam_cd_describe(cd);
    s = kam_cd_path(cd, host) ? kam_cd_install(cd) : KAM_EFI_NOT_FOUND;
    if (KAM_EFI_ERROR(s)) {
        if (cd->path)
            bs->free_pool(cd->path);
        bs->free_pool(cd);
        return s;
    }
    *out = cd;
    return KAM_EFI_SUCCESS;
}

kam_handle_t kam_cdrom_volume(const kam_cdrom_t *cd, const kam_char16 *path) {
    return kam_drive_volume(cd->bs, cd->path, path);
}

void kam_cdrom_destroy(kam_cdrom_t *cd) {
    kam_boot_services_t *bs = cd->bs;
    cd->file = 0;
    cd->media.present = 0;
    if (KAM_EFI_ERROR(bs->uninstall_proto(cd->dev, &KAM_GUID_BLOCK_IO,
                                          &cd->bio)))
        return;
    bs->uninstall_proto(cd->dev, &KAM_GUID_DEVPATH, cd->path);
    bs->free_pool(cd->path);
    bs->free_pool(cd);
}
