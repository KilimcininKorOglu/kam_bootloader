/* KAM RAM disk: hands a disc image to the RAM disk driver of the firmware
 * (UEFI 2.6). The driver finds the El Torito partitions in it and also
 * describes the disk to the operating system in an ACPI table. */

#include "kam/ramdisk.h"
#include "kam/devpath.h"
#include "kam/scan.h"

#define KAM_READ_CHUNK (8u << 20) /* some firmware fails on larger reads */
#define KAM_PAGE 4096u

typedef kam_status_t (*kam_ramdisk_register_fn)(kam_u64 base, kam_u64 size,
                                                const kam_guid_t *type,
                                                void *parent,
                                                kam_u8 **path);
typedef kam_status_t (*kam_ramdisk_unregister_fn)(kam_u8 *path);

struct kam_ramdisk_proto {
    kam_ramdisk_register_fn do_register;
    kam_ramdisk_unregister_fn unregister;
};

static const kam_guid_t KAM_GUID_RAM_DISK = {
    0xAB38A0DF, 0x6873, 0x44A9,
    {0x87, 0xE6, 0xD4, 0xEB, 0x56, 0x14, 0x84, 0x49}};
static const kam_guid_t KAM_GUID_VIRTUAL_CD = {
    0x3D5ABD30, 0x4175, 0x87CE,
    {0x6D, 0x64, 0xD2, 0xAD, 0xE5, 0x23, 0xC4, 0xBB}};

static kam_status_t kam_ramdisk_fill(kam_file_proto_t *f, kam_u8 *dst,
                                     kam_u64 size) {
    kam_status_t s = f->setpos(f, 0);
    while (!KAM_EFI_ERROR(s) && size > 0) {
        kam_usize got = size < KAM_READ_CHUNK ? size : KAM_READ_CHUNK;
        s = f->read(f, &got, dst);
        if (!KAM_EFI_ERROR(s) && got == 0)
            return KAM_EFI_DEVICE_ERROR; /* shorter than its size says */
        dst += got;
        size -= got;
    }
    return s;
}

kam_status_t kam_ramdisk_create(kam_boot_services_t *bs, kam_file_proto_t *f,
                                kam_u64 size, kam_ramdisk_t *rd) {
    kam_status_t s;
    rd->path = 0;
    rd->base = 0;
    rd->pages = (size + KAM_PAGE - 1) / KAM_PAGE;
    if (KAM_EFI_ERROR(bs->locateproto(&KAM_GUID_RAM_DISK, 0,
                                      (void **)&rd->proto)))
        return KAM_EFI_UNSUPPORTED;
    /* Reserved: the started system must not reuse this memory. */
    s = bs->alloc_pages(KAM_ALLOC_ANY, KAM_EFI_RESERVED, rd->pages,
                        &rd->base);
    if (KAM_EFI_ERROR(s))
        return KAM_EFI_OUT_OF_RESOURCES;
    s = kam_ramdisk_fill(f, (kam_u8 *)rd->base, size);
    if (!KAM_EFI_ERROR(s))
        s = rd->proto->do_register(rd->base, size, &KAM_GUID_VIRTUAL_CD, 0,
                                   &rd->path);
    if (KAM_EFI_ERROR(s))
        kam_ramdisk_destroy(bs, rd);
    return s;
}

static int kam_volume_has(kam_boot_services_t *bs, kam_handle_t dev,
                          const kam_char16 *path) {
    kam_file_proto_t *root = 0, *f = 0;
    kam_status_t s;
    if (KAM_EFI_ERROR(kam_fs_open_volume(bs, dev, &root)) || !root)
        return 0;
    s = root->open(root, &f, path, KAM_EFI_FILE_MODE_READ, 0);
    if (!KAM_EFI_ERROR(s))
        f->close(f);
    root->close(root);
    return !KAM_EFI_ERROR(s);
}

kam_handle_t kam_drive_volume(kam_boot_services_t *bs, const kam_u8 *drive,
                              const kam_char16 *path) {
    kam_handle_t *handles = 0, found = 0;
    kam_usize n = 0, i;
    if (KAM_EFI_ERROR(bs->locatehandlebuf(KAM_BY_PROTOCOL,
                                          &KAM_GUID_SIMPLE_FS, 0, &n,
                                          &handles)))
        return 0;
    for (i = 0; i < n && !found; i++) {
        const kam_u8 *dp = 0;
        if (!KAM_EFI_ERROR(bs->handle_proto(handles[i], &KAM_GUID_DEVPATH,
                                            (void **)&dp)) &&
            dp && kam_devpath_under(dp, drive) &&
            kam_volume_has(bs, handles[i], path))
            found = handles[i];
    }
    bs->free_pool(handles);
    return found;
}

kam_handle_t kam_ramdisk_volume(kam_boot_services_t *bs,
                                const kam_ramdisk_t *rd,
                                const kam_char16 *path) {
    return kam_drive_volume(bs, rd->path, path);
}

void kam_ramdisk_destroy(kam_boot_services_t *bs, kam_ramdisk_t *rd) {
    /* A drive that stays registered still points at its memory. */
    if (rd->path && KAM_EFI_ERROR(rd->proto->unregister(rd->path)))
        return;
    bs->free_pages(rd->base, rd->pages);
}
