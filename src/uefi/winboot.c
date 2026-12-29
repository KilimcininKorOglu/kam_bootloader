/* KAM-WIN: chainload fixture on a disc that is built as the setup disc of
 * Windows. As the loader of Windows does, it reads sources/boot.wim from the
 * sectors of the drive below its own volume, and checks that this is the
 * file with the changes of KAM. Built with KAM_WIN_PROMPT it stands for the
 * loader that asks for a key. */

#include "kam/console.h"
#include "kam/devpath.h"
#include "kam/efi.h"
#include "kam/udf.h"

#define KAM_WIM_LIST 96u /* place of the file list in the header */

static kam_blk_t kam_disc;
static kam_fs_t kam_files;

static int kam_drive_read(void *ctx, kam_u64 lba, kam_u32 count, kam_u8 *buf) {
    static kam_u8 block[KAM_UDF_BLOCK];
    kam_block_io_t *io = (kam_block_io_t *)ctx;
    kam_u32 i;
    for (; count > 0; count--, lba++, buf += KAM_SECTOR) {
        if (KAM_EFI_ERROR(io->read_blocks(io, io->media->id, lba / 4,
                                          sizeof(block), block)))
            return 1;
        for (i = 0; i < KAM_SECTOR; i++)
            buf[i] = block[lba % 4 * KAM_SECTOR + i];
    }
    return 0;
}

static const kam_u8 *kam_path_of(kam_boot_services_t *bs, kam_handle_t dev) {
    void *p = 0;
    return KAM_EFI_ERROR(bs->handle_proto(dev, &KAM_GUID_DEVPATH, &p))
               ? 0
               : (const kam_u8 *)p;
}

/* One long read gives the same bytes as many short ones, also where the
 * changes of KAM start and end. */
static int kam_reads_agree(kam_block_io_t *io) {
    static kam_u8 all[16 * KAM_UDF_BLOCK], one[KAM_UDF_BLOCK];
    kam_u64 lba, i, k;
    for (lba = 0; lba + 16 <= io->media->last_block + 1; lba += 16) {
        if (KAM_EFI_ERROR(io->read_blocks(io, io->media->id, lba, sizeof(all),
                                          all)))
            return 0;
        for (i = 0; i < 16; i++) {
            if (KAM_EFI_ERROR(io->read_blocks(io, io->media->id, lba + i,
                                              sizeof(one), one)))
                return 0;
            for (k = 0; k < sizeof(one); k++) {
                if (one[k] != all[i * sizeof(one) + k])
                    return 0;
            }
        }
    }
    return 1;
}

/* The drive that the volume own is a part of. */
static kam_block_io_t *kam_find_drive(kam_boot_services_t *bs,
                                      kam_handle_t own) {
    const kam_u8 *path = kam_path_of(bs, own);
    kam_handle_t *devs = 0;
    kam_usize n = 0, i;
    kam_block_io_t *found = 0;
    if (!path || KAM_EFI_ERROR(bs->locatehandlebuf(
                     KAM_BY_PROTOCOL, &KAM_GUID_BLOCK_IO, 0, &n, &devs)))
        return 0;
    for (i = 0; i < n && !found; i++) {
        const kam_u8 *p = kam_path_of(bs, devs[i]);
        void *io = 0;
        if (p && devs[i] != own && kam_devpath_under(path, p) &&
            !KAM_EFI_ERROR(bs->handle_proto(devs[i], &KAM_GUID_BLOCK_IO,
                                            &io)) &&
            ((kam_block_io_t *)io)->media->block_size == KAM_UDF_BLOCK)
            found = (kam_block_io_t *)io;
    }
    bs->free_pool(devs);
    return found;
}

/* The file list is not packed, and it names the program. */
static int kam_list_ok(const kam_node_t *file, kam_u8 *head) {
    static const kam_u8 want[] = {'k', 0, 'a', 0, 'm', 0, '.', 0,
                                  'e', 0, 'x', 0, 'e', 0};
    static kam_u8 buf[4096];
    kam_u64 at = kam_le64(head + KAM_WIM_LIST + 8);
    kam_u64 left = kam_le64(head + KAM_WIM_LIST + 16);
    if (head[KAM_WIM_LIST + 7] & 4u)
        return 0;
    while (left > sizeof(want)) {
        kam_u64 n = left < sizeof(buf) ? left : sizeof(buf), i, k;
        if (kam_fs_read(&kam_files, file, at, buf, n) != KAM_FS_OK)
            return 0;
        for (i = 0; i + sizeof(want) <= n; i += 2) {
            for (k = 0; k < sizeof(want) && buf[i + k] == want[k]; k++) {
            }
            if (k == sizeof(want))
                return 1;
        }
        n -= n > sizeof(want) ? sizeof(want) : 0;
        at += n & ~7ull;
        left -= n & ~7ull;
    }
    return 0;
}

static const char *kam_check(kam_boot_services_t *bs, kam_handle_t own) {
    static const kam_char16 path[] = {'\\', 's', 'o', 'u', 'r', 'c', 'e',
                                      's',  '\\', 'b', 'o', 'o', 't', '.',
                                      'w',  'i', 'm', 0};
    static kam_u8 head[256];
    kam_block_io_t *io = kam_find_drive(bs, own);
    kam_node_t file;
    if (!io)
        return "KAM-WIN no drive\n";
    kam_blk_init(&kam_disc, kam_drive_read, io, 0,
                 (io->media->last_block + 1) * 4);
    if (kam_udf_mount(&kam_files, &kam_disc) != KAM_FS_OK ||
        kam_fs_find(&kam_files, path, &file) != KAM_FS_OK ||
        kam_fs_read(&kam_files, &file, 0, head, sizeof(head)) != KAM_FS_OK)
        return "KAM-WIN no file\n";
    if (!kam_reads_agree(io))
        return "KAM-WIN reads differ\n";
    return kam_list_ok(&file, head) ? "KAM-WIN-OK\n" : "KAM-WIN old file\n";
}

kam_status_t winboot_main(kam_handle_t image, kam_system_table_t *st) {
    kam_loaded_image_t *li = 0;
#ifdef KAM_WIN_PROMPT
    kam_puts(st, "KAM-WIN-PROMPT\n");
    return KAM_EFI_NOT_FOUND;
#endif
    if (KAM_EFI_ERROR(st->boot->handle_proto(image, &KAM_GUID_LOADED_IMAGE,
                                             (void **)&li)))
        return KAM_EFI_NOT_FOUND;
    kam_puts(st, kam_check(st->boot, li->dev_handle));
    return KAM_EFI_SUCCESS;
}
